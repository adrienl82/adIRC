// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircconnection.h"

#include <optional>

#include "bouncer.h"
#include "clientcertificate.h"

#include <QCryptographicHash>
#include <QDir>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#include <QThread>

#include <algorithm>
#include <memory>
#include <utility>

namespace {

constexpr int kFloodBurst = 5;           // lines that can be sent at once
constexpr int kFloodIntervalMs = 600;    // then one line every interval
constexpr int kPingIntervalMs = 60'000;  // keepalive
constexpr int kMaxRetryDelay = 60;       // seconds
constexpr qsizetype kMaxLineBuffer = 64 * 1024;
constexpr int kMaxNickAttempts = 8;      // fallback nicks tried at registration
constexpr int kFirstCheckMs = 2000;     // presence, once ISUPPORT (MONITOR, NICKLEN) is known
constexpr int kReclaimIntervalMs = 60'000;
constexpr int kWatchIntervalMs = 60'000; // ISON, where MONITOR cannot tell
constexpr qsizetype kMaxTargetsLength = 400; // nicks on one MONITOR or ISON line
constexpr qsizetype kMaxIsonAsked = 16;  // ISON not answered, remembered

bool sameNick(const QString &a, const QString &b)
{
    return !a.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
}

// Nicks in groups that fit on a line
QList<QStringList> inLines(const QStringList &nicks)
{
    QList<QStringList> lines;
    qsizetype length = 0;
    for (const QString &nick : nicks) {
        const qsizetype size = nick.toUtf8().size() + 1;
        if (lines.isEmpty() || length + size > kMaxTargetsLength) {
            lines.append(QStringList());
            length = 0;
        }
        lines.last().append(nick);
        length += size;
    }
    return lines;
}

// A nick, not a mask, a channel or a list
bool isWatchableNick(const QString &nick)
{
    if (nick.isEmpty() || QStringLiteral("#&:$").contains(nick.front()))
        return false;
    return std::none_of(nick.cbegin(), nick.cend(),
                        [](QChar c) { return c.isSpace() || QStringLiteral(",*?!@").contains(c); });
}

// IRCv3 capabilities we understand.
const QSet<QString> kWantedCaps = {
    QStringLiteral("account-notify"),
    QStringLiteral("account-tag"),
    QStringLiteral("away-notify"),
    QStringLiteral("batch"),
    QStringLiteral("cap-notify"),
    // The history kept by the server or a bouncer (soju, Ergo): what was
    // said while we were away, asked for by IrcSession
    QStringLiteral("chathistory"),
    QStringLiteral("draft/account-registration"),
    QStringLiteral("draft/chathistory"),
    QStringLiteral("chghost"),
    // How far each conversation was read, shared by the user's clients
    // (soju, Ergo): read on a phone, no longer unread here (IrcSession)
    QStringLiteral("draft/read-marker"),
    // A message of several lines (a paste) as one, sent and received in a
    // batch (Ergo): IrcSession
    QStringLiteral("draft/multiline"),
    // Messages deleted by their author, or a moderator (Ergo, soju): IrcSession
    QStringLiteral("draft/message-redaction"),
    QStringLiteral("echo-message"),
    QStringLiteral("extended-join"),
    QStringLiteral("invite-notify"),
    QStringLiteral("message-tags"),
    QStringLiteral("multi-prefix"),
    QStringLiteral("server-time"),
    QStringLiteral("setname"),
    // The networks of a bouncer (soju), each shown on its own: IrcSession
    // lists them on the connection to the bouncer itself, and the others
    // are bound to one (BOUNCER BIND)
    QString(Bouncer::Cap),
    QString(Bouncer::NotifyCap),
    // FAIL, WARN and NOTE of any command, rather than numerics or notices
    // of the server's own (Ergo, InspIRCd, UnrealIRCd): IrcSession
    QStringLiteral("standard-replies"),
    QStringLiteral("userhost-in-names"),
    // ZNC's playback module: its buffers are played back when asked, from
    // where we left (IrcSession), not all of them on each connection
    QStringLiteral("znc.in/playback"),
};

bool isProxyError(QAbstractSocket::SocketError error)
{
    switch (error) {
    case QAbstractSocket::ProxyAuthenticationRequiredError:
    case QAbstractSocket::ProxyConnectionRefusedError:
    case QAbstractSocket::ProxyConnectionClosedError:
    case QAbstractSocket::ProxyConnectionTimeoutError:
    case QAbstractSocket::ProxyNotFoundError:
    case QAbstractSocket::ProxyProtocolError:
        return true;
    default:
        return false;
    }
}

} // namespace

QString IrcConnection::Settings::Proxy::nameOf(Type type)
{
    switch (type) {
    case Socks5:
        return QStringLiteral("socks5");
    case Http:
        return QStringLiteral("http");
    case None:
        break;
    }
    return {};
}

IrcConnection::Settings::Proxy::Type IrcConnection::Settings::Proxy::typeNamed(const QString &name)
{
    const QString lower = name.trimmed().toLower();
    if (lower == QLatin1String("socks5") || lower == QLatin1String("socks"))
        return Socks5;
    if (lower == QLatin1String("http") || lower == QLatin1String("https"))
        return Http;
    return None;
}

