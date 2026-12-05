// SPDX-License-Identifier: GPL-3.0-or-later
#include "dcctransfer.h"

#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStringDecoder>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtEndian>

#include <algorithm>

namespace {

int lastId = 0;

// Read at once, and the most the socket keeps to send
constexpr qint64 ChunkSize = 64 * 1024;
constexpr qint64 SendBuffer = 256 * 1024;

// UTF-8, or Latin-1 from older clients
QString decodeText(const QByteArray &bytes)
{
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = decoder.decode(bytes);
    return decoder.hasError() ? QString::fromLatin1(bytes) : text;
}

// 1.2.3.4 rather than ::ffff:1.2.3.4
QHostAddress plain(const QHostAddress &address)
{
    bool ok = false;
    const quint32 v4 = address.toIPv4Address(&ok);
    return ok ? QHostAddress(v4) : address;
}

QString native(const QString &path)
{
    return QDir::toNativeSeparators(path);
}

} // namespace

DccTransfer::DccTransfer(const Dcc::Request &offer, const QString &nick, QObject *session, QObject *parent)
    : QObject(parent)
    , m_id(++lastId)
    , m_chat(offer.type == Dcc::Request::Chat)
    , m_incoming(true)
    , m_passive(offer.isPassive())
    , m_state(Offered)
    , m_nick(nick)
    , m_session(session)
    , m_offeredName(offer.fileName)
    , m_fileName(m_chat ? QString() : Dcc::safeFileName(offer.fileName))
    , m_size(m_chat ? -1 : offer.size)
    , m_peerPort(offer.port)
    , m_port(offer.port)
    , m_token(offer.token)
{
    // The address of a passive offer means nothing
    if (!m_passive)
        m_peerAddress = plain(offer.address);
    init();
}

DccTransfer::DccTransfer(const QString &nick, const QString &path, QObject *session, QObject *parent)
    : QObject(parent)
    , m_id(++lastId)
    , m_chat(path.isEmpty())
    , m_incoming(false)
    , m_state(Waiting)
    , m_nick(nick)
    , m_session(session)
    , m_path(path)
{
    if (!m_chat) {
        const QFileInfo info(path);
        m_fileName = info.fileName();
        m_offeredName = m_fileName;
        m_size = info.size();
    }
    init();
}

DccTransfer::~DccTransfer()
{
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
    if (m_server)
        m_server->disconnect(this);
}

void DccTransfer::init()
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &DccTransfer::onTimeout);
    m_tick.setInterval(500);
    connect(&m_tick, &QTimer::timeout, this, &DccTransfer::onTick);
}

void DccTransfer::setNick(const QString &nick)
{
    if (nick == m_nick)
        return;
    m_nick = nick;
    emit nickChanged();
}

QString DccTransfer::peer() const
{
    return m_peerAddress.isNull() ? QString() : m_peerAddress.toString();
}

int DccTransfer::seconds() const
{
    if (!m_begun.isValid())
        return 0;
    return int(m_begun.secsTo(m_ended.isValid() ? m_ended : QDateTime::currentDateTime()));
}

void DccTransfer::setPassive(bool passive)
{
    if (m_incoming || m_started || m_passive == passive)
        return;
    m_passive = passive;
    emit stateChanged();
}

void DccTransfer::setDestination(const QString &path, qint64 partialSize)
{
    if (!m_incoming || m_chat || m_state != Offered)
        return;
    m_path = path;
    m_partialSize = partialSize;
    emit fileChanged();
}

