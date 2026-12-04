// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircconnection.h"

#include <QSslSocket>

namespace {

constexpr int kFloodBurst = 5;           // lines that can be sent at once
constexpr int kFloodIntervalMs = 600;    // then one line every interval
constexpr int kPingIntervalMs = 60'000;  // keepalive
constexpr int kMaxRetryDelay = 60;       // seconds
constexpr qsizetype kMaxLineBuffer = 64 * 1024;

// IRCv3 capabilities we understand.
const QSet<QString> kWantedCaps = {
    QStringLiteral("account-notify"),
    QStringLiteral("account-tag"),
    QStringLiteral("away-notify"),
    QStringLiteral("batch"),
    QStringLiteral("cap-notify"),
    QStringLiteral("chghost"),
    QStringLiteral("echo-message"),
    QStringLiteral("extended-join"),
    QStringLiteral("invite-notify"),
    QStringLiteral("message-tags"),
    QStringLiteral("multi-prefix"),
    QStringLiteral("server-time"),
    QStringLiteral("setname"),
    QStringLiteral("userhost-in-names"),
};

} // namespace

IrcConnection::IrcConnection(QObject *parent)
    : QObject(parent)
    , m_socket(new QSslSocket(this))
{
    connect(m_socket, &QSslSocket::connected, this, [this] {
        if (!m_settings.tls)
            onTransportReady();
    });
    connect(m_socket, &QSslSocket::encrypted, this, &IrcConnection::onTransportReady);
    connect(m_socket, &QSslSocket::readyRead, this, &IrcConnection::onReadyRead);
    connect(m_socket, &QSslSocket::disconnected, this, &IrcConnection::handleClosed);
    connect(m_socket, &QSslSocket::sslErrors, this, [this](const QList<QSslError> &errors) {
        for (const QSslError &e : errors)
            emit statusMessage(tr("TLS error: %1").arg(e.errorString()), true);
    });
    connect(m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        emit statusMessage(m_socket->errorString(), true);
        if (m_socket->state() == QAbstractSocket::UnconnectedState)
            handleClosed();
    });

    m_floodTimer.setInterval(kFloodIntervalMs);
    connect(&m_floodTimer, &QTimer::timeout, this, [this] {
        if (m_tokens < kFloodBurst)
            ++m_tokens;
        flushQueue();
        if (m_tokens >= kFloodBurst && m_sendQueue.isEmpty())
            m_floodTimer.stop();
    });

    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &IrcConnection::open);

    m_pingTimer.setInterval(kPingIntervalMs);
    connect(&m_pingTimer, &QTimer::timeout, this, [this] {
        if (m_awaitingPong) {
            emit statusMessage(tr("Ping timeout"), true);
            m_socket->abort();
            handleClosed();
            return;
        }
        m_awaitingPong = true;
        enqueue(IrcMessage::make(QStringLiteral("PING"), {QStringLiteral("adirc")}).serialize());
    });
}

void IrcConnection::open()
{
    if (m_settings.host.isEmpty() || m_socket->state() != QAbstractSocket::UnconnectedState)
        return;

    m_reconnectTimer.stop();
    m_userClosed = false;
    m_readBuffer.clear();
    m_sendQueue.clear();
    m_tokens = kFloodBurst;
    m_awaitingPong = false;
    setNick(m_settings.nick);
    setState(Connecting);

    emit statusMessage(tr("Connecting to %1:%2%3…")
                           .arg(m_settings.host)
                           .arg(m_settings.port)
                           .arg(m_settings.tls ? tr(" (TLS)") : QString()),
                       false);

    if (m_settings.tls)
        m_socket->connectToHostEncrypted(m_settings.host, m_settings.port);
    else
        m_socket->connectToHost(m_settings.host, m_settings.port);
}

void IrcConnection::close(const QString &quitMessage)
{
    m_userClosed = true;
    m_reconnectTimer.stop();

    if (m_state == Disconnected)
        return;

    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        const QString reason = quitMessage.isEmpty() ? QStringLiteral("adIRC") : quitMessage;
        m_socket->write(IrcMessage::make(QStringLiteral("QUIT"), {reason}).serialize());
        m_socket->flush();
        m_socket->disconnectFromHost();
    } else {
        m_socket->abort();
    }

    if (m_socket->state() == QAbstractSocket::UnconnectedState)
        handleClosed();
}