IrcConnection::IrcConnection(QObject *parent)
    : QObject(parent)
    , m_socket(new QSslSocket(this))
{
    connect(m_socket, &QSslSocket::connected, this, [this] {
        m_reachedServer = true;
        if (!secureTransport())
            onTransportReady();
    });
    connect(m_socket, &QSslSocket::encrypted, this, &IrcConnection::onTransportReady);
    connect(m_socket, &QSslSocket::readyRead, this, &IrcConnection::onReadyRead);
    connect(m_socket, &QSslSocket::disconnected, this, &IrcConnection::handleClosed);
    connect(m_socket, &QSslSocket::sslErrors, this, [this](const QList<QSslError> &errors) {
        const QSslCertificate certificate = m_socket->peerCertificate();
        if (!certificate.isNull()
            && m_settings.trustedCertificates.contains(fingerprint(certificate), Qt::CaseInsensitive)) {
            m_socket->ignoreSslErrors(); // the user trusted this very certificate
            return;
        }
        if (m_certificateRejected)
            return; // some TLS backends report the errors more than once
        m_certificateRejected = true;
        for (const QSslError &e : errors)
            emit statusMessage(tr("TLS error: %1").arg(e.errorString()), true);
        emit certificateRejected(certificate, errors);
    });
    connect(m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (!m_certificateRejected) { // the refused certificate was told already
            // The errors of the proxy say which one, as do all those before
            // the server is reached through it (not all are told as the
            // proxy's: macOS)
            const bool atProxy = isProxyError(error) || (m_settings.proxy.isUsed() && !m_reachedServer);
            const QString text = atProxy ? tr("Proxy %1:%2: %3")
                                               .arg(m_settings.proxy.host, QString::number(m_settings.proxy.port),
                                                    m_socket->errorString())
                                         : m_socket->errorString();
            emit statusMessage(text, true);
        }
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
        enqueue(IrcMessage::make(QStringLiteral("PING"), {QStringLiteral("adirc")}).serialize(m_settings.encoding));
    });

    m_reclaimTimer.setSingleShot(true);
    connect(&m_reclaimTimer, &QTimer::timeout, this, &IrcConnection::checkReclaim);
    m_watchTimer.setSingleShot(true);
    connect(&m_watchTimer, &QTimer::timeout, this, &IrcConnection::checkWatched);
}

void IrcConnection::setSettings(const Settings &settings)
{
    if (settings.nick != m_settings.nick || m_wantedNick.isEmpty()) {
        // A nick chosen in the settings replaces the one being taken back
        if (m_reclaiming)
            stopReclaim();
        m_wantedNick = settings.nick;
    }
    // Another server: what the previous one asked of a connection in clear
    // no longer holds
    if (settings.host != m_settings.host || settings.port != m_settings.port || settings.tls != m_settings.tls)
        m_upgradePort = 0;
    m_settings = settings;
}

QString IrcConnection::nickToReclaim() const
{
    return m_reclaiming && m_state == Connected ? fitNick(m_wantedNick) : QString();
}

void IrcConnection::changeNick(const QString &nick)
{
    const QString wanted = nick.trimmed();
    if (wanted.isEmpty())
        return;
    if (m_state == Connected) {
        // Becomes the wanted nick once the server agrees
        m_requestedNick = wanted;
        send(IrcMessage::make(QStringLiteral("NICK"), {wanted}));
        return;
    }
    // Not registered yet: the nick to register with
    m_wantedNick = wanted;
    m_reclaiming = false;
    m_nickAttempts = 0;
    if (m_state == Disconnected)
        return;
    setNick(wanted);
    if (m_state == Registering)
        send(IrcMessage::make(QStringLiteral("NICK"), {wanted}));
}

QHostAddress IrcConnection::localAddress() const
{
    return m_socket->localAddress();
}

QString IrcConnection::fingerprint(const QSslCertificate &certificate)
{
    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex());
}

void IrcConnection::open()
{
    if (m_settings.host.isEmpty() || m_socket->state() != QAbstractSocket::UnconnectedState)
        return;

    m_reconnectTimer.stop();
    m_userClosed = false;
    m_certificateRejected = false;
    m_reachedServer = false;

    // Not around a proxy that is to be used
    if (m_settings.proxy.isUsed() && (m_settings.proxy.host.isEmpty() || m_settings.proxy.port == 0)) {
        emit statusMessage(tr("Not connecting: the proxy has no address or no port."), true);
        return;
    }

    // Our certificate, read anew each time (it may have been renewed). Not
    // without it: the network would not know us.
    m_clientCertificateInUse = false;
    QSslConfiguration tls = m_socket->sslConfiguration();
    tls.setLocalCertificateChain({});
    tls.setPrivateKey(QSslKey());
    if (secureTransport() && !m_settings.clientCertificate.isEmpty()) {
        const ClientCertificate own = ClientCertificate::load(m_settings.clientCertificate);
        if (!own.isUsable()) {
            emit statusMessage(tr("Not connecting: the client certificate %1 cannot be used, as %2.")
                                   .arg(QDir::toNativeSeparators(m_settings.clientCertificate), own.error),
                               true);
            return;
        }
        tls.setLocalCertificate(own.certificate);
        tls.setPrivateKey(own.key);
        m_clientCertificateInUse = true;
    }
    m_socket->setSslConfiguration(tls);

    m_readBuffer.clear();
    m_sendQueue.clear();
    m_tokens = kFloodBurst;
    m_awaitingPong = false;
    m_nickAttempts = 0;
    m_reclaiming = false;
    m_requestedNick.clear();
    setNick(m_wantedNick);
    setState(Connecting);

    // Through the proxy, which finds the server by its name; otherwise as
    // the application has it (directly)
    const Settings::Proxy &proxy = m_settings.proxy;
    const QString secure = secureTransport() ? tr(" (TLS)") : QString();
    if (proxy.isUsed()) {
        QNetworkProxy through(proxy.type == Settings::Proxy::Socks5 ? QNetworkProxy::Socks5Proxy
                                                                     : QNetworkProxy::HttpProxy,
                              proxy.host, proxy.port, proxy.user, proxy.password);
        through.setCapabilities(through.capabilities() | QNetworkProxy::TunnelingCapability
                                | QNetworkProxy::HostNameLookupCapability);
        m_socket->setProxy(through);
        const QString text = proxy.type == Settings::Proxy::Socks5
                                 ? tr("Connecting to %1:%2%3 through the SOCKS5 proxy %4:%5…")
                                 : tr("Connecting to %1:%2%3 through the HTTP proxy %4:%5…");
        emit statusMessage(text.arg(m_settings.host, QString::number(transportPort()), secure, proxy.host,
                                    QString::number(proxy.port)),
                           false);
    } else {
        m_socket->setProxy(QNetworkProxy(QNetworkProxy::DefaultProxy));
        emit statusMessage(tr("Connecting to %1:%2%3…").arg(m_settings.host).arg(transportPort()).arg(secure), false);
    }

    if (secureTransport())
        m_socket->connectToHostEncrypted(m_settings.host, transportPort());
    else
        m_socket->connectToHost(m_settings.host, transportPort());
}