void DccTransfer::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void DccTransfer::start(const Listening &listening)
{
    if (m_started || isFinished())
        return;
    m_started = true;
    m_listening = listening;
    emit stateChanged();

    if (m_incoming) {
        if (!m_chat) {
            if (m_path.isEmpty()) {
                abort(tr("There is no folder to save the file in."));
                return;
            }
            m_file.setFileName(Dcc::partPath(m_path));
            const bool resume = m_partialSize > 0 && m_size > m_partialSize;
            if (!m_file.open(QIODevice::WriteOnly | (resume ? QIODevice::Append : QIODevice::Truncate))) {
                abort(tr("Cannot write %1: %2").arg(native(m_file.fileName()), m_file.errorString()));
                return;
            }
            if (resume) {
                // Only the rest of it, if the sender agrees
                m_resumeAsked = true;
                setState(Waiting);
                emit ctcpRequested(Dcc::resume(m_offeredName, m_port, m_partialSize, m_token));
                m_timeout.start(ResumeSeconds * 1000);
                return;
            }
        }
        proceed();
        return;
    }

    // Our offer
    if (!m_chat) {
        m_file.setFileName(m_path);
        if (!m_file.open(QIODevice::ReadOnly)) {
            abort(tr("Cannot read %1: %2").arg(native(m_path), m_file.errorString()));
            return;
        }
        m_size = m_file.size();
    }
    if (m_passive) {
        m_token = QString::number(QRandomGenerator::global()->bounded(1, 1 << 30));
        emit ctcpRequested(m_chat ? Dcc::chatOffer(listening.address, 0, m_token)
                                  : Dcc::sendOffer(m_fileName, listening.address, 0, m_size, m_token));
    } else {
        if (!listen())
            return;
        m_port = m_server->serverPort();
        emit ctcpRequested(m_chat ? Dcc::chatOffer(listening.address, m_port)
                                  : Dcc::sendOffer(m_fileName, listening.address, m_port, m_size));
    }
    m_timeout.start(OfferSeconds * 1000);
}

// An offer received, accepted (and resumed if it is to be): connect to the
// sender, or let it connect to us when the offer is passive
void DccTransfer::proceed()
{
    m_timeout.stop();
    if (!m_passive) {
        connectToPeer();
        return;
    }
    if (!listen())
        return;
    setState(Waiting);
    const quint16 port = m_server->serverPort();
    emit ctcpRequested(m_chat ? Dcc::chatOffer(m_listening.address, port, m_token)
                              : Dcc::sendOffer(m_offeredName, m_listening.address, port, qMax<qint64>(m_size, 0),
                                               m_token));
    m_timeout.start(ConnectSeconds * 2 * 1000);
}

// No answer to our RESUME: the whole file comes again
void DccTransfer::startOver()
{
    m_resumeAsked = false;
    if (!m_file.resize(0)) {
        abort(tr("Cannot write %1: %2").arg(native(m_file.fileName()), m_file.errorString()));
        return;
    }
    m_partialSize = 0;
    m_resumedFrom = 0;
    emit fileChanged();
    emit progressChanged();
    proceed();
}

bool DccTransfer::listen()
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &DccTransfer::onNewConnection);
    const quint16 first = m_listening.firstPort;
    const quint16 last = std::max(first, m_listening.lastPort);
    bool ok = false;
    if (first == 0) {
        ok = m_server->listen(QHostAddress::Any, 0);
    } else {
        for (uint port = first; port <= last && !ok; ++port)
            ok = m_server->listen(QHostAddress::Any, quint16(port));
    }
    if (!ok) {
        abort(first == 0 || first == last
                  ? tr("Cannot wait for a connection: %1").arg(m_server->errorString())
                  : tr("No port is free between %1 and %2.").arg(first).arg(last));
        return false;
    }
    return true;
}

void DccTransfer::connectToPeer()
{
    if (m_peerAddress.isNull() || m_peerPort == 0 || m_peerAddress.isMulticast() || m_peerAddress.isBroadcast()
        || m_peerAddress == QHostAddress(QHostAddress::AnyIPv4) || m_peerAddress == QHostAddress(QHostAddress::AnyIPv6)) {
        abort(tr("%1 gave no address to connect to.").arg(m_nick));
        return;
    }
    auto *socket = new QTcpSocket(this);
    attach(socket);
    connect(socket, &QTcpSocket::connected, this, &DccTransfer::begin);
    setState(Connecting);
    m_timeout.start(ConnectSeconds * 1000);
    socket->connectToHost(m_peerAddress, m_peerPort);
}

void DccTransfer::attach(QTcpSocket *socket)
{
    m_socket = socket;
    socket->setParent(this);
    connect(socket, &QTcpSocket::readyRead, this, &DccTransfer::onReadyRead);
    connect(socket, &QTcpSocket::bytesWritten, this, &DccTransfer::onBytesWritten);
    connect(socket, &QTcpSocket::disconnected, this, &DccTransfer::onDisconnected);
    connect(socket, &QTcpSocket::errorOccurred, this, &DccTransfer::onSocketError);
}

void DccTransfer::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        if (m_socket || m_state != Waiting) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        // One connection: the port closes to any other
        m_server->close();
        attach(socket);
        begin();
    }
}