void IrcConnection::reconnect()
{
    if (m_state == Disconnected) {
        open();
        return;
    }
    m_reconnectAfterClose = true;
    close(QStringLiteral("Reconnecting"));
}

void IrcConnection::send(const IrcMessage &message)
{
    enqueue(message.serialize());
}

void IrcConnection::sendRaw(const QString &line)
{
    QString clean = line;
    clean.remove(u'\r');
    clean.remove(u'\n');
    if (!clean.isEmpty())
        enqueue(clean.toUtf8() + "\r\n");
}

void IrcConnection::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(state);
}

void IrcConnection::setNick(const QString &nick)
{
    if (m_nick == nick)
        return;
    m_nick = nick;
    emit nickChanged(nick);
}

void IrcConnection::onTransportReady()
{
    setState(Registering);
    emit statusMessage(tr("Connected, logging in…"), false);

    m_availableCaps.clear();
    m_enabledCaps.clear();
    m_isupport.clear();
    m_capNegotiating = true;
    m_pingTimer.start();

    enqueue("CAP LS 302\r\n");
    if (!m_settings.password.isEmpty())
        send(IrcMessage::make(QStringLiteral("PASS"), {m_settings.password}));
    send(IrcMessage::make(QStringLiteral("NICK"), {m_nick}));
    const QString user = m_settings.user.isEmpty() ? m_nick : m_settings.user;
    const QString realName = m_settings.realName.isEmpty() ? m_nick : m_settings.realName;
    send(IrcMessage::make(QStringLiteral("USER"), {user, QStringLiteral("0"), QStringLiteral("*"), realName}));
}