void IrcConnection::setStsPolicy(quint16 port, const QDateTime &until)
{
    m_stsPort = port;
    m_stsUntil = until;
}

bool IrcConnection::stsActive() const
{
    return m_stsPort != 0 && QDateTime::currentDateTimeUtc() < m_stsUntil;
}

bool IrcConnection::secureTransport() const
{
    return m_settings.tls || m_upgradePort != 0 || stsActive();
}

quint16 IrcConnection::transportPort() const
{
    if (stsActive())
        return m_stsPort;
    if (m_upgradePort)
        return m_upgradePort;
    return m_settings.port;
}

// The sts capability (IRCv3 STS): never asked for, it is the server's word.
// In clear with a port: closed at once, to come back with TLS on that port.
// With TLS with a duration: the policy, kept by the session. Other parts, or
// a part on the wrong kind of connection: ignored. True when leaving.
bool IrcConnection::handleSts(const QString &value)
{
    std::optional<quint16> port;
    std::optional<qint64> duration;
    bool preload = false;
    for (const QString &token : value.split(u',', Qt::SkipEmptyParts)) {
        const QString key = token.section(u'=', 0, 0).trimmed().toLower();
        const QString v = token.section(u'=', 1).trimmed();
        bool ok = false;
        if (key == QLatin1String("port") && !port) {
            const uint p = v.toUInt(&ok);
            if (ok && p > 0 && p < 65536)
                port = quint16(p);
        } else if (key == QLatin1String("duration") && !duration) {
            const qint64 d = v.toLongLong(&ok);
            if (ok && d >= 0)
                duration = d;
        } else if (key == QLatin1String("preload")) {
            preload = true;
        }
    }
    if (!m_socket->isEncrypted()) {
        if (!port)
            return false;
        emit statusMessage(tr("The server asks for a secure connection (STS): connecting again with TLS on port %1.")
                               .arg(*port),
                           false);
        m_upgradePort = *port;
        m_reconnectAfterClose = true;
        m_readBuffer.clear(); // nothing more read in clear
        m_socket->abort();
        return true;
    }
    if (duration)
        emit stsPolicy(transportPort(), *duration, preload);
    return false;
}

void IrcConnection::close(const QString &quitMessage)
{
    m_userClosed = true;
    m_reconnectTimer.stop();

    if (m_state == Disconnected)
        return;

    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        const QString reason = quitMessage.isEmpty() ? QStringLiteral("adIRC") : quitMessage;
        m_socket->write(IrcMessage::make(QStringLiteral("QUIT"), {reason}).serialize(m_settings.encoding));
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
    noteUserCommand(message);
    bool lossy = false;
    enqueue(message.serialize(m_settings.encoding, &lossy));
    emit commandSent(message.command.toUpper());
    if (lossy)
        emit unwritableSent(message);
}

bool IrcConnection::sendIfIdle(const IrcMessage &message)
{
    // One token kept for the user's next line
    if (m_socket->state() != QAbstractSocket::ConnectedState || !m_sendQueue.isEmpty() || m_tokens < 2)
        return false;
    enqueue(message.serialize(m_settings.encoding));
    return true;
}