// The connection is open
void DccTransfer::begin()
{
    if (isFinished() || !m_socket)
        return;
    m_timeout.stop();
    m_peerAddress = plain(m_socket->peerAddress());
    m_peerPort = m_socket->peerPort();
    m_begun = QDateTime::currentDateTime();
    m_clock.start();
    m_lastData = 0;
    m_position = m_resumedFrom;
    m_samples = {{0, m_position}};
    setState(Active);

    if (m_chat) {
        // Chats can stay quiet for long behind routers
        m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        if (m_socket->bytesAvailable() > 0)
            readLines();
        return;
    }
    m_tick.start();
    if (m_incoming) {
        if (m_size >= 0 && m_position >= m_size)
            finishReceiving(); // nothing (left) to receive
        else if (m_socket->bytesAvailable() > 0)
            receive();
    } else {
        if (!m_file.seek(m_resumedFrom)) {
            abort(tr("Cannot read %1: %2").arg(native(m_path), m_file.errorString()));
            return;
        }
        m_queued = m_written = m_resumedFrom;
        writeMore();
        checkSent();
    }
    if (!isFinished())
        emit progressChanged();
}

void DccTransfer::onReadyRead()
{
    if (m_state != Active)
        return;
    if (m_chat)
        readLines();
    else if (m_incoming)
        receive();
    else
        readAcks();
}

void DccTransfer::receive()
{
    qint64 got = 0;
    while (m_socket->bytesAvailable() > 0) {
        qint64 want = m_socket->bytesAvailable();
        if (m_size >= 0)
            want = std::min(want, m_size - m_position);
        if (want <= 0) {
            // More than the file: not ours to keep
            m_socket->skip(m_socket->bytesAvailable());
            break;
        }
        const QByteArray data = m_socket->read(std::min(want, ChunkSize * 4));
        if (data.isEmpty())
            break;
        if (m_file.write(data) != data.size()) {
            abort(tr("Cannot write %1: %2").arg(native(m_file.fileName()), m_file.errorString()));
            return;
        }
        m_position += data.size();
        got += data.size();
    }
    if (got == 0)
        return;
    m_lastData = m_clock.elapsed();
    // The acknowledgement: how much of the file we have, on 32 bits
    const quint32 ack = qToBigEndian(quint32(quint64(m_position) & 0xFFFFFFFFu));
    m_socket->write(reinterpret_cast<const char *>(&ack), sizeof ack);
    if (m_size >= 0 && m_position >= m_size)
        finishReceiving();
}

void DccTransfer::finishReceiving()
{
    if (!m_file.flush()) {
        abort(tr("Cannot write %1: %2").arg(native(m_file.fileName()), m_file.errorString()));
        return;
    }
    m_file.close();
    // Another file may have taken the name meanwhile
    QString path = m_path;
    if (QFileInfo::exists(path)) {
        const QFileInfo info(m_path);
        path = Dcc::freePath(info.absolutePath(), info.fileName());
    }
    if (!QFile::rename(Dcc::partPath(m_path), path)) {
        abort(tr("The file is complete, but cannot be renamed: %1").arg(native(Dcc::partPath(m_path))));
        return;
    }
    if (path != m_path) {
        m_path = path;
        emit fileChanged();
    }
    finish(Done);
}

void DccTransfer::writeMore()
{
    while (m_state == Active && m_queued < m_size && m_socket->bytesToWrite() < SendBuffer) {
        const QByteArray data = m_file.read(std::min(ChunkSize, m_size - m_queued));
        if (data.isEmpty()) {
            abort(tr("Cannot read %1: %2").arg(native(m_path), m_file.error() != QFile::NoError
                                                                  ? m_file.errorString()
                                                                  : tr("the file became shorter")));
            return;
        }
        m_socket->write(data);
        m_queued += data.size();
    }
}

void DccTransfer::onBytesWritten(qint64 bytes)
{
    if (m_incoming || m_chat || m_state != Active)
        return;
    m_written += bytes;
    m_lastData = m_clock.elapsed();
    if (!m_acknowledged)
        m_position = m_written;
    writeMore();
    checkSent();
}