void IrcConnection::onReadyRead()
{
    m_awaitingPong = false;
    m_readBuffer += m_socket->readAll();

    qsizetype idx;
    while ((idx = m_readBuffer.indexOf('\n')) >= 0) {
        QByteArray line = m_readBuffer.left(idx);
        m_readBuffer.remove(0, idx + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        if (line.isEmpty())
            continue;

        const IrcMessage msg = IrcMessage::parse(line);
        if (!msg.isValid())
            continue;

        // Observers see the message with the state *before* it is applied
        // (e.g. the old nick on a NICK change).
        emit messageReceived(msg);
        handleInternal(msg);
    }

    if (m_readBuffer.size() > kMaxLineBuffer)
        m_readBuffer.clear();
}

void IrcConnection::handleClosed()
{
    if (m_state == Disconnected)
        return;

    m_pingTimer.stop();
    m_floodTimer.stop();
    m_sendQueue.clear();
    m_readBuffer.clear();
    m_capNegotiating = false;
    setState(Disconnected);
    emit statusMessage(tr("Disconnected"), false);

    if (m_reconnectAfterClose) {
        m_reconnectAfterClose = false;
        QTimer::singleShot(0, this, &IrcConnection::open);
        return;
    }

    if (!m_userClosed && m_settings.autoReconnect) {
        emit statusMessage(tr("Reconnecting in %1 s…").arg(m_retryDelay), false);
        m_reconnectTimer.start(m_retryDelay * 1000);
        m_retryDelay = qMin(m_retryDelay * 2, kMaxRetryDelay);
    }
}

void IrcConnection::handleInternal(const IrcMessage &m)
{
    const QString &cmd = m.command;

    if (cmd == QLatin1String("PING")) {
        IrcMessage pong = IrcMessage::make(QStringLiteral("PONG"), m.params);
        m_socket->write(pong.serialize()); // never delayed by flood control
    } else if (cmd == QLatin1String("CAP")) {
        handleCap(m);
    } else if (cmd == QLatin1String("AUTHENTICATE")) {
        if (m.param(0) == QLatin1String("+")) {
            const QString user = m_settings.saslUser;
            const QByteArray payload =
                (user + QChar(0) + user + QChar(0) + m_settings.saslPassword).toUtf8().toBase64();
            for (qsizetype i = 0; i < payload.size(); i += 400)
                enqueue("AUTHENTICATE " + payload.mid(i, 400) + "\r\n");
            if (payload.size() % 400 == 0)
                enqueue("AUTHENTICATE +\r\n");
        }
    } else if (cmd == QLatin1String("001")) {
        setNick(m.param(0));
        m_retryDelay = 3;
        endCapNegotiation();
        setState(Connected);
        emit registered();
    } else if (cmd == QLatin1String("005")) {
        for (qsizetype i = 1; i < m.params.size() - 1; ++i) {
            const QString &token = m.params.at(i);
            const qsizetype eq = token.indexOf(u'=');
            if (token.startsWith(u'-'))
                m_isupport.remove(token.mid(1));
            else if (eq < 0)
                m_isupport.insert(token, QString());
            else
                m_isupport.insert(token.left(eq), token.mid(eq + 1));
        }
    } else if (cmd == QLatin1String("433") || cmd == QLatin1String("432")) {
        if (m_state == Registering) {
            setNick(m_nick + u'_');
            send(IrcMessage::make(QStringLiteral("NICK"), {m_nick}));
        }
    } else if (cmd == QLatin1String("NICK")) {
        if (m.nick().compare(m_nick, Qt::CaseInsensitive) == 0)
            setNick(m.param(0));
    } else if (cmd == QLatin1String("903") || cmd == QLatin1String("907")) {
        endCapNegotiation();
    } else if (cmd == QLatin1String("902") || cmd == QLatin1String("904") || cmd == QLatin1String("905")
               || cmd == QLatin1String("906")) {
        emit statusMessage(tr("SASL authentication failed: %1").arg(m.params.value(m.params.size() - 1)), true);
        endCapNegotiation();
    } else if (cmd == QLatin1String("ERROR")) {
        emit statusMessage(m.param(0), true);
    }
}

bool IrcConnection::wantsCap(const QString &cap) const
{
    if (cap == QLatin1String("sasl"))
        return m_capNegotiating && !m_settings.saslUser.isEmpty();
    return kWantedCaps.contains(cap);
}

void IrcConnection::handleCap(const IrcMessage &m)
{
    const QString sub = m.param(1).toUpper();
    const bool more = m.params.size() > 3 && m.param(2) == QLatin1String("*");
    const QStringList caps = m.params.value(m.params.size() - 1).split(u' ', Qt::SkipEmptyParts);

    if (sub == QLatin1String("LS") || sub == QLatin1String("NEW")) {
        QStringList request;
        for (const QString &c : caps) {
            const QString name = c.section(u'=', 0, 0);
            m_availableCaps.insert(name);
            if (sub == QLatin1String("NEW") && wantsCap(name) && !m_enabledCaps.contains(name))
                request << name;
        }
        if (sub == QLatin1String("LS") && !more) {
            for (const QString &name : std::as_const(m_availableCaps)) {
                if (wantsCap(name))
                    request << name;
            }
        }
        if (!request.isEmpty())
            send(IrcMessage::make(QStringLiteral("CAP"), {QStringLiteral("REQ"), request.join(u' ')}));
        else if (sub == QLatin1String("LS") && !more)
            endCapNegotiation();
    } else if (sub == QLatin1String("ACK")) {
        for (const QString &c : caps) {
            if (c.startsWith(u'-'))
                m_enabledCaps.remove(c.mid(1));
            else
                m_enabledCaps.insert(c);
        }
        if (m_capNegotiating) {
            if (caps.contains(QLatin1String("sasl")) && !m_settings.saslUser.isEmpty())
                enqueue("AUTHENTICATE PLAIN\r\n");
            else
                endCapNegotiation();
        }
    } else if (sub == QLatin1String("NAK")) {
        endCapNegotiation();
    } else if (sub == QLatin1String("DEL")) {
        for (const QString &c : caps) {
            m_availableCaps.remove(c);
            m_enabledCaps.remove(c);
        }
    }
}

void IrcConnection::endCapNegotiation()
{
    if (!m_capNegotiating)
        return;
    m_capNegotiating = false;
    enqueue("CAP END\r\n");
}

void IrcConnection::enqueue(const QByteArray &line)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    m_sendQueue.append(line);
    flushQueue();
}

void IrcConnection::flushQueue()
{
    while (m_tokens > 0 && !m_sendQueue.isEmpty()) {
        m_socket->write(m_sendQueue.takeFirst());
        --m_tokens;
    }
    if (m_tokens < kFloodBurst && !m_floodTimer.isActive())
        m_floodTimer.start();
}