void IrcConnection::sendRaw(const QString &line)
{
    QString clean = line;
    clean.remove(u'\r');
    clean.remove(u'\n');
    if (clean.isEmpty())
        return;
    const IrcMessage message = IrcMessage::parse(clean.toUtf8());
    noteUserCommand(message);
    bool lossy = false;
    enqueue(IrcMessage::encodeLine(clean, m_settings.encoding, &lossy) + "\r\n");
    emit commandSent(message.command.toUpper());
    if (lossy)
        emit unwritableSent(message);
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
    m_capValues.clear();
    m_enabledCaps.clear();
    m_isupport.clear();
    m_refusedNick.clear();
    m_capNegotiating = true;
    resetSasl();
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

        const IrcMessage msg = IrcMessage::parse(line, m_settings.encoding);
        if (!msg.isValid())
            continue;

        // Observers see the message with the state *before* it is applied
        // (e.g. the old nick on a NICK change). The answers to our own nick
        // checks are not shown.
        if (!isOwnQueryReply(msg))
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
    m_reclaimTimer.stop();
    m_sendQueue.clear();
    m_readBuffer.clear();
    m_capNegotiating = false;
    resetSasl();
    m_reclaiming = false;
    m_reclaimAttempt = false;
    m_watchTimer.stop();
    m_watchStarted = false;
    m_polled.clear();
    m_presence.clear();
    m_monitored.clear();
    m_monitorFull = false;
    m_isonAsked.clear();
    m_requestedNick.clear();
    setState(Disconnected);
    emit statusMessage(tr("Disconnected"), false);

    if (m_reconnectAfterClose) {
        m_reconnectAfterClose = false;
        QTimer::singleShot(0, this, &IrcConnection::open);
        return;
    }

    // A certificate the user did not trust would be refused again
    if (!m_userClosed && m_settings.autoReconnect && !m_certificateRejected) {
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
        m_socket->write(pong.serialize(m_settings.encoding)); // never delayed by flood control
    } else if (cmd == QLatin1String("CAP")) {
        handleCap(m);
    } else if (cmd == QLatin1String("AUTHENTICATE")) {
        if (Scram::algorithmOf(m_saslMechanism)) {
            onScramMessage(m.param(0));
        } else if (m.param(0) == QLatin1String("+") && m_saslMechanism == QLatin1String("EXTERNAL")) {
            // The certificate says who we are: no authorization identity
            enqueue("AUTHENTICATE +\r\n");
        } else if (m.param(0) == QLatin1String("+") && m_saslMechanism == QLatin1String("PLAIN")) {
            const QString user = m_settings.saslUser;
            sendSaslResponse((user + QChar(0) + user + QChar(0) + m_settings.saslPassword).toUtf8());
        }
    } else if (cmd == QLatin1String("001")) {
        setNick(m.param(0));
        m_retryDelay = 3;
        endCapNegotiation();
        setState(Connected);
        if (m_reclaiming && !sameNick(m_nick, fitNick(m_wantedNick)))
            startReclaim();
        else
            m_reclaiming = false;
        m_watchTimer.start(kFirstCheckMs); // or at the end of the welcome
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
    } else if (cmd == QLatin1String("376") || cmd == QLatin1String("422")) {
        // The end of the welcome (MOTD): ISUPPORT is known
        if (m_state == Connected && !m_watchStarted)
            checkWatched();
    } else if (cmd == QLatin1String("433") || cmd == QLatin1String("432") || cmd == QLatin1String("437")) {
        handleNickRefused(m);
    } else if (cmd == QLatin1String("FAIL") && m.param(0).compare(QLatin1String("NICK"), Qt::CaseInsensitive) == 0) {
        // A standard reply: once registered, Ergo refuses a nick reserved
        // for another account with it alone (FAIL NICK NICKNAME_RESERVED
        // <nick>); while registering, the 433 sent with it is the one acted on
        if (m_state == Connected && m.params.size() >= 4)
            nickRefused(m.param(2), false);
    } else if (cmd == QLatin1String("NICK")) {
        if (sameNick(m.nick(), m_nick)) {
            setNick(m.param(0));
            onOwnNickChanged(m.param(0));
        } else {
            if (m_reclaiming && sameNick(m.nick(), fitNick(m_wantedNick)))
                attemptReclaim(); // its holder took another nick
            if (nickKey(m.nick()) != nickKey(m.param(0))) {
                updatePresence({m.nick()}, false);
                updatePresence({m.param(0)}, true);
            }
        }
    } else if (cmd == QLatin1String("QUIT")) {
        if (m_reclaiming && sameNick(m.nick(), fitNick(m_wantedNick)))
            attemptReclaim(); // typically our ghost timing out
        updatePresence({m.nick()}, false);
    } else if (cmd == QLatin1String("JOIN")) {
        if (!sameNick(m.nick(), m_nick))
            updatePresence({m.nick()}, true);
    } else if (cmd == QLatin1String("303")) { // RPL_ISON: those online, of the nicks asked
        const qsizetype asked = isonQueryOf(m);
        if (asked >= 0) {
            const IsonQuery query = m_isonAsked.at(asked);
            m_isonAsked.remove(0, asked + 1); // those before it got no reply
            if (query.ours)
                handleIsonReply(query.nicks, m.param(1).split(u' ', Qt::SkipEmptyParts));
        }
    } else if (cmd == QLatin1String("730") || cmd == QLatin1String("731")) { // RPL_MONONLINE, RPL_MONOFFLINE
        QStringList nicks;
        for (const QString &target : m.param(1).split(u',', Qt::SkipEmptyParts))
            nicks.append(target.section(u'!', 0, 0)); // nick!user@host when online
        const bool online = cmd == QLatin1String("730");
        const QString wanted = fitNick(m_wantedNick);
        if (!online && m_reclaiming
            && std::any_of(nicks.cbegin(), nicks.cend(), [&](const QString &n) { return sameNick(n, wanted); }))
            attemptReclaim();
        updatePresence(nicks, online);
    } else if (cmd == QLatin1String("734")) { // ERR_MONLISTFULL: ISON for those left out
        m_monitorFull = true;
        QStringList refused;
        for (const QString &nick : m.param(2).split(u',', Qt::SkipEmptyParts)) {
            m_monitored.remove(nickKey(nick));
            if (isWatched(nick) && std::none_of(m_polled.cbegin(), m_polled.cend(), [&](const QString &n) {
                    return nickKey(n) == nickKey(nick);
                }))
                refused.append(nick);
        }
        if (!refused.isEmpty()) {
            m_polled += refused;
            ison(refused);
            if (!m_watchTimer.isActive())
                m_watchTimer.start(kWatchIntervalMs);
        }
    } else if (cmd == QLatin1String("903") || cmd == QLatin1String("907")) {
        if (cmd == QLatin1String("903") && Scram::algorithmOf(m_saslMechanism)) {
            if (m_scramVerified)
                emit statusMessage(tr("Signed in with %1, without sending the password.").arg(m_saslMechanism), false);
            else
                emit statusMessage(tr("Signed in with %1, but the server did not prove that it knows the password.")
                                       .arg(m_saslMechanism),
                                   true);
        }
        resetSasl();
        endCapNegotiation();
    } else if ((cmd == QLatin1String("904") || cmd == QLatin1String("905")) && !m_saslNext.isEmpty()) {
        // This mechanism failed: the next one
        emit statusMessage(tr("SASL %1 failed (%2), trying %3…")
                               .arg(m_saslMechanism, m.params.value(m.params.size() - 1), m_saslNext.first()),
                           true);
        nextSaslMechanism();
    } else if (cmd == QLatin1String("902") || cmd == QLatin1String("904") || cmd == QLatin1String("905")
               || cmd == QLatin1String("906")) {
        // Given up by us, who said why: the server only confirms it
        if (!m_saslAborted)
            emit statusMessage(tr("SASL authentication failed: %1").arg(m.params.value(m.params.size() - 1)), true);
        resetSasl();
        endCapNegotiation();
    } else if (cmd == QLatin1String("908")) {
        // RPL_SASLMECHS: those the server has, before it says that ours failed
        const QStringList available = m.param(1).toUpper().split(u',', Qt::SkipEmptyParts);
        m_saslNext.removeIf([&available](const QString &mechanism) { return !available.contains(mechanism); });
    } else if (cmd == QLatin1String("ERROR")) {
        emit statusMessage(m.param(0), true);
    }
}