void DccTransfer::readAcks()
{
    m_acks += m_socket->readAll();
    bool got = false;
    while (m_acks.size() >= 4) {
        const quint32 low = qFromBigEndian<quint32>(m_acks.constData());
        m_acks.remove(0, 4);
        // The position whose low 32 bits these are, not beyond what went out
        qint64 value = (m_written & ~qint64(0xFFFFFFFF)) | qint64(low);
        if (value > m_written)
            value -= qint64(1) << 32;
        if (value < 0)
            continue;
        m_position = value;
        m_acknowledged = true;
        got = true;
    }
    if (got) {
        m_lastData = m_clock.elapsed();
        checkSent();
    }
}

// Everything went out: done once the receiver says it has it all (or
// closes the connection, or stays quiet when it does not acknowledge)
void DccTransfer::checkSent()
{
    if (m_state == Active && m_written >= m_size && m_acknowledged && m_position >= m_size)
        finish(Done);
}

void DccTransfer::readLines()
{
    m_line += m_socket->readAll();
    qsizetype start = 0;
    for (qsizetype end = m_line.indexOf('\n'); end >= 0; end = m_line.indexOf('\n', start)) {
        QByteArray raw = m_line.mid(start, end - start);
        start = end + 1;
        if (raw.endsWith('\r'))
            raw.chop(1);
        emitLine(raw);
        if (m_state != Active)
            return;
    }
    m_line.remove(0, start);
    if (m_line.size() > MaxLine) {
        emitLine(m_line.left(MaxLine));
        m_line.clear();
    }
}

void DccTransfer::emitLine(const QByteArray &raw)
{
    QString text = decodeText(raw);
    bool action = false;
    if (text.startsWith(QChar(0x01))) {
        QString body = text.mid(1);
        if (body.endsWith(QChar(0x01)))
            body.chop(1);
        // Other CTCP requests have no meaning here
        if (body.compare(QLatin1String("ACTION"), Qt::CaseInsensitive) != 0
            && !body.startsWith(QLatin1String("ACTION "), Qt::CaseInsensitive))
            return;
        action = true;
        text = body.mid(7);
    }
    if (text.isEmpty() && !action)
        return;
    emit lineReceived(text, action);
}

bool DccTransfer::sendLine(const QString &text, bool action)
{
    if (!m_chat || m_state != Active || !m_socket)
        return false;
    QByteArray data = text.toUtf8();
    if (action)
        data = QByteArray("\x01" "ACTION ") + data + '\x01';
    m_socket->write(data + '\n');
    return true;
}

void DccTransfer::onDisconnected()
{
    if (isFinished())
        return;
    if (m_state != Active) {
        abort(tr("%1 closed the connection.").arg(m_nick));
        return;
    }
    if (m_chat) {
        finish(Done);
        return;
    }
    if (m_incoming) {
        if (m_socket->bytesAvailable() > 0)
            receive();
        if (isFinished())
            return;
        // Without a size, the end of the connection is the end of the file
        if (m_size < 0)
            finishReceiving();
        else
            abort(tr("%1 closed the connection before the end.").arg(m_nick));
        return;
    }
    if (m_socket->bytesAvailable() > 0)
        readAcks();
    if (isFinished())
        return;
    if (m_written >= m_size && (!m_acknowledged || m_position >= m_size))
        finish(Done);
    else
        abort(tr("%1 closed the connection before the end.").arg(m_nick));
}

void DccTransfer::onSocketError()
{
    if (isFinished() || !m_socket)
        return;
    // onDisconnected() tells how it ended
    if (m_socket->error() == QAbstractSocket::RemoteHostClosedError && m_state == Active)
        return;
    if (m_state == Connecting)
        abort(tr("Cannot connect to %1: %2").arg(peer(), m_socket->errorString()));
    else
        abort(m_socket->errorString());
}

void DccTransfer::onTimeout()
{
    if (m_state == Waiting && m_resumeAsked) {
        startOver();
    } else if (m_state == Waiting) {
        abort(m_incoming ? tr("%1 did not connect.").arg(m_nick) : tr("%1 did not accept in time.").arg(m_nick));
    } else if (m_state == Connecting) {
        abort(tr("Cannot connect to %1: no answer.").arg(peer()));
    }
}