// 433 in use, 437 temporarily unavailable (held, nick delay), 432 erroneous
void IrcConnection::handleNickRefused(const IrcMessage &m)
{
    const bool invalid = m.command == QLatin1String("432");
    if (m_state == Registering) {
        // The first refusal is about the wanted nick: take it back later,
        // unless the server will never accept it
        if (m_nickAttempts == 0)
            m_reclaiming = !invalid;
        m_refusedNick = m.param(1);
        tryNextNick();
        return;
    }
    if (m_state == Connected)
        nickRefused(m.param(1), invalid);
}

// Connected, a nick we asked for was refused: the one to take back, or the
// user's
void IrcConnection::nickRefused(const QString &refused, bool invalid)
{
    if (m_reclaimAttempt && sameNick(refused, fitNick(m_wantedNick))) {
        m_reclaimAttempt = false; // taken again, or held for a while: wait for the next chance
        if (invalid) {
            emit statusMessage(tr("%1 cannot be used on this server: adIRC stops trying to take it back.").arg(refused),
                               true);
            stopReclaim();
        }
    } else if (!m_requestedNick.isEmpty() && sameNick(refused, fitNick(m_requestedNick))) {
        m_requestedNick.clear();
    }
}

void IrcConnection::onOwnNickChanged(const QString &nick)
{
    const bool requested = !m_requestedNick.isEmpty() && sameNick(nick, fitNick(m_requestedNick));
    if (m_reclaiming) {
        const QString target = fitNick(m_wantedNick);
        if (sameNick(nick, target)) {
            stopReclaim(); // got it back
        } else if (requested) {
            emit statusMessage(tr("You chose %1: adIRC no longer takes %2 back.").arg(nick, target), false);
            stopReclaim();
        }
    }
    if (requested) {
        m_requestedNick.clear();
        m_wantedNick = nick;
    }
}

// Registration, the nick was refused: nick_, nick__, then a short nick with
// digits, which fits the smallest NICKLEN (9)
void IrcConnection::tryNextNick()
{
    if (++m_nickAttempts > kMaxNickAttempts) {
        if (m_nickAttempts == kMaxNickAttempts + 1)
            emit statusMessage(tr("No free nickname found: choose one with /nick."), true);
        return;
    }
    QString next = m_wantedNick;
    if (m_nickAttempts <= 2)
        next += QString(m_nickAttempts, u'_');
    else
        next = next.left(5) + QString::number(QRandomGenerator::global()->bounded(1000, 10000));
    setNick(next);
    send(IrcMessage::make(QStringLiteral("NICK"), {next}));
}

void IrcConnection::startReclaim()
{
    emit statusMessage(tr("%1 is taken, you are connected as %2: adIRC will take %1 back as soon as it is free.")
                           .arg(fitNick(m_wantedNick), m_nick),
                       false);
    m_reclaimAttempt = false;
    m_reclaimTimer.start(kFirstCheckMs);
}

void IrcConnection::stopReclaim()
{
    const QString target = fitNick(m_wantedNick);
    m_reclaiming = false;
    m_reclaimAttempt = false;
    m_reclaimTimer.stop();
    if (!isWatched(target))
        monitorRemove({target});
}

// Every minute while a nick is to be taken back. Where the server has MONITOR,
// it also tells at once when the nick goes offline.
void IrcConnection::checkReclaim()
{
    if (!m_reclaiming || m_state != Connected)
        return;
    const QString target = fitNick(m_wantedNick);
    if (sameNick(m_nick, target)) { // the server shortened the wanted nick
        stopReclaim();
        return;
    }
    m_reclaimAttempt = false; // an unanswered attempt must not block the next ones
    monitorAdd({target});      // where the server can, as soon as it is free
    ison({target});
    m_reclaimTimer.start(kReclaimIntervalMs);
}

void IrcConnection::attemptReclaim()
{
    if (!m_reclaiming || m_reclaimAttempt || m_state != Connected)
        return;
    m_reclaimAttempt = true;
    send(IrcMessage::make(QStringLiteral("NICK"), {fitNick(m_wantedNick)}));
}

// The nick as the server keeps it: longer than NICKLEN, it is cut
QString IrcConnection::fitNick(const QString &nick) const
{
    const int length = m_isupport.value(QStringLiteral("NICKLEN")).toInt();
    return length > 0 ? nick.left(length) : nick;
}

// The answers to our own presence checks and nick attempts, not shown to
// the user
bool IrcConnection::isOwnQueryReply(const IrcMessage &m) const
{
    const QString &cmd = m.command;
    if (cmd == QLatin1String("303")) {
        const qsizetype asked = isonQueryOf(m);
        return asked >= 0 && m_isonAsked.at(asked).ours;
    }
    if (cmd == QLatin1String("730") || cmd == QLatin1String("731"))
        return areMonitored(m.param(1));
    if (cmd == QLatin1String("734"))
        return areMonitored(m.param(2));
    if (cmd == QLatin1String("433") || cmd == QLatin1String("432") || cmd == QLatin1String("437"))
        return m_state == Connected && m_reclaimAttempt && sameNick(m.param(1), fitNick(m_wantedNick));
    // The same, as a standard reply; while registering, a refusal already
    // told by its 433 (Ergo sends both)
    if (cmd == QLatin1String("FAIL") && m.param(0).compare(QLatin1String("NICK"), Qt::CaseInsensitive) == 0
        && m.params.size() >= 4) {
        if (m_state == Registering)
            return !m_refusedNick.isEmpty() && sameNick(m.param(2), m_refusedNick);
        return m_state == Connected && m_reclaimAttempt && sameNick(m.param(2), fitNick(m_wantedNick));
    }
    return false;
}

// ---------------------------------------------------------------------------
// Presence: friends, and the nick to take back
// ---------------------------------------------------------------------------

void IrcConnection::setWatchedNicks(const QStringList &nicks)
{
    QStringList watched;
    QSet<QString> keys;
    for (const QString &raw : nicks) {
        const QString nick = raw.trimmed();
        if (isWatchableNick(nick) && !keys.contains(nickKey(nick))) {
            keys.insert(nickKey(nick));
            watched.append(nick);
        }
    }
    QStringList added, removed;
    for (const QString &nick : std::as_const(watched)) {
        if (!isWatched(nick))
            added.append(nick);
    }
    for (const QString &nick : std::as_const(m_watched)) {
        if (!keys.contains(nickKey(nick)))
            removed.append(nick);
    }
    m_watched = watched;

    for (const QString &nick : std::as_const(removed)) {
        const QString key = nickKey(nick);
        m_presence.remove(key);
        m_polled.removeIf([&](const QString &n) { return nickKey(n) == key; });
    }
    if (m_state != Connected || !m_watchStarted)
        return; // all checked once connected
    // The nick to take back stays followed
    const QString reclaimed = m_reclaiming ? nickKey(fitNick(m_wantedNick)) : QString();
    removed.removeIf([&](const QString &n) { return nickKey(n) == reclaimed; });
    monitorRemove(removed);
    const QStringList rest = monitorAdd(added);
    if (!rest.isEmpty()) {
        m_polled += rest;
        ison(rest);
        if (!m_watchTimer.isActive())
            m_watchTimer.start(kWatchIntervalMs);
    }
}

bool IrcConnection::isWatchable(const QString &nick)
{
    return isWatchableNick(nick);
}

IrcConnection::Presence IrcConnection::presence(const QString &nick) const
{
    const auto it = m_presence.constFind(nickKey(nick));
    if (m_state != Connected || it == m_presence.cend())
        return Unknown;
    return it.value() ? Online : Offline;
}

// The first time after connecting: MONITOR for as many watched nicks as the
// server allows, ISON for the others; then ISON every minute for those
void IrcConnection::checkWatched()
{
    if (m_state != Connected)
        return;
    m_watchTimer.stop();
    if (!m_watchStarted) {
        m_watchStarted = true;
        m_polled = monitorAdd(m_watched);
    }
    if (!m_polled.isEmpty()) {
        ison(m_polled);
        m_watchTimer.start(kWatchIntervalMs);
    }
}

// What the server says of nicks: the watched ones whose presence was not
// known, or changed, are announced
void IrcConnection::updatePresence(const QStringList &nicks, bool online)
{
    QStringList first, changed;
    for (const QString &nick : nicks) {
        if (nick.isEmpty() || !isWatched(nick))
            continue;
        const QString key = nickKey(nick);
        const auto it = m_presence.constFind(key);
        const bool known = it != m_presence.cend();
        if (known && it.value() == online)
            continue;
        (known ? changed : first).append(nick);
        m_presence.insert(key, online);
    }
    if (!first.isEmpty())
        emit presenceChanged(first, online, true);
    if (!changed.isEmpty())
        emit presenceChanged(changed, online, false);
}

// MONITOR + for as many of these nicks as the server allows: the others are
// returned, to be checked with ISON
QStringList IrcConnection::monitorAdd(const QStringList &nicks)
{
    if (!m_isupport.contains(QStringLiteral("MONITOR")) || m_monitorFull)
        return nicks;
    const qsizetype limit = m_isupport.value(QStringLiteral("MONITOR")).toInt(); // none: 0
    QStringList added, rest;
    for (const QString &nick : nicks) {
        const QString key = nickKey(nick);
        if (m_monitored.contains(key))
            continue;
        if (limit > 0 && m_monitored.size() >= limit) {
            rest.append(nick);
            continue;
        }
        m_monitored.insert(key);
        added.append(nick);
    }
    for (const QStringList &line : inLines(added))
        send(IrcMessage::make(QStringLiteral("MONITOR"), {QStringLiteral("+"), line.join(u',')}));
    return rest;
}

void IrcConnection::monitorRemove(const QStringList &nicks)
{
    QStringList removed;
    for (const QString &nick : nicks) {
        if (m_monitored.remove(nickKey(nick)))
            removed.append(nick);
    }
    for (const QStringList &line : inLines(removed))
        send(IrcMessage::make(QStringLiteral("MONITOR"), {QStringLiteral("-"), line.join(u',')}));
}

// Whether all these targets of a MONITOR reply ("nick!user@host,nick2") are
// followed by us, not by the user
bool IrcConnection::areMonitored(const QString &targets) const
{
    const QStringList list = targets.split(u',', Qt::SkipEmptyParts);
    return !list.isEmpty() && std::all_of(list.cbegin(), list.cend(), [this](const QString &target) {
        return m_monitored.contains(nickKey(target.section(u'!', 0, 0)));
    });
}