void DccTransfer::onTick()
{
    if (m_state != Active)
        return;
    const qint64 now = m_clock.elapsed();
    m_samples.append({now, m_position});
    while (m_samples.size() > 2 && now - m_samples.constFirst().first > 4000)
        m_samples.removeFirst();
    const auto &first = m_samples.constFirst();
    m_speed = now > first.first ? double(m_position - first.second) * 1000.0 / double(now - first.first) : 0;

    const qint64 idle = now - m_lastData;
    // A receiver that does not acknowledge: done once it all went out
    if (!m_incoming && m_written >= m_size && !m_acknowledged && idle > 30000) {
        finish(Done);
        return;
    }
    if (idle > StallSeconds * 1000) {
        abort(tr("Nothing came for %1 minutes.").arg(StallSeconds / 60));
        return;
    }
    emit progressChanged();
}

bool DccTransfer::matches(const Dcc::Request &answer) const
{
    if (m_state != Waiting)
        return false;
    switch (answer.type) {
    case Dcc::Request::Resume:
        return !m_incoming && !m_chat && (m_passive ? answer.token == m_token : answer.port == m_port);
    case Dcc::Request::Accept:
        return m_incoming && !m_chat && m_resumeAsked && (m_passive ? answer.token == m_token : answer.port == m_port);
    case Dcc::Request::Send:
    case Dcc::Request::Chat:
        // The answer to our passive offer: where to connect
        return !m_incoming && m_passive && m_chat == (answer.type == Dcc::Request::Chat) && answer.port != 0
               && !m_token.isEmpty() && answer.token == m_token;
    default:
        return false;
    }
}

void DccTransfer::handleAnswer(const Dcc::Request &answer)
{
    if (!matches(answer))
        return;
    switch (answer.type) {
    case Dcc::Request::Resume: {
        // The receiver has the start of it: the rest only
        const qint64 position = std::clamp<qint64>(answer.position, 0, m_size);
        m_resumedFrom = position;
        emit ctcpRequested(Dcc::accept(answer.fileName, answer.port, position, answer.token));
        emit progressChanged();
        return;
    }
    case Dcc::Request::Accept:
        m_timeout.stop();
        m_resumeAsked = false;
        if (answer.position > m_partialSize) {
            abort(tr("%1 wants to resume from further than what was received.").arg(m_nick));
            return;
        }
        if (answer.position < m_partialSize && !m_file.resize(answer.position)) {
            abort(tr("Cannot write %1: %2").arg(native(m_file.fileName()), m_file.errorString()));
            return;
        }
        m_resumedFrom = answer.position;
        emit progressChanged();
        proceed();
        return;
    case Dcc::Request::Send:
    case Dcc::Request::Chat:
        m_timeout.stop();
        m_peerAddress = plain(answer.address);
        m_peerPort = answer.port;
        connectToPeer();
        return;
    default:
        return;
    }
}

void DccTransfer::rejected()
{
    if (m_incoming || isFinished())
        return;
    finish(Cancelled, tr("%1 declined.").arg(m_nick));
}

void DccTransfer::decline()
{
    if (!m_incoming || m_state != Offered)
        return;
    emit ctcpReplyRequested(Dcc::reject(m_chat ? Dcc::Request::Chat : Dcc::Request::Send, m_offeredName));
    finish(Cancelled);
}

void DccTransfer::cancel()
{
    if (isFinished())
        return;
    if (m_incoming && m_state == Offered) {
        decline();
        return;
    }
    finish(Cancelled);
}

void DccTransfer::abort(const QString &error)
{
    finish(Failed, error);
}

void DccTransfer::finish(State state, const QString &error)
{
    if (isFinished())
        return;
    m_timeout.stop();
    m_tick.stop();
    m_error = error;
    if (m_begun.isValid()) {
        m_ended = QDateTime::currentDateTime();
        // The average speed of the whole transfer
        const qint64 ms = m_clock.elapsed();
        m_speed = !m_chat && ms > 0 ? double(m_position - m_resumedFrom) * 1000.0 / double(ms) : 0;
    } else {
        m_speed = 0;
    }
    if (m_server)
        m_server->close();
    const bool receiving = m_incoming && !m_chat && m_file.isOpen();
    if (m_file.isOpen())
        m_file.close();
    // An empty part is of no use
    if (receiving && state != Done) {
        const QString part = Dcc::partPath(m_path);
        if (QFileInfo(part).size() == 0)
            QFile::remove(part);
    }

    setState(state);
    if (m_socket) {
        // What is left to write still goes: the last acknowledgement, the last lines
        if (state == Done || (m_chat && state == Cancelled))
            m_socket->disconnectFromHost();
        else
            m_socket->abort();
    }
    emit progressChanged();
}