void IrcConnection::ison(const QStringList &nicks)
{
    for (const QStringList &line : inLines(nicks)) {
        m_isonAsked.append({line, true});
        if (m_isonAsked.size() > kMaxIsonAsked)
            m_isonAsked.removeFirst();
        enqueue(IrcMessage::make(QStringLiteral("ISON"), line).serialize(m_settings.encoding));
    }
}

// An ISON the user sends: its reply is theirs to see
void IrcConnection::noteUserCommand(const IrcMessage &message)
{
    if (m_state != Connected || message.command.compare(QLatin1String("ISON"), Qt::CaseInsensitive) != 0)
        return;
    QStringList nicks;
    for (const QString &param : message.params)
        nicks += param.split(u' ', Qt::SkipEmptyParts);
    if (nicks.isEmpty())
        return;
    m_isonAsked.append({nicks, false});
    if (m_isonAsked.size() > kMaxIsonAsked)
        m_isonAsked.removeFirst();
}

// The ISON that a reply answers: the oldest one that asked for all the nicks
// the reply says online (any before it got no reply). -1: none of ours.
qsizetype IrcConnection::isonQueryOf(const IrcMessage &reply) const
{
    QSet<QString> online;
    for (const QString &nick : reply.param(1).split(u' ', Qt::SkipEmptyParts))
        online.insert(nickKey(nick));
    for (qsizetype i = 0; i < m_isonAsked.size(); ++i) {
        QSet<QString> asked;
        for (const QString &nick : m_isonAsked.at(i).nicks)
            asked.insert(nickKey(nick));
        if (asked.contains(online))
            return i;
    }
    return -1;
}

void IrcConnection::handleIsonReply(const QStringList &asked, const QStringList &online)
{
    QSet<QString> onlineKeys;
    for (const QString &nick : online)
        onlineKeys.insert(nickKey(nick));
    const QString wanted = fitNick(m_wantedNick);
    if (m_reclaiming && !onlineKeys.contains(nickKey(wanted))
        && std::any_of(asked.cbegin(), asked.cend(), [&](const QString &n) { return sameNick(n, wanted); }))
        attemptReclaim();
    QStringList offline;
    std::copy_if(asked.cbegin(), asked.cend(), std::back_inserter(offline),
                 [&](const QString &n) { return !onlineKeys.contains(nickKey(n)); });
    updatePresence(online, true);
    updatePresence(offline, false);
}

// A nick as the server compares them (ISUPPORT CASEMAPPING): in rfc1459,
// {}|^ are the lower case of []\~
QString IrcConnection::nickKey(const QString &nick) const
{
    QString key = nick.toLower();
    const QString mapping = m_isupport.value(QStringLiteral("CASEMAPPING"), QStringLiteral("rfc1459"));
    const bool strict = mapping == QLatin1String("strict-rfc1459") || mapping == QLatin1String("rfc1459-strict");
    if (mapping != QLatin1String("rfc1459") && !strict)
        return key;
    for (QChar &c : key) {
        if (c == u'[')
            c = u'{';
        else if (c == u']')
            c = u'}';
        else if (c == u'\\')
            c = u'|';
        else if (c == u'~' && !strict)
            c = u'^';
    }
    return key;
}

bool IrcConnection::isWatched(const QString &nick) const
{
    const QString key = nickKey(nick);
    return std::any_of(m_watched.cbegin(), m_watched.cend(), [&](const QString &w) { return nickKey(w) == key; });
}

bool IrcConnection::wantsCap(const QString &cap) const
{
    if (cap == QLatin1String("sasl"))
        return m_capNegotiating && !saslMechanisms().isEmpty();
    // What changes on the bouncer: its own connection hears it
    if (cap == Bouncer::NotifyCap)
        return m_settings.bouncerNetwork.isEmpty();
    // Not both ways of getting the history: chathistory, when there is
    if (cap == QLatin1String("znc.in/playback")
        && (m_availableCaps.contains(QStringLiteral("draft/chathistory"))
            || m_availableCaps.contains(QStringLiteral("chathistory"))))
        return false;
    return kWantedCaps.contains(cap);
}

// The SASL mechanisms to try, in order: our certificate first (no password
// sent), then the account and its password, when there is one: with SCRAM,
// which does not send it either, where the server lists it (the strongest
// only), then PLAIN. A server that lists its own (sasl=PLAIN,EXTERNAL) is
// not asked for others; one that does not is not asked for SCRAM.
QStringList IrcConnection::saslMechanisms() const
{
    const QStringList offered = m_capValues.value(QStringLiteral("sasl")).toUpper().split(u',', Qt::SkipEmptyParts);
    const auto offers = [&offered](const QString &mechanism) { return offered.isEmpty() || offered.contains(mechanism); };
    QStringList mechanisms;
    if (m_clientCertificateInUse && offers(QStringLiteral("EXTERNAL")))
        mechanisms << QStringLiteral("EXTERNAL");
    if (!m_settings.saslUser.isEmpty() && !m_settings.saslPassword.isEmpty()) {
        for (const QString &scram : {QStringLiteral("SCRAM-SHA-512"), QStringLiteral("SCRAM-SHA-256")}) {
            if (offered.contains(scram)) {
                mechanisms << scram;
                break;
            }
        }
        if (offers(QStringLiteral("PLAIN")))
            mechanisms << QStringLiteral("PLAIN");
    }
    return mechanisms;
}

void IrcConnection::nextSaslMechanism()
{
    // Nothing kept from the one before
    m_scram.reset();
    m_scramVerified = false;
    m_saslReceived.clear();
    ++m_saslRound;
    if (m_saslNext.isEmpty()) {
        m_saslMechanism.clear();
        endCapNegotiation();
        return;
    }
    m_saslMechanism = m_saslNext.takeFirst();
    enqueue("AUTHENTICATE " + m_saslMechanism.toLatin1() + "\r\n");
}

// No SASL under way, or no longer
void IrcConnection::resetSasl()
{
    m_saslMechanism.clear();
    m_saslNext.clear();
    m_scram.reset();
    m_scramVerified = false;
    m_saslReceived.clear();
    m_saslAborted = false;
    ++m_saslRound;
}

// In base64, in parts of 400 characters; "+" after a part of exactly 400,
// or for nothing
void IrcConnection::sendSaslResponse(const QByteArray &response)
{
    const QByteArray payload = response.toBase64();
    for (qsizetype i = 0; i < payload.size(); i += 400)
        enqueue("AUTHENTICATE " + payload.mid(i, 400) + "\r\n");
    if (payload.size() % 400 == 0)
        enqueue("AUTHENTICATE +\r\n");
}

// SCRAM, one message at a time: ours first, when the server says "+"; then
// our proof, from its first message (r=, s=, i=), computed away from the
// window as it takes time; then its own proof, checked
void IrcConnection::onScramMessage(const QString &part)
{
    if (m_saslAborted)
        return;
    // A message of the server comes in parts of 400 characters
    if (part != QLatin1String("+"))
        m_saslReceived += part.toLatin1();
    if (part.size() == 400)
        return;
    const QByteArray received = std::exchange(m_saslReceived, {});

    if (!m_scram) {
        m_scram.emplace(*Scram::algorithmOf(m_saslMechanism), m_settings.saslUser);
        sendSaslResponse(m_scram->clientFirst());
        return;
    }
    const auto decoded = QByteArray::fromBase64Encoding(received, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        abortSasl(Scram::notUnderstood());
        return;
    }
    QString error;
    if (!m_scram->hasServerFirst()) {
        if (!m_scram->readServerFirst(decoded.decoded, &error)) {
            abortSasl(error);
            return;
        }
        // The answer of an attempt since gone is dropped
        const int round = m_saslRound;
        auto salted = std::make_shared<QByteArray>();
        QThread *worker = QThread::create([salted, algorithm = m_scram->algorithm(), password = m_settings.saslPassword,
                                           salt = m_scram->salt(), iterations = m_scram->iterations()] {
            *salted = Scram::saltedPassword(algorithm, password, salt, iterations);
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        connect(worker, &QThread::finished, this, [this, salted, round] {
            if (round == m_saslRound && m_scram)
                sendSaslResponse(m_scram->clientFinal(*salted));
        });
        worker->start();
        return;
    }
    // Its proof, before ours was sent, is not one
    if (!m_scram->hasClientFinal()) {
        abortSasl(Scram::notUnderstood());
        return;
    }
    if (!m_scram->readServerFinal(decoded.decoded, &error)) {
        abortSasl(error);
        return;
    }
    m_scramVerified = true;
    enqueue("AUTHENTICATE +\r\n");
}

// Given up on our side (what the server said of SCRAM is wrong, or
// refuses): said here, and not tried with another mechanism, which would
// send the password to this server
void IrcConnection::abortSasl(const QString &why)
{
    emit statusMessage(tr("SASL %1 failed: %2. Not signed in.").arg(m_saslMechanism, why), true);
    m_saslNext.clear();
    m_saslAborted = true;
    m_scram.reset();
    ++m_saslRound;
    enqueue("AUTHENTICATE *\r\n");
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
            if (name == QLatin1String("sts")) {
                if (handleSts(c.section(u'=', 1)))
                    return;
                continue;
            }
            m_availableCaps.insert(name);
            m_capValues.insert(name, c.section(u'=', 1));
            if (sub == QLatin1String("NEW") && wantsCap(name) && !m_enabledCaps.contains(name))
                request << name;
        }
        if (sub == QLatin1String("LS") && !more) {
            for (const QString &name : std::as_const(m_availableCaps)) {
                if (wantsCap(name))
                    request << name;
            }
            // An account without its password (not entered yet, after
            // an import): not tried, the server would turn it down
            if (!m_settings.saslUser.isEmpty() && m_settings.saslPassword.isEmpty() && !m_clientCertificateInUse)
                emit statusMessage(tr("The SASL account %1 has no password: not signed in to it.")
                                       .arg(m_settings.saslUser),
                                   true);
            else if (!m_settings.saslUser.isEmpty() && saslMechanisms().isEmpty())
                emit statusMessage(tr("The server does not offer SASL with a password: not signed in to the account %1.")
                                       .arg(m_settings.saslUser),
                                   true);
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
            if (caps.contains(QLatin1String("sasl"))) {
                m_saslNext = saslMechanisms();
                nextSaslMechanism();
            } else {
                endCapNegotiation();
            }
        }
    } else if (sub == QLatin1String("NAK")) {
        endCapNegotiation();
    } else if (sub == QLatin1String("DEL")) {
        for (const QString &c : caps) {
            // STS cannot be taken back so
            if (c == QLatin1String("sts"))
                continue;
            m_availableCaps.remove(c);
            m_capValues.remove(c);
            m_enabledCaps.remove(c);
        }
    }
}

void IrcConnection::endCapNegotiation()
{
    if (!m_capNegotiating)
        return;
    m_capNegotiating = false;
    // A network of the bouncer: chosen before the end of the registration,
    // once signed in (soju binds only an account)
    if (!m_settings.bouncerNetwork.isEmpty()) {
        if (!m_enabledCaps.contains(Bouncer::Cap)) {
            emit statusMessage(tr("The bouncer no longer offers its networks one by one: this one cannot be "
                                  "reached."),
                               true);
            QMetaObject::invokeMethod(this, [this] { close(); }, Qt::QueuedConnection);
            return;
        }
        send(IrcMessage::make(QStringLiteral("BOUNCER"), {QStringLiteral("BIND"), m_settings.bouncerNetwork}));
    }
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
