// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircsession.h"

#include "bouncer.h"
#include "certificateinfo.h"
#include "channellistmodel.h"
#include "highlighter.h"
#include "ircformatter.h"
#include "messagelog.h"
#include "nickcolor.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSysInfo>

#include <algorithm>
#include <utility>

namespace {

bool sameName(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

// Messages to services that carry a password are not written to the logs
bool isSensitive(const QString &text)
{
    static const QStringList verbs = {
        QStringLiteral("IDENTIFY"), QStringLiteral("LOGIN"),   QStringLiteral("AUTH"),
        QStringLiteral("REGISTER"), QStringLiteral("GHOST"),   QStringLiteral("RECOVER"),
        QStringLiteral("REGAIN"),   QStringLiteral("RELEASE"), QStringLiteral("SETPASS"),
    };
    return verbs.contains(text.section(u' ', 0, 0, QString::SectionSkipEmpty), Qt::CaseInsensitive);
}

// A message that logs in to a service: NickServ IDENTIFY, QuakeNet's Q
// AUTH, Undernet's X LOGIN...
bool isLogin(const QString &text)
{
    static const QStringList verbs = {
        QStringLiteral("IDENTIFY"), QStringLiteral("LOGIN"), QStringLiteral("AUTH"), QStringLiteral("CHALLENGEAUTH"),
    };
    return verbs.contains(text.section(u' ', 0, 0, QString::SectionSkipEmpty), Qt::CaseInsensitive);
}

// The conversation of a message to `target`: nick@server
// (Q@CServe.quakenet.org) is the one with nick, where their answers come
QString conversationOf(const QString &target)
{
    const qsizetype at = target.indexOf(u'@');
    return at > 0 ? target.left(at) : target;
}

int utf8Width(QChar c)
{
    const char16_t u = c.unicode();
    return u < 0x80 ? 1 : (u < 0x800 ? 2 : 3);
}

// Splits text into chunks of at most maxBytes UTF-8 bytes, on spaces when
// possible. With `keepSpaces`, the space where it is split ends the chunk
// (the lines of a draft/multiline message, joined again as they were);
// otherwise it is left out.
QStringList splitUtf8(const QString &text, int maxBytes, bool keepSpaces = false)
{
    QStringList out;
    QString rest = text;
    while (rest.toUtf8().size() > maxBytes) {
        int bytes = 0;
        qsizetype cut = 0;
        qsizetype lastSpace = -1;
        for (qsizetype i = 0; i < rest.size(); ++i) {
            const QChar c = rest.at(i);
            const bool pair = c.isHighSurrogate() && i + 1 < rest.size();
            const int w = pair ? 4 : utf8Width(c);
            if (bytes + w > maxBytes)
                break;
            bytes += w;
            if (pair)
                ++i;
            cut = i + 1;
            if (c == u' ')
                lastSpace = i;
        }
        if (cut == 0)
            break;
        if (lastSpace > cut / 2) {
            out << rest.left(keepSpaces ? lastSpace + 1 : lastSpace);
            rest = rest.mid(lastSpace + 1);
        } else {
            out << rest.left(cut);
            rest = rest.mid(cut);
        }
    }
    if (!rest.isEmpty())
        out << rest;
    return out;
}

const QChar kCtcp(0x01);

// The text of a PRIVMSG to `target`, in bytes: 512 - CRLF -
// ":nick!user@host " (worst case) - "PRIVMSG target :"
int textBytes(const QString &target, bool action)
{
    return qMax(100, 400 - int(target.toUtf8().size()) - (action ? 9 : 0));
}

// IRCv3 draft/multiline: a message of several lines, sent in a batch of
// PRIVMSGs; a line with the concat tag follows the one before it on the
// same line. At most kMultilineMax lines of a batch received are kept.
const QLatin1StringView kMultilineBatch("draft/multiline");
const QLatin1StringView kMultilineConcat("draft/multiline-concat");
constexpr qsizetype kMultilineMax = 1000;

// The input: each command, and the lines of text between them ("//" for a
// line of text that starts with "/")
struct InputPart
{
    bool command = false;
    QStringList lines;
};

QList<InputPart> inputParts(const QString &text)
{
    static const QRegularExpression newlines(QStringLiteral("\r\n|\r|\n"));
    QList<InputPart> parts;
    for (const QString &l : text.split(newlines)) {
        if (l.startsWith(u'/') && !l.startsWith(QLatin1String("//"))) {
            parts.append(InputPart{true, {l}});
            continue;
        }
        if (parts.isEmpty() || parts.last().command)
            parts.append(InputPart());
        parts.last().lines << (l.startsWith(QLatin1String("//")) ? l.mid(1) : l);
    }
    return parts;
}

bool isBlank(const QString &line)
{
    return line.trimmed().isEmpty();
}

// The input holds a message for the others: a line of text, or an action
// (/me), not only commands (IRCv3 typing: nothing told for those)
bool writesMessage(const QString &text)
{
    for (const InputPart &part : inputParts(text)) {
        if (!part.command) {
            if (std::any_of(part.lines.cbegin(), part.lines.cend(), [](const QString &l) { return !isBlank(l); }))
                return true;
        } else if (const QString &l = part.lines.first();
                   l.startsWith(QLatin1String("/me "), Qt::CaseInsensitive) && !isBlank(l.mid(4))) {
            return true;
        }
    }
    return false;
}

// An error about a conversation answers a typing notification sent there
// this long before at most
constexpr qint64 kTypingAnswerMs = 30000;

// A standard reply answers a command the user gave this long before at most
constexpr qint64 kAskedAnswerMs = 30000;

// The server's history: the conversations asked for at once (TARGETS), how
// far back when no line was ever logged, and the most kept of one batch
constexpr int kTargetsMax = 50;
constexpr int kFirstHistoryDays = 1;
constexpr int kBatchMax = 5000;

// A time of the server's history: "2026-12-06T10:00:00.000Z"
QString historyTime(const QDateTime &time)
{
    return time.toUTC().toString(Qt::ISODateWithMs);
}

bool isTargetsBatch(const QString &type)
{
    return type == QLatin1String("draft/chathistory-targets") || type == QLatin1String("chathistory-targets");
}

// Batches whose lines are of the past: the server's history, a bouncer's
// playback (ZNC), the conversations with something new
bool isHistoryBatch(const QString &type)
{
    return type == QLatin1String("chathistory") || type == QLatin1String("znc.in/playback") || isTargetsBatch(type);
}

bool isSpoken(int kind)
{
    return kind == MessageModel::Message || kind == MessageModel::Action || kind == MessageModel::Notice;
}

// Netsplits: their line is shown once no more departures (or returns) come
// for kSplitWait ms, kSplitMaxWait ms after the first at the latest. Who
// left is known to come back for kSplitMemory seconds.
constexpr int kSplitWait = 1500;
constexpr int kSplitMaxWait = 10000;
constexpr qint64 kSplitMemory = 30 * 60;

// A login sent to a service: the channels wait for its answer kLoginWaitMs
// at most, then the answer is awaited kLoginLateMs more for the channels
// refused meanwhile for want of it
constexpr int kLoginWaitMs = 5000;
constexpr int kLoginLateMs = 60000;
// Shown in the line: all of them up to kSplitShown, otherwise the first
// kSplitShownFirst and how many others
constexpr qsizetype kSplitShown = 15;
constexpr qsizetype kSplitShownFirst = 12;

const QLatin1StringView kNetsplitBatch("netsplit");
const QLatin1StringView kNetjoinBatch("netjoin");

// The message a message answers (IRCv3 +reply; +draft/reply before it was
// ratified), "" for none
QString replyOf(const IrcMessage &m)
{
    const QString reply = m.tags.value(QStringLiteral("+reply"));
    return reply.isEmpty() ? m.tags.value(QStringLiteral("+draft/reply")) : reply;
}

// The IRCv3 tags of a message, for the scripts
QVariantMap tagsOf(const IrcMessage &m)
{
    QVariantMap tags;
    for (auto it = m.tags.cbegin(); it != m.tags.cend(); ++it)
        tags.insert(it.key(), it.value());
    return tags;
}

} // namespace

IrcSession::IrcSession(const ServerConfig &config, MessageLog *log, QObject *parent)
    : QObject(parent)
    , m_conn(new IrcConnection(this))
    , m_server(new Buffer(config.name.isEmpty() ? config.connection.host : config.name, Buffer::Server, this, this))
    , m_channelList(new ChannelListModel(this))
    , m_log(log)
    , m_logKey(config.logKey.isEmpty() ? config.connection.host.toLower() : config.logKey)
    , m_customName(config.name)
    , m_commands(config.commands)
    , m_ignores(IgnoreList::fromLines(config.ignores))
    , m_autoConnect(config.autoConnect)
    , m_collapsed(config.collapsed)
    , m_notifyLevels(config.notifyLevels)
{
    m_conn->setSettings(config.connection);
    m_bouncerKey = config.bouncer;
    m_shownNick = nick();

    connect(m_conn, &IrcConnection::messageReceived, this, &IrcSession::handleMessage);
    connect(m_conn, &IrcConnection::stateChanged, this, &IrcSession::onStateChanged);
    connect(m_conn, &IrcConnection::registered, this, &IrcSession::onRegistered);
    connect(m_conn, &IrcConnection::nickChanged, this, [this] {
        updateNickPattern();
        notifyNick();
    });
    connect(m_conn, &IrcConnection::statusMessage, this, [this](const QString &text, bool isError) {
        m_server->addMessage(line(isError ? MessageModel::Error : MessageModel::Info, text));
    });
    connect(m_conn, &IrcConnection::presenceChanged, this, &IrcSession::onPresenceChanged);
    // Characters the encoding of the network does not have: told once for
    // the lines of what was given, where it was given (or where it went)
    connect(m_conn, &IrcConnection::unwritableSent, this, [this](const IrcMessage &m) {
        Buffer *b = m_inputIn;
        const QString target = m.param(0);
        if (!b && (m.command == QLatin1String("PRIVMSG") || m.command == QLatin1String("NOTICE")) && !target.isEmpty())
            b = findBuffer(isChannel(target) ? target : conversationOf(target));
        if (!b)
            b = m_server;
        if (m_unwritableIn.contains(b))
            return;
        if (m_unwritableIn.isEmpty())
            QTimer::singleShot(0, this, &IrcSession::showUnwritable);
        m_unwritableIn << b;
    });
    // What the user's input sends: where, for the standard replies to it
    connect(m_conn, &IrcConnection::commandSent, this, [this](const QString &command) {
        if (!m_inputIn || command.isEmpty())
            return;
        Asked &asked = m_askedIn[command];
        asked.buffer = m_inputIn;
        asked.since.start();
    });
    m_friendsFoundTimer.setSingleShot(true);
    m_friendsFoundTimer.setInterval(1500);
    connect(&m_friendsFoundTimer, &QTimer::timeout, this, [this] {
        if (!m_friendsFound.isEmpty())
            info(m_server, tr("Friends online: %1").arg(m_friendsFound.join(QStringLiteral(", "))));
        m_friendsFound.clear();
    });
    m_splitTimer.setSingleShot(true);
    connect(&m_splitTimer, &QTimer::timeout, this, &IrcSession::showSplitLines);
    m_typingTimer.setSingleShot(true);
    connect(&m_typingTimer, &QTimer::timeout, this, &IrcSession::sendTyping);
    m_loginTimer.setSingleShot(true);
    connect(&m_loginTimer, &QTimer::timeout, this, &IrcSession::onLoginTimeout);
    connect(m_conn, &IrcConnection::certificateRejected, this,
            [this](const QSslCertificate &certificate, const QList<QSslError> &errors) {
                const IrcConnection::Settings &s = m_conn->settings();
                // The server requires a secure connection (STS): a certificate
                // that cannot be verified is not to be trusted with a click
                if (m_conn->stsEnforced()) {
                    error(m_server, tr("The certificate of %1 cannot be verified, and the server requires a secure "
                                       "connection (STS): adIRC did not connect. Try again later; if it lasts, the "
                                       "network can say why.")
                                        .arg(s.host));
                    return;
                }
                QVariantMap info = CertificateInfo::describe(certificate);
                QStringList reasons;
                for (const QSslError &e : errors) {
                    if (!reasons.contains(e.errorString()))
                        reasons << e.errorString();
                }
                info.insert(QStringLiteral("errors"), reasons);
                // Not the one the user trusted: renewed, or someone in between
                info.insert(QStringLiteral("changed"), !s.trustedCertificates.isEmpty());
                info.insert(QStringLiteral("host"), s.host);
                info.insert(QStringLiteral("port"), s.port);
                m_rejectedCertificate = info;
                emit rejectedCertificateChanged();
                error(m_server, tr("The certificate of %1 cannot be verified, so adIRC did not connect: "
                                   "connect again to review it.")
                                    .arg(s.host));
                emit certificateRejected();
            });
    if (m_log) {
        connect(m_log, &MessageLog::recentLoaded, this, &IrcSession::onHistoryLoaded);
        // When the last connection ended: what came after was missed
        connect(m_log, &MessageLog::lastSeenLoaded, this, &IrcSession::onLastSeenLoaded);
        m_lastSeenRequest = m_log->requestLastSeen(m_logKey);
    }

    watchBuffer(m_server);
    requestHistory(m_server);

    // The channels are listed (with their history) before the connection
    for (const QString &channel : config.connection.autojoin) {
        if (!findBuffer(channel)) {
            m_buffers.append(createBuffer(channel, Buffer::Channel));
            m_autojoin << channel;
        }
    }
}

QString IrcSession::name() const
{
    if (!m_customName.isEmpty())
        return m_customName;
    return m_networkName.isEmpty() ? host() : m_networkName;
}

void IrcSession::updateName()
{
    if (m_server->name() == name())
        return;
    m_server->setName(name());
    emit nameChanged();
}

void IrcSession::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    emit collapsedChanged();
}

int IrcSession::unreadCount() const
{
    int count = m_server->unreadCount();
    for (const Buffer *b : m_buffers)
        count += b->unreadCount();
    return count;
}

void IrcSession::setNotifyLevel(Buffer *buffer, Buffer::NotifyLevel level)
{
    if (!buffer || buffer == m_server || !m_buffers.contains(buffer))
        return;
    const QString key = buffer->name().toLower();
    bool changed = false;
    if (level == Buffer::NotifyDefault) {
        changed = m_notifyLevels.remove(key);
    } else {
        changed = m_notifyLevels.value(key, Buffer::NotifyDefault) != level;
        m_notifyLevels.insert(key, level);
    }
    buffer->setNotifyLevel(level);
    if (changed)
        emit notifyLevelsChanged();
}

namespace {

const std::pair<Buffer::NotifyLevel, QLatin1StringView> notifyLevelNames[] = {
    {Buffer::NotifyAll, QLatin1StringView("all")},
    {Buffer::NotifyMentions, QLatin1StringView("mentions")},
    {Buffer::NotifyNothing, QLatin1StringView("none")},
};

} // namespace

QStringList IrcSession::formatNotifyLevels(const QHash<QString, Buffer::NotifyLevel> &levels)
{
    QStringList entries;
    for (auto it = levels.cbegin(); it != levels.cend(); ++it) {
        for (const auto &[level, name] : notifyLevelNames) {
            if (level == it.value() && !it.key().isEmpty())
                entries << it.key() + u':' + name;
        }
    }
    entries.sort();
    return entries;
}

QHash<QString, Buffer::NotifyLevel> IrcSession::parseNotifyLevels(const QStringList &entries)
{
    QHash<QString, Buffer::NotifyLevel> levels;
    for (const QString &entry : entries) {
        // Neither a channel nor a nick has a colon
        const qsizetype colon = entry.lastIndexOf(u':');
        const QString name = entry.left(colon).trimmed().toLower();
        const QString word = entry.mid(colon + 1).trimmed().toLower();
        if (colon <= 0 || name.isEmpty() || name.contains(u' '))
            continue;
        for (const auto &[level, levelName] : notifyLevelNames) {
            if (word == levelName)
                levels.insert(name, level);
        }
    }
    return levels;
}

// ---------------------------------------------------------------------------
// Netsplits
// ---------------------------------------------------------------------------

QString IrcSession::splitText(bool over, const Netsplit &split, const QStringList &nicks)
{
    const QString separator = QStringLiteral(", ");
    QString names;
    if (nicks.size() == 1)
        names = nicks.first();
    else if (nicks.size() <= kSplitShown)
        names = tr("%1 and %2").arg(nicks.first(nicks.size() - 1).join(separator), nicks.last());
    else
        names = tr("%1 and %2 others")
                    .arg(nicks.first(kSplitShownFirst).join(separator), QString::number(nicks.size() - kSplitShownFirst));
    const bool one = nicks.size() == 1;
    if (over)
        return (one ? tr("Netsplit over (%1 ↔ %2): %3 is back") : tr("Netsplit over (%1 ↔ %2): %3 are back"))
            .arg(split.server1, split.server2, names);
    return (one ? tr("Netsplit (%1 ↔ %2): %3 has quit") : tr("Netsplit (%1 ↔ %2): %3 have quit"))
        .arg(split.server1, split.server2, names);
}

Netsplit IrcSession::splitOf(const IrcMessage &m, const QString &batchType) const
{
    const auto batch = m_splitBatches.constFind(m.tags.value(QStringLiteral("batch")));
    if (batch != m_splitBatches.cend() && batch->first == batchType && batch->second.isValid())
        return batch->second;
    return m.command == QLatin1String("QUIT") ? Netsplit::fromQuitReason(m.param(0)) : Netsplit();
}

void IrcSession::addToSplitLine(QList<SplitLine> &lines, const QString &channel, const Netsplit &split,
                                const QString &nick, const QDateTime &time)
{
    for (SplitLine &l : lines) {
        if (l.split == split && sameName(l.channel, channel)) {
            if (!l.nicks.contains(nick, Qt::CaseInsensitive))
                l.nicks << nick;
            return;
        }
    }
    lines.append({channel, split, time, {nick}, {}});
}

bool IrcSession::holdAfterSplitLine(const QString &channel, const MessageLine &line)
{
    for (SplitLine &s : m_splitJoins) {
        if (sameName(s.channel, channel)) {
            s.after << line;
            return true;
        }
    }
    return false;
}

void IrcSession::waitForSplitLines()
{
    // Each one that comes waits for the next, up to kSplitMaxWait
    if (!m_splitTimer.isActive()) {
        m_splitWaiting.start();
        m_splitTimer.start(kSplitWait);
        return;
    }
    m_splitTimer.start(int(std::clamp(qint64(kSplitMaxWait) - m_splitWaiting.elapsed(), qint64(0), qint64(kSplitWait))));
}

void IrcSession::showSplitLines()
{
    m_splitTimer.stop();
    const QList<SplitLine> quits = std::exchange(m_splitQuits, {});
    const QList<SplitLine> joins = std::exchange(m_splitJoins, {});
    const auto show = [this](const SplitLine &s, bool over) {
        Buffer *b = findBuffer(s.channel);
        if (!b || b->type() != Buffer::Channel)
            return; // closed meanwhile
        b->addMessage(line(over ? MessageModel::Netjoin : MessageModel::Netsplit, splitText(over, s.split, s.nicks),
                           QString(), s.time));
        for (const MessageLine &l : s.after)
            b->addMessage(l);
    };
    for (const SplitLine &s : quits)
        show(s, false);
    for (const SplitLine &s : joins)
        show(s, true);
    // Those who did not come back in time come back as anyone else
    const QDateTime now = QDateTime::currentDateTime();
    m_splitAway.removeIf([&now](decltype(m_splitAway)::iterator away) { return away->time.secsTo(now) > kSplitMemory; });
}

bool IrcSession::hasMention() const
{
    if (m_server->mention())
        return true;
    return std::any_of(m_buffers.cbegin(), m_buffers.cend(), [](const Buffer *b) { return b->mention(); });
}

Buffer *IrcSession::findBuffer(const QString &name) const
{
    for (Buffer *b : m_buffers) {
        if (sameName(b->name(), name))
            return b;
    }
    return nullptr;
}

Buffer *IrcSession::ensureBuffer(const QString &name, Buffer::Type type)
{
    if (Buffer *b = findBuffer(name))
        return b;
    Buffer *b = createBuffer(name, type);
    m_buffers.append(b);
    emit buffersChanged();
    return b;
}

Buffer *IrcSession::createBuffer(const QString &name, Buffer::Type type)
{
    auto *b = new Buffer(name, type, this, this);
    // As set the last time it was open
    if (type != Buffer::Server)
        b->setNotifyLevel(m_notifyLevels.value(name.toLower(), Buffer::NotifyDefault));
    b->users()->setPrefixOrder(m_prefixSymbols, m_prefixModes);
    b->users()->setUserInfo(&m_users);
    if (type == Buffer::Query)
        b->setActive(true);
    if (type == Buffer::Channel) {
        // The channel list marks the channels we are in
        connect(b, &Buffer::activeChanged, this, [this, b] { m_channelList->setJoined(b->name(), b->isActive()); });
    }
    watchBuffer(b);
    if (type != Buffer::Server) {
        // Read up to there on another device, as the server said before it
        // was open: its lines of the past are not new
        b->markReadUpTo(m_readMarkers.value(name.toLower()));
        if (type == Buffer::Query)
            requestReadMarker(name);
    }
    // Before any line is added: the history then never contains the new lines
    requestHistory(b);
    return b;
}

void IrcSession::watchBuffer(Buffer *buffer)
{
    connect(buffer, &Buffer::messageAdded, this, [this, buffer](const MessageLine &l) {
        logLine(buffer, l);
        emit messageAdded(buffer, l);
    });
    connect(buffer, &Buffer::unreadChanged, this, &IrcSession::unreadChanged);
    // Left: what was asked of the channel no longer matters
    connect(buffer, &Buffer::activeChanged, this, [this, buffer] {
        if (buffer->type() == Buffer::Channel && !buffer->isActive()) {
            const QString key = buffer->name().toLower();
            m_modeRequests.remove(key);
            m_listRequests.remove(key);
            if (m_creationRequest == key)
                m_creationRequest.clear();
        }
    });
}

void IrcSession::closeBuffer(Buffer *buffer)
{
    if (!buffer || buffer == m_server || !m_buffers.contains(buffer))
        return;
    if (buffer->type() == Buffer::Channel) {
        if (buffer->isActive() && isConnected())
            m_conn->send(IrcMessage::make(QStringLiteral("PART"), {buffer->name()}));
        removeAutojoin(buffer->name());
        m_channelList->setJoined(buffer->name(), false);
        // Not joined after a login either
        const auto same = [buffer](const QString &channel) { return sameName(channel, buffer->name()); };
        m_joinAfterLogin.removeIf(same);
        m_needLogin.removeIf(same);
    }
    emit bufferAboutToBeRemoved(buffer);
    m_typingOut.remove(buffer);
    m_historyAfter.remove(buffer);
    m_historyAfterLogs.remove(buffer);
    m_buffers.removeAll(buffer);
    emit buffersChanged();
    emit unreadChanged();
    buffer->deleteLater();
}

bool IrcSession::isChannel(const QString &name) const
{
    return !name.isEmpty() && m_chanTypes.contains(name.at(0));
}

void IrcSession::addAutojoin(const QString &channel)
{
    if (m_autojoin.contains(channel, Qt::CaseInsensitive))
        return;
    m_autojoin << channel;
    emit channelsChanged();
}

void IrcSession::removeAutojoin(const QString &channel)
{
    if (m_autojoin.removeIf([&channel](const QString &c) { return sameName(c, channel); }) > 0)
        emit channelsChanged();
}

ServerConfig IrcSession::config() const
{
    ServerConfig c;
    c.connection = m_conn->settings();
    c.connection.autojoin = m_autojoin;
    c.name = m_customName;
    c.commands = m_commands;
    c.ignores = m_ignores.toLines();
    c.logKey = m_logKey;
    c.bouncer = m_bouncerKey;
    c.autoConnect = m_autoConnect;
    c.collapsed = m_collapsed;
    c.notifyLevels = m_notifyLevels;
    return c;
}

bool IrcSession::applyConfig(const ServerConfig &config)
{
    const IrcConnection::Settings old = m_conn->settings();
    const IrcConnection::Settings &s = config.connection;
    const bool reconnectNeeded = s.host != old.host || s.port != old.port || s.tls != old.tls
                                 || s.user != old.user || s.realName != old.realName || s.password != old.password
                                 || s.saslUser != old.saslUser || s.saslPassword != old.saslPassword
                                 || s.clientCertificate != old.clientCertificate || s.proxy != old.proxy;

    m_conn->setSettings(s);
    if (s.nick != old.nick && m_conn->state() != IrcConnection::Disconnected)
        m_conn->changeNick(s.nick);
    notifyNick();

    m_customName = config.name;
    m_commands = config.commands;
    m_ignores = IgnoreList::fromLines(config.ignores);
    m_autoConnect = config.autoConnect;
    if (config.notifyLevels != m_notifyLevels) {
        m_notifyLevels = config.notifyLevels;
        for (Buffer *b : std::as_const(m_buffers))
            b->setNotifyLevel(m_notifyLevels.value(b->name().toLower(), Buffer::NotifyDefault));
    }
    updateName();

    // Channels removed from the list are left, new ones joined
    const QStringList previous = m_autojoin;
    for (const QString &channel : previous) {
        if (s.autojoin.contains(channel, Qt::CaseInsensitive))
            continue;
        removeAutojoin(channel);
        if (Buffer *b = findBuffer(channel))
            closeBuffer(b);
    }
    QStringList added;
    for (const QString &channel : s.autojoin) {
        if (m_autojoin.contains(channel, Qt::CaseInsensitive))
            continue;
        addAutojoin(channel);
        ensureBuffer(channel, Buffer::Channel);
        added << channel;
    }
    if (isConnected())
        joinChannels(added);

    emit configChanged();
    return reconnectNeeded && m_conn->state() != IrcConnection::Disconnected;
}

void IrcSession::setSecrets(const QString &password, const QString &saslPassword, const QStringList &commands,
                            const QString &proxyPassword)
{
    IrcConnection::Settings s = m_conn->settings();
    s.password = password;
    s.saslPassword = saslPassword;
    s.proxy.password = proxyPassword;
    m_conn->setSettings(s);
    m_commands = commands;
}

void IrcSession::trustCertificate(const QString &fingerprint)
{
    IrcConnection::Settings s = m_conn->settings();
    if (!s.trustedCertificates.contains(fingerprint, Qt::CaseInsensitive))
        s.trustedCertificates << fingerprint.toLower();
    m_conn->setSettings(s);
    m_rejectedCertificate.clear();
    emit rejectedCertificateChanged();
    emit configChanged();
}

void IrcSession::forgetCertificates()
{
    IrcConnection::Settings s = m_conn->settings();
    s.trustedCertificates.clear();
    m_conn->setSettings(s);
    emit configChanged();
}

void IrcSession::serverLine(const QString &text, bool isError)
{
    showLine(m_server, text, isError);
}

void IrcSession::showLine(Buffer *buffer, const QString &text, bool isError)
{
    if (isError)
        error(buffer, text);
    else
        info(buffer, text);
}

void IrcSession::setScriptCommands(const std::function<bool(Buffer *, const QString &, const QString &)> &run,
                                   const std::function<QStringList()> &names)
{
    m_runScriptCommand = run;
    m_scriptCommandNames = names;
}

QVariantMap IrcSession::scriptEventOf(const IrcMessage &m) const
{
    return {{QStringLiteral("nick"), m.nick()},
            {QStringLiteral("user"), m.ident()},
            {QStringLiteral("host"), m.host()},
            {QStringLiteral("self"), sameName(m.nick(), m_conn->nick())},
            {QStringLiteral("time"), m.time().toMSecsSinceEpoch()}};
}

QString IrcSession::logName(const Buffer *buffer)
{
    return buffer->type() == Buffer::Server ? serverLogName() : buffer->name();
}

// ---------------------------------------------------------------------------
// Logs
// ---------------------------------------------------------------------------

void IrcSession::requestHistory(Buffer *buffer)
{
    if (m_log)
        m_historyRequests.insert(m_log->requestRecent(m_logKey, logName(buffer), Backlog), buffer);
}

void IrcSession::onHistoryLoaded(int requestId, const QList<LogEntry> &entries)
{
    const auto it = m_historyRequests.constFind(requestId);
    if (it == m_historyRequests.cend())
        return; // another session's request
    const QPointer<Buffer> buffer = it.value();
    m_historyRequests.erase(it);
    if (!buffer)
        return;

    // Opened during this connection: what the server's history is asked after
    if (m_conn->state() == IrcConnection::Connected && !m_historyAfter.contains(buffer)) {
        QDateTime last;
        for (const LogEntry &e : entries) {
            if (isSpoken(e.kind) && (!last.isValid() || e.time > last))
                last = e.time;
        }
        m_historyAfter.insert(buffer, last);
    }
    if (m_historyAfterLogs.remove(buffer))
        requestServerHistory(buffer);
    if (entries.isEmpty())
        return;

    // Who spoke when, for the arrivals and departures of the history
    // (MessageLine::quiet). Our own were logged without `self` before.
    QHash<QString, QDateTime> spoke;
    const bool channel = buffer->type() == Buffer::Channel;
    QList<MessageLine> lines;
    lines.reserve(entries.size());
    for (const LogEntry &e : entries) {
        MessageLine l;
        l.time = e.time;
        l.kind = e.kind;
        l.sender = e.sender;
        l.text = e.text;
        l.self = e.self;
        l.highlight = e.highlight;
        l.persist = false;
        l.msgid = e.msgid;
        l.replyTo = e.replyTo;
        l.reactions = MessageModel::decodeReactions(e.reactions);
        l.redacted = e.redacted;
        l.redactedBy = e.redactedBy;
        l.redactReason = e.redactReason;
        switch (l.kind) {
        case MessageModel::Message:
        case MessageModel::Action:
        case MessageModel::Notice:
            if (!l.self && !l.sender.isEmpty())
                spoke.insert(l.sender.toLower(), l.time);
            break;
        case MessageModel::Join:
        case MessageModel::Part:
        case MessageModel::Quit:
        case MessageModel::Nick:
            l.self = l.self || sameName(l.sender, m_conn->nick()) || sameName(l.sender, m_conn->settings().nick);
            if (channel && !l.self) {
                const auto last = spoke.constFind(l.sender.toLower());
                l.quiet = last == spoke.cend() || last.value().secsTo(l.time) > Buffer::ActiveSeconds;
            }
            break;
        }
        lines << l;
    }
    buffer->rememberSpeakers(spoke);
    buffer->messages()->prependHistory(lines);
}

void IrcSession::logLine(const Buffer *buffer, const MessageLine &l)
{
    if (!l.persist)
        return;
    switch (l.kind) {
    case MessageModel::Info:
    case MessageModel::Error:
    case MessageModel::Warning:
    case MessageModel::Motd:
    case MessageModel::Separator:
    case MessageModel::Marker:
        return;
    }
    // What the server's history is asked after on the next connection
    if (!m_lastSeen.isValid() || l.time > m_lastSeen)
        m_lastSeen = l.time;
    if (!m_log)
        return;

    LogEntry e;
    e.network = m_logKey;
    e.buffer = logName(buffer);
    e.time = l.time;
    e.kind = l.kind;
    e.sender = l.sender;
    e.text = l.text;
    e.self = l.self;
    e.highlight = l.highlight;
    e.searchable = l.kind == MessageModel::Message || l.kind == MessageModel::Action
                   || l.kind == MessageModel::Notice || l.kind == MessageModel::Topic;
    e.msgid = l.msgid;
    e.replyTo = l.replyTo;
    e.reactions = MessageModel::encodeReactions(l.reactions);
    e.redacted = l.redacted;
    e.redactedBy = l.redactedBy;
    e.redactReason = l.redactReason;
    if (l.redacted)
        e.searchable = false;
    m_log->append(e);
}

bool IrcSession::isLogPending(const Buffer *buffer) const
{
    for (const QPointer<Buffer> &b : m_historyRequests) {
        if (b.data() == buffer)
            return true;
    }
    return false;
}

void IrcSession::onLastSeenLoaded(int requestId, const QDateTime &time)
{
    if (requestId != m_lastSeenRequest)
        return; // another session's
    m_lastSeenRequest = 0;
    m_lastSeenKnown = true;
    if (time.isValid() && (!m_lastSeen.isValid() || time > m_lastSeen))
        m_lastSeen = time;
    // Connected before the logs answered (perhaps not for the first time)
    if (m_conn->state() == IrcConnection::Connected && !m_seenBeforeKnown) {
        if (time.isValid() && (!m_seenBefore.isValid() || time > m_seenBefore))
            m_seenBefore = time;
        m_seenBeforeKnown = true;
        const QList<Batch> held = std::exchange(m_heldBatches, {});
        for (const Batch &batch : held)
            addServerHistory(batch.params.value(0), batch.type, batch.messages);
        if (m_missedWaiting)
            requestMissed();
    }
}

// ---------------------------------------------------------------------------
// The server's history
// ---------------------------------------------------------------------------

bool IrcSession::hasServerHistory() const
{
    return m_conn->hasCap(QStringLiteral("draft/chathistory")) || m_conn->hasCap(QStringLiteral("chathistory"));
}

int IrcSession::historyLimit(int wanted) const
{
    // CHATHISTORY=<most messages per request> (0: no limit)
    const int most = m_conn->isupport(QStringLiteral("CHATHISTORY")).toInt();
    return most > 0 ? qMin(most, wanted) : wanted;
}

void IrcSession::resetServerHistory()
{
    m_batches.clear();
    m_heldBatches.clear();
    m_historyFetches.clear();
    m_historyAsked.clear();
    m_historyAfter.clear();
    m_historyAfterLogs.clear();
    m_missedAsked = false;
    m_missedWaiting = false;
    m_seenBeforeKnown = false;
    // The read markers come again, from the server
    m_readMarkers.clear();
    m_readMarkersAsked.clear();
}

bool IrcSession::isBouncerConnection() const
{
    return m_conn->hasCap(Bouncer::Cap) && bouncerNetwork().isEmpty()
           && m_conn->isupport(Bouncer::NetIdToken).isEmpty();
}

bool IrcSession::isBouncer() const
{
    return isConnected() && m_bouncerListed && isBouncerConnection();
}

QVariantList IrcSession::bouncerNetworkList() const
{
    QStringList ids = m_bouncerNetworks.keys();
    // soju's ids are numbers: in the order the networks were added
    std::sort(ids.begin(), ids.end(), [](const QString &a, const QString &b) {
        bool numberA = false;
        bool numberB = false;
        const qlonglong x = a.toLongLong(&numberA);
        const qlonglong y = b.toLongLong(&numberB);
        if (numberA && numberB)
            return x < y;
        if (numberA != numberB)
            return numberA;
        return a < b;
    });
    QVariantList out;
    for (const QString &id : std::as_const(ids)) {
        const QHash<QString, QString> network = m_bouncerNetworks.value(id);
        QVariantMap map;
        for (auto it = network.cbegin(); it != network.cend(); ++it)
            map.insert(it.key(), it.value());
        map.insert(QStringLiteral("id"), id);
        map.insert(QStringLiteral("label"), Bouncer::nameOf(network));
        out << map;
    }
    return out;
}

namespace {

// The attributes of a network as the bouncer takes them: tls as 1 or 0
QList<std::pair<QString, QString>> bouncerAttributes(const QVariantMap &map)
{
    QList<std::pair<QString, QString>> out;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        const QVariant &value = it.value();
        if (value.typeId() == QMetaType::Bool)
            out.append({it.key(), value.toBool() ? QStringLiteral("1") : QStringLiteral("0")});
        else
            out.append({it.key(), value.toString()});
    }
    return out;
}

} // namespace

void IrcSession::addBouncerNetwork(const QVariantMap &attributes)
{
    m_conn->send(IrcMessage::make(QStringLiteral("BOUNCER"),
                                  {QStringLiteral("ADDNETWORK"),
                                   Bouncer::formatAttributes(bouncerAttributes(attributes))}));
}

void IrcSession::changeBouncerNetwork(const QString &id, const QVariantMap &attributes)
{
    // At least one attribute: otherwise nothing changes
    if (id.isEmpty() || attributes.isEmpty())
        return;
    m_conn->send(IrcMessage::make(QStringLiteral("BOUNCER"),
                                  {QStringLiteral("CHANGENETWORK"), id,
                                   Bouncer::formatAttributes(bouncerAttributes(attributes))}));
}

void IrcSession::removeBouncerNetwork(const QString &id)
{
    if (!id.isEmpty())
        m_conn->send(IrcMessage::make(QStringLiteral("BOUNCER"), {QStringLiteral("DELNETWORK"), id}));
}

void IrcSession::setBouncerState(const QString &state, const QString &error)
{
    if (state == m_bouncerState && error == m_bouncerError)
        return;
    m_bouncerState = state;
    m_bouncerError = error;
    emit bouncerStateChanged();
}

bool IrcSession::handleBouncer(const IrcMessage &m)
{
    const QString &cmd = m.command;
    if (cmd == QLatin1String("BATCH")) {
        const QString reference = m.param(0);
        if (reference.size() > 1 && reference.startsWith(u'+') && m.param(1) == Bouncer::ListBatch) {
            m_bouncerBatch = reference.mid(1);
            m_bouncerBatchIds.clear();
            return true;
        }
        if (m_bouncerBatch.isEmpty() || reference != u'-' + m_bouncerBatch)
            return false;
        m_bouncerBatch.clear();
        if (isBouncerConnection()) {
            // The whole list: those not in it are gone
            for (auto it = m_bouncerNetworks.begin(); it != m_bouncerNetworks.end();) {
                if (m_bouncerBatchIds.contains(it.key()))
                    ++it;
                else
                    it = m_bouncerNetworks.erase(it);
            }
            m_bouncerListed = true;
            emit bouncerChanged();
        }
        return true;
    }

    if (cmd == QLatin1String("BOUNCER")) {
        const QString command = m.param(0).toUpper();
        const QString id = m.param(1);
        if (command == QLatin1String("NETWORK")) {
            // The bouncer's own connection keeps them: a network's hears
            // them too (soju tells every connection)
            if (id.isEmpty() || !isBouncerConnection())
                return true;
            const bool inList = !m_bouncerBatch.isEmpty() && m.tags.value(QStringLiteral("batch")) == m_bouncerBatch;
            if (m.param(2) == QLatin1String("*")) {
                m_bouncerNetworks.remove(id);
                m_bouncerBatchIds.remove(id);
            } else {
                Bouncer::apply(m_bouncerNetworks[id], Bouncer::parseAttributes(m.param(2)));
                if (inList)
                    m_bouncerBatchIds.insert(id);
            }
            if (!inList && m_bouncerListed)
                emit bouncerChanged();
        } else if (command == QLatin1String("ADDNETWORK") || command == QLatin1String("CHANGENETWORK")
                   || command == QLatin1String("DELNETWORK")) {
            emit bouncerReplied(command, id);
        }
        return true;
    }

    if (cmd == QLatin1String("FAIL") && m.param(0).compare(QLatin1String("BOUNCER"), Qt::CaseInsensitive) == 0) {
        const QString code = m.param(1).toUpper();
        const QString text = m.params.size() >= 3 ? m.params.constLast() : QString();
        // A network of the bouncer it cannot be bound to: not tried again
        // (soju: unknown, or not signed in)
        if (!bouncerNetwork().isEmpty()
            && (code == QLatin1String("INVALID_NETID") || code == QLatin1String("ACCOUNT_REQUIRED"))) {
            error(m_server, code == QLatin1String("ACCOUNT_REQUIRED")
                                ? tr("The bouncer shows its networks one by one only to an account signed in with "
                                     "SASL (a password, or a certificate).")
                                : tr("This network is no longer on the bouncer."));
            m_conn->close();
            return true;
        }
        // FAIL BOUNCER <code> <command> [<id>] [<attribute>] <text>
        const QString command = m.params.size() > 3 ? m.param(2).toUpper() : QString();
        const QString attribute =
            code.endsWith(QLatin1String("_ATTRIBUTE")) && m.params.size() >= 5 ? m.params.at(m.params.size() - 2)
                                                                                : QString();
        error(m_server, tr("The bouncer refused: %1").arg(text));
        emit bouncerFailed(command, code, attribute, text);
        return true;
    }
    return false;
}

bool IrcSession::handleMultiline(const IrcMessage &m)
{
    if (m.command == QLatin1String("BATCH")) {
        const QString reference = m.param(0);
        if (reference.size() > 1 && reference.startsWith(u'+') && m.param(1) == kMultilineBatch) {
            m_multiline.insert(reference.mid(1), {m, {}});
            return true;
        }
        if (!reference.startsWith(u'-'))
            return false;
        const auto it = m_multiline.constFind(reference.mid(1));
        if (it == m_multiline.cend())
            return false;
        const MultilineBatch batch = it.value();
        m_multiline.erase(it);
        for (const IrcMessage &message : joinMultiline(batch.start, batch.lines))
            processMessage(message);
        return true;
    }
    const QString reference = m.tags.value(QStringLiteral("batch"));
    if (reference.isEmpty())
        return false;
    const auto it = m_multiline.find(reference);
    if (it == m_multiline.end())
        return false;
    if (it->lines.size() < kMultilineMax)
        it->lines << m;
    return true;
}

QList<IrcMessage> IrcSession::joinMultiline(const IrcMessage &start, const QList<IrcMessage> &lines)
{
    if (lines.isEmpty())
        return {};
    // The batch's tags (msgid, time, account, +reply...) are the message's,
    // and the batch it is in, when it is (the server's history)
    const auto ofTheBatch = [&start](IrcMessage m) {
        m.tags.remove(QStringLiteral("batch"));
        m.tags.remove(kMultilineConcat);
        for (auto it = start.tags.cbegin(); it != start.tags.cend(); ++it)
            m.tags.insert(it.key(), it.value());
        if (!start.source.isEmpty())
            m.source = start.source;
        return m;
    };
    // PRIVMSGs or NOTICEs, not CTCP: otherwise each line as if alone
    const QString command = lines.first().command;
    const bool joinable =
        (command == QLatin1String("PRIVMSG") || command == QLatin1String("NOTICE"))
        && std::all_of(lines.cbegin(), lines.cend(), [&command](const IrcMessage &l) {
               return l.command == command && l.params.size() >= 2 && !l.param(1).startsWith(kCtcp);
           });
    if (!joinable) {
        QList<IrcMessage> out;
        for (const IrcMessage &l : lines) {
            if (l.params.size() >= 2 && l.param(1).isEmpty())
                continue;
            IrcMessage m = ofTheBatch(l);
            if (!out.isEmpty()) {
                // The id of the message, and what it answers: the first line's
                m.tags.remove(QStringLiteral("msgid"));
                m.tags.remove(QStringLiteral("+reply"));
                m.tags.remove(QStringLiteral("+draft/reply"));
            }
            out << m;
        }
        return out;
    }
    QString text;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const IrcMessage &l = lines.at(i);
        if (i > 0 && !l.tags.contains(kMultilineConcat))
            text += u'\n';
        text += l.param(1);
    }
    // Without blank lines at either end
    while (text.startsWith(u'\n'))
        text.remove(0, 1);
    while (text.endsWith(u'\n'))
        text.chop(1);
    if (text.isEmpty())
        return {};
    IrcMessage joined = ofTheBatch(lines.first());
    joined.params = {lines.first().param(0), text};
    return {joined};
}

bool IrcSession::handleBatch(const IrcMessage &m)
{
    if (m.command == QLatin1String("BATCH")) {
        const QString reference = m.param(0);
        if (reference.startsWith(u'+') && isHistoryBatch(m.param(1))) {
            m_batches.insert(reference.mid(1), {m.param(1), m.params.mid(2), {}});
        } else if (reference.size() > 1 && reference.startsWith(u'+')
                   && (m.param(1) == kNetsplitBatch || m.param(1) == kNetjoinBatch)) {
            // Its QUITs or JOINs come as usual, the servers known from here
            m_splitBatches.insert(reference.mid(1), {m.param(1), Netsplit{m.param(2), m.param(3)}});
        } else if (reference.startsWith(u'-')) {
            // All of them came: the lines need not wait
            if (m_splitBatches.remove(reference.mid(1))) {
                showSplitLines();
                return true;
            }
            const auto it = m_batches.constFind(reference.mid(1));
            if (it != m_batches.cend()) {
                const Batch batch = it.value();
                m_batches.erase(it);
                finishBatch(batch.type, batch.params, batch.messages);
            }
        }
        return true;
    }
    // The others' lines are shown as they come
    const QString reference = m.tags.value(QStringLiteral("batch"));
    if (reference.isEmpty())
        return false;
    const auto it = m_batches.find(reference);
    if (it == m_batches.end())
        return false;
    if (it->messages.size() < kBatchMax)
        it->messages << m;
    return true;
}

void IrcSession::finishBatch(const QString &type, const QStringList &params, const QList<IrcMessage> &messages)
{
    if (!isTargetsBatch(type)) {
        // A playback goes after the last line logged: wait for the logs to tell
        if (!m_seenBeforeKnown && !isAnswer(type, params.value(0)))
            m_heldBatches.append({type, params, messages});
        else
            addServerHistory(params.value(0), type, messages);
        return;
    }
    // CHATHISTORY TARGETS <target> <time>: the conversations with someone
    // (the channels are asked for when joined)
    for (const IrcMessage &m : messages) {
        const QString target = m.param(1);
        if (m.command != QLatin1String("CHATHISTORY") || target.isEmpty() || isChannel(target)
            || sameName(target, m_conn->nick()))
            continue;
        if (Buffer *b = findBuffer(target))
            requestServerHistory(b);
        else if (!m_historyAsked.contains(target.toLower()))
            fetchHistory(target, m_seenBefore);
    }
}

bool IrcSession::isAnswer(const QString &batchType, const QString &target) const
{
    return batchType == QLatin1String("chathistory") && m_historyFetches.contains(target.toLower());
}

void IrcSession::requestServerHistory(Buffer *buffer)
{
    if (!buffer || !hasServerHistory() || buffer->type() == Buffer::Server || buffer->isDirectChat()
        || m_historyAsked.contains(buffer->name().toLower()))
        return;
    if (!m_historyAfter.contains(buffer)) {
        if (isLogPending(buffer)) {
            m_historyAfterLogs.insert(buffer); // once its logs are read
            return;
        }
        m_historyAfter.insert(buffer, {}); // opened now, without logs
    }
    fetchHistory(buffer->name(), m_historyAfter.value(buffer));
}

// The newest messages since `after` (all of the last ones when invalid)
void IrcSession::fetchHistory(const QString &target, const QDateTime &after)
{
    const QString key = target.toLower();
    const int limit = historyLimit(after.isValid() ? HistoryPage : HistoryContext);
    // How far it was read, known before its lines come
    requestReadMarker(target);
    m_historyAsked.insert(key);
    m_historyFetches.insert(key, {after, 0, limit});
    m_conn->send(IrcMessage::make(QStringLiteral("CHATHISTORY"),
                                  {QStringLiteral("LATEST"), target,
                                   after.isValid() ? QStringLiteral("timestamp=") + historyTime(after)
                                                   : QStringLiteral("*"),
                                   QString::number(limit)}));
}

void IrcSession::addServerHistory(const QString &target, const QString &batchType, const QList<IrcMessage> &messages)
{
    if (target.isEmpty())
        return;
    const QString key = target.toLower();
    const bool asked = isAnswer(batchType, target);
    // What we asked for comes after the line given. A bouncer's playback
    // (ZNC: the last lines of each conversation, seen or not) is taken after
    // the last line logged on this network: the lines before it were seen.
    const QDateTime after = asked ? m_historyFetches.value(key).after : m_seenBefore;
    QList<MessageLine> lines;
    QList<IrcMessage> redactions;
    QDateTime oldest;
    for (const IrcMessage &m : messages) {
        // Messages deleted since (draft/message-redaction): applied once
        // their lines are known
        if (m.command == QLatin1String("REDACT")) {
            redactions << m;
            continue;
        }
        const QDateTime time = m.time();
        if (!oldest.isValid() || time < oldest)
            oldest = time;
        MessageLine l;
        if (historyLine(m, &l) && (!after.isValid() || l.time > after))
            lines << l;
    }
    if (!asked) {
        redactLines(lines, redactions);
        Buffer *b = showHistory(target, batchType, lines);
        // Those of lines that were already here
        for (const IrcMessage &m : std::as_const(redactions))
            applyRedaction(b ? b : redactedIn(m), m);
        return;
    }

    // Page after page, back to the last line before this connection, then
    // shown at once: the "new messages" line goes before the first of them
    HistoryFetch &fetch = m_historyFetches[key];
    fetch.received += int(messages.size());
    fetch.lines += lines;
    fetch.redactions += redactions;
    const bool more = messages.size() >= fetch.limit && after.isValid() && oldest.isValid() && oldest > after;
    if (more && fetch.received < HistoryMax) {
        fetch.limit = historyLimit(qMin(HistoryPage, HistoryMax - fetch.received));
        m_conn->send(IrcMessage::make(QStringLiteral("CHATHISTORY"),
                                      {QStringLiteral("BEFORE"), target, QStringLiteral("timestamp=") + historyTime(oldest),
                                       QString::number(fetch.limit)}));
        return;
    }
    HistoryFetch done = m_historyFetches.take(key);
    redactLines(done.lines, done.redactions);
    Buffer *b = showHistory(target, batchType, done.lines);
    // Those of lines that were already here
    for (const IrcMessage &m : std::as_const(done.redactions))
        applyRedaction(b ? b : redactedIn(m), m);
    if (more && b) {
        // Where the messages left on the server would be
        b->addHistory({line(MessageModel::Info,
                            tr("Only the last %1 messages said since you left were fetched from the server.")
                                .arg(done.received),
                            {}, oldest.addMSecs(-1))});
    }
}

Buffer *IrcSession::showHistory(const QString &target, const QString &batchType, QList<MessageLine> lines)
{
    if (lines.isEmpty())
        return nullptr;
    // The channel; the conversation with someone, opened if they wrote;
    // their notices go where the live ones would
    const bool spoken = std::any_of(lines.cbegin(), lines.cend(),
                                    [](const MessageLine &l) { return l.kind != MessageModel::Notice; });
    Buffer *b = nullptr;
    if (isChannel(target))
        b = batchType == QLatin1String("chathistory") ? findBuffer(target) : ensureBuffer(target, Buffer::Channel);
    else if (spoken)
        b = ensureBuffer(target, Buffer::Query);
    else
        b = findBuffer(target) ? findBuffer(target) : m_server;
    if (!b)
        return nullptr;
    if (b == m_server) {
        for (MessageLine &l : lines)
            l.highlight = false;
    } else {
        for (MessageLine &l : lines)
            noteAnswerToUser(l, b, lines);
    }
    b->addHistory(lines);
    return b;
}

bool IrcSession::historyLine(const IrcMessage &m, MessageLine *out) const
{
    const bool notice = m.command == QLatin1String("NOTICE");
    if (!notice && m.command != QLatin1String("PRIVMSG"))
        return false;
    const QString target = m.param(0);
    QString text = m.param(1);
    const QString nick = m.nick();
    const bool self = sameName(nick, m_conn->nick()) || sameName(nick, m_conn->wantedNick());
    int kind = notice ? MessageModel::Notice : MessageModel::Message;

    // Actions only: no answer to CTCP requests, nor DCC offers, of the past
    if (text.size() > 1 && text.startsWith(kCtcp)) {
        QString body = text.mid(1);
        if (body.endsWith(kCtcp))
            body.chop(1);
        if (body.section(u' ', 0, 0).compare(QLatin1String("ACTION"), Qt::CaseInsensitive) != 0)
            return false;
        kind = MessageModel::Action;
        text = body.section(u' ', 1);
    }
    if (!self && m.source.contains(u'!')) {
        const IgnoreList::Type type = notice              ? IgnoreList::Notice
                                      : isChannel(target) ? IgnoreList::Channel
                                                          : IgnoreList::Private;
        if (m_ignores.ignores(m.source, type))
            return false;
    }
    // Our identification (NickServ IDENTIFY...): neither shown nor logged
    if (self && isSensitive(text))
        return false;

    MessageLine l = line(kind, text, nick.isEmpty() ? m.source : nick, m.time());
    l.self = self;
    l.bot = !self && isBot(m, nick);
    l.msgid = m.tags.value(QStringLiteral("msgid"));
    l.replyTo = replyOf(m);
    l.highlight = !self && isHighlight(m.source.contains(u'!') ? m.source : addressOf(nick), text);
    // Server notices are not worth keeping
    l.persist = !(notice && !m.source.contains(u'!'));
    l.replayed = true;
    *out = l;
    return true;
}

void IrcSession::requestMissed()
{
    if (m_missedAsked || m_conn->state() != IrcConnection::Connected)
        return;
    if (!m_seenBeforeKnown) {
        m_missedWaiting = true; // for the logs
        return;
    }
    m_missedAsked = true;
    m_missedWaiting = false;
    // Since the last line logged here; at first, the last day
    const QDateTime welcome = m_welcomeTime.isValid() ? m_welcomeTime : QDateTime::currentDateTime();
    const QDateTime since = m_seenBefore.isValid() ? m_seenBefore : welcome.addDays(-kFirstHistoryDays);
    if (hasServerHistory()) {
        // The conversations open here, then those with something new
        for (Buffer *b : std::as_const(m_buffers)) {
            if (b->type() == Buffer::Query)
                requestServerHistory(b);
        }
        m_conn->send(IrcMessage::make(QStringLiteral("CHATHISTORY"),
                                      {QStringLiteral("TARGETS"), QStringLiteral("timestamp=") + historyTime(since),
                                       QStringLiteral("timestamp=") + historyTime(welcome),
                                       QString::number(kTargetsMax)}));
    } else if (m_conn->hasCap(QStringLiteral("znc.in/playback"))) {
        // ZNC's playback module: what its buffers kept since then (seconds)
        m_conn->send(IrcMessage::make(QStringLiteral("PRIVMSG"),
                                      {QStringLiteral("*playback"),
                                       QStringLiteral("PLAY * %1").arg(since.toMSecsSinceEpoch() / 1000.0, 0, 'f', 3)}));
    }
}

// ---------------------------------------------------------------------------
// The read markers shared by the user's clients
// ---------------------------------------------------------------------------

bool IrcSession::hasReadMarkers() const
{
    return m_conn->hasCap(QStringLiteral("draft/read-marker"));
}

// MARKREAD <target> timestamp=…: read up to then, here or on another device
// ("*": nothing read that the server knows of)
void IrcSession::handleReadMarker(const IrcMessage &m)
{
    const QString target = m.param(0);
    const QString value = m.param(1);
    if (target.isEmpty() || !value.startsWith(QLatin1String("timestamp=")))
        return;
    const QDateTime time = QDateTime::fromString(value.mid(10), Qt::ISODateWithMs);
    if (!time.isValid())
        return;
    // Ours coming back, or older than one known: nothing new
    QDateTime &known = m_readMarkers[target.toLower()];
    if (known.isValid() && time <= known)
        return;
    known = time;
    Buffer *b = findBuffer(target);
    if (b && b->markReadUpTo(time))
        emit readElsewhere(b, time);
}

void IrcSession::requestReadMarker(const QString &target)
{
    const QString key = target.toLower();
    if (!hasReadMarkers() || !isConnected() || target.startsWith(u'=') || isChannel(target)
        || m_readMarkersAsked.contains(key))
        return;
    m_readMarkersAsked.insert(key);
    m_conn->send(IrcMessage::make(QStringLiteral("MARKREAD"), {target}));
}

void IrcSession::markRead(Buffer *buffer)
{
    if (!buffer || buffer->type() == Buffer::Server || buffer->isDirectChat() || !hasReadMarkers() || !isConnected())
        return;
    // Its last message, of the server (server-time) or ours as it came back
    // (echo-message); nothing when it was read up to there already
    const QDateTime last = buffer->messages()->lastMessageTime();
    if (!last.isValid() || !buffer->markReadUpTo(last))
        return;
    m_readMarkers[buffer->name().toLower()] = last;
    m_conn->send(IrcMessage::make(QStringLiteral("MARKREAD"),
                                  {buffer->name(), QStringLiteral("timestamp=") + historyTime(last)}));
}

// ---------------------------------------------------------------------------
// Replies and reactions (IRCv3 +reply, +draft/react)
// ---------------------------------------------------------------------------

bool IrcSession::clientTagAllowed(const QString &tag) const
{
    if (!isConnected() || !m_conn->hasCap(QStringLiteral("message-tags")))
        return false;
    // CLIENTTAGDENY=*,-reply: all of them but these; CLIENTTAGDENY=typing: these
    const QStringList denied = m_conn->isupport(QStringLiteral("CLIENTTAGDENY")).split(u',', Qt::SkipEmptyParts);
    if (!denied.isEmpty() && denied.first() == QLatin1String("*"))
        return denied.contains(u'-' + tag);
    return !denied.contains(tag);
}

bool IrcSession::canReply() const
{
    return clientTagAllowed(QStringLiteral("reply")) || clientTagAllowed(QStringLiteral("draft/reply"));
}

bool IrcSession::canReact() const
{
    return canReply() && clientTagAllowed(QStringLiteral("draft/react"));
}

void IrcSession::toggleReaction(Buffer *buffer, const QString &msgid, const QString &emoji)
{
    if (!buffer || !m_buffers.contains(buffer) || buffer->type() == Buffer::Server || buffer->isDirectChat()
        || (buffer->type() == Buffer::Channel && !buffer->isActive()) || emoji.isEmpty()
        || emoji.size() > MessageModel::MaxReactionLength || !buffer->messages()->message(msgid) || !canReact())
        return;
    const bool add = !buffer->messages()->hasOwnReaction(msgid, emoji);
    // Both names of the answer: +reply, and +draft/reply for the clients of before
    IrcMessage m = IrcMessage::make(QStringLiteral("TAGMSG"), {buffer->name()});
    m.tags.insert(QStringLiteral("+reply"), msgid);
    m.tags.insert(QStringLiteral("+draft/reply"), msgid);
    m.tags.insert(add ? QStringLiteral("+draft/react") : QStringLiteral("+draft/unreact"), emoji);
    m_conn->send(m);
    // The server sends it back (echo-message); otherwise it is done
    if (!m_conn->hasCap(QStringLiteral("echo-message")))
        applyReaction(buffer, msgid, emoji, m_conn->nick(), add, true);
}

bool IrcSession::canRedact() const
{
    return m_conn->hasCap(QStringLiteral("draft/message-redaction")) && m_conn->hasCap(QStringLiteral("message-tags"));
}

bool IrcSession::redact(Buffer *buffer, const QString &msgid)
{
    if (!buffer || !m_buffers.contains(buffer) || buffer->type() == Buffer::Server || buffer->isDirectChat()
        || (buffer->type() == Buffer::Channel && !buffer->isActive()) || msgid.isEmpty() || !canRedact())
        return false;
    const MessageLine *l = buffer->messages()->message(msgid);
    if (!l || l->redacted)
        return false;
    // Given there: the server's refusal (FAIL REDACT) is told there too
    const QPointer<Buffer> outer = m_inputIn;
    m_inputIn = buffer;
    m_conn->send(IrcMessage::make(QStringLiteral("REDACT"), {buffer->name(), msgid}));
    m_inputIn = outer;
    return true;
}

QString IrcSession::redactedConversation(const IrcMessage &m) const
{
    const QString target = m.param(0);
    if (target.isEmpty() || m.param(1).isEmpty())
        return {};
    // To us: the conversation with whoever deleted it
    return !isChannel(target) && sameName(target, m_conn->nick()) ? m.nick() : target;
}

Buffer *IrcSession::redactedIn(const IrcMessage &m) const
{
    const QString name = redactedConversation(m);
    return name.isEmpty() ? nullptr : findBuffer(name);
}

void IrcSession::applyRedaction(Buffer *buffer, const IrcMessage &m)
{
    const QString msgid = m.param(1);
    const QString reason = m.param(2);
    if (!buffer) { // a conversation not open: in its logs
        forgetRedacted(redactedConversation(m), msgid, m.nick(), reason);
        return;
    }
    if (msgid.isEmpty() || buffer->type() == Buffer::Server)
        return;
    // Ours, deleted under another nick since: by its author
    QString who = m.nick();
    if (const MessageLine *l = buffer->messages()->message(msgid);
        l && l->self && sameName(who, m_conn->nick()))
        who = l->sender;
    buffer->messages()->redact(msgid, who, reason);
    forgetRedacted(logName(buffer), msgid, who, reason);
}

void IrcSession::forgetRedacted(const QString &conversation, const QString &msgid, const QString &by,
                                const QString &reason)
{
    if (conversation.isEmpty() || msgid.isEmpty())
        return;
    if (m_log)
        m_log->redact(m_logKey, conversation, msgid, by, IrcFormatter::strip(reason).simplified());
    emit messageRedacted(conversation, msgid);
}

void IrcSession::redactLines(QList<MessageLine> &lines, const QList<IrcMessage> &redactions) const
{
    for (const IrcMessage &m : redactions) {
        for (MessageLine &l : lines) {
            if (l.redacted || l.msgid.isEmpty() || l.msgid != m.param(1))
                continue;
            const bool spoken = l.kind == MessageModel::Message || l.kind == MessageModel::Action
                                || l.kind == MessageModel::Notice;
            if (!spoken)
                continue;
            l.redacted = true;
            l.redactedBy = l.self && sameName(m.nick(), m_conn->nick()) ? l.sender : m.nick();
            l.redactReason = IrcFormatter::strip(m.param(2)).simplified();
            l.text.clear();
            l.reactions.clear();
        }
    }
}

// TAGMSG <target> with +typing=<state>; with +draft/react=<emoji> (or
// +draft/unreact) and +reply=<msgid>
void IrcSession::handleTagMessage(const IrcMessage &m)
{
    QString target = m.param(0);
    while (target.size() > 1 && m_prefixSymbols.contains(target.at(0)) && !isChannel(target))
        target.remove(0, 1);
    const QString nick = m.nick();
    const bool self = sameName(nick, m_conn->nick());
    const bool fromUser = m.source.contains(u'!');
    if (!self && fromUser && m_ignores.ignores(m.source, isChannel(target) ? IgnoreList::Channel : IgnoreList::Private))
        return;
    if (!self && fromUser && !isChannel(target))
        m_heardFrom.insert(nick.toLower());
    // To a conversation here: none opened for it
    Buffer *b = findBuffer(isChannel(target) || self ? target : nick);
    if (!b || b->type() == Buffer::Server)
        return;

    // Their typing (not ours, as the server sends it back); another message
    // of theirs ends it
    if (!self) {
        const auto typing = m.tags.constFind(QStringLiteral("+typing"));
        if (typing != m.tags.cend())
            b->noteTyping(nick, Typing::fromName(typing.value()));
        else
            b->stopTyping(nick);
    }

    const QString msgid = replyOf(m);
    const QString react = m.tags.value(QStringLiteral("+draft/react"), m.tags.value(QStringLiteral("+react")));
    const QString unreact = m.tags.value(QStringLiteral("+draft/unreact"), m.tags.value(QStringLiteral("+unreact")));
    // One of them, to a message here
    if (!msgid.isEmpty() && react.isEmpty() != unreact.isEmpty())
        applyReaction(b, msgid, react.isEmpty() ? unreact : react, nick, unreact.isEmpty(), self);
}

// ---------------------------------------------------------------------------
// The user's typing (IRCv3 typing)
// ---------------------------------------------------------------------------

bool IrcSession::isPresent(const QString &nick) const
{
    if (m_heardFrom.contains(nick.toLower()) || m_conn->presence(nick) == IrcConnection::Online)
        return true;
    return std::any_of(m_buffers.cbegin(), m_buffers.cend(), [&nick](const Buffer *b) {
        return b->type() == Buffer::Channel && b->isActive() && b->users()->contains(nick);
    });
}

bool IrcSession::takesTyping(const Buffer *buffer) const
{
    if (buffer->type() == Buffer::Server || buffer->isDirectChat() || !clientTagAllowed(QStringLiteral("typing"))
        || m_typingRefused.contains(buffer->name().toLower()))
        return false;
    if (buffer->type() == Buffer::Query)
        return isPresent(buffer->name());
    // A channel joined, where the user may speak (+m: with a rank, voice or more)
    return buffer->isActive()
           && (!buffer->modes().contains(u'm')
               || !buffer->users()->member(m_conn->nick()).value(QStringLiteral("prefixes")).toString().isEmpty());
}

void IrcSession::noteInput(Buffer *buffer, const QString &text)
{
    if (!buffer || !m_buffers.contains(buffer))
        return;
    const bool writing = writesMessage(text) && takesTyping(buffer);
    auto it = m_typingOut.find(buffer);
    if (it == m_typingOut.end()) {
        if (!writing)
            return; // nothing said there
        it = m_typingOut.insert(buffer, Typing::Outgoing());
    }
    it->input(writing, Typing::now());
    sendTyping();
}

void IrcSession::leaveInput(Buffer *buffer)
{
    const auto it = m_typingOut.find(buffer);
    if (it == m_typingOut.end())
        return;
    it->input(false, Typing::now());
    sendTyping();
}

void IrcSession::sendTyping()
{
    const qint64 now = Typing::now();
    qint64 next = -1;
    for (auto it = m_typingOut.begin(); it != m_typingOut.end();) {
        Buffer *b = it.key();
        // Nowhere to tell it any more (left, disconnected...): forgotten
        if (!m_buffers.contains(b) || !takesTyping(b)) {
            it = m_typingOut.erase(it);
            continue;
        }
        if (const Typing::State state = it->due(now); state != Typing::None) {
            IrcMessage m = IrcMessage::make(QStringLiteral("TAGMSG"), {b->name()});
            m.tags.insert(QStringLiteral("+typing"), Typing::name(state));
            // Never before the user's lines, nor in their way: later otherwise
            if (m_conn->sendIfIdle(m)) {
                it->markSent(state, now);
                m_typingLast.insert(b->name().toLower(), now);
            }
        }
        if (it->idle(now)) {
            it = m_typingOut.erase(it);
            continue;
        }
        if (const qint64 at = it->next(now); at >= 0)
            next = next < 0 ? at : std::min(next, at);
        ++it;
    }
    if (next < 0) {
        m_typingTimer.stop();
        return;
    }
    // A moment at least: the connection may be busy
    m_typingTimer.start(int(std::clamp<qint64>(next - now, 200, Typing::Outgoing::PauseAfter)));
}

void IrcSession::noteMessageSent(const QString &target)
{
    const QString key = target.toLower();
    m_typingLast.remove(key);
    m_typingRefused.remove(key);
    // Its typing ends, and the next waits a moment (even if nothing was
    // told yet): an error answering the message is not taken for one
    // answering a notification
    if (Buffer *b = findBuffer(target); b && b != m_server)
        m_typingOut[b].sent(Typing::now());
}

bool IrcSession::answersTyping(const IrcMessage &m)
{
    const int code = m.command.toInt();
    if (code < 400 || code >= 600 || m_typingLast.isEmpty())
        return false;
    const QString key = m.param(1).toLower();
    const auto it = m_typingLast.constFind(key);
    if (it == m_typingLast.cend() || Typing::now() - it.value() > kTypingAnswerMs)
        return false;
    m_typingLast.erase(it);
    m_typingRefused.insert(key);
    return true;
}

// ---------------------------------------------------------------------------
// Away
// ---------------------------------------------------------------------------

void IrcSession::setAutoAway(bool away, const QString &message)
{
    const QString text = away ? message : QString();
    if (away == m_autoAway && text == m_autoAwayText)
        return;
    m_autoAway = away;
    m_autoAwayText = text;
    // The user's own away stays; not connected: told once registered
    if (!m_userAway.isEmpty() || !isConnected())
        return;
    if (away) {
        sendAway(text, true);
        m_autoAwaySent = true;
    } else if (m_autoAwaySent) {
        sendAway(QString(), true);
        m_autoAwaySent = false;
    }
}

void IrcSession::sendAway(const QString &message, bool quiet)
{
    if (!message.isEmpty())
        m_awayText = message;
    if (quiet)
        m_quietAway.append(QDeadlineTimer(30000));
    m_conn->send(IrcMessage::make(QStringLiteral("AWAY"), message.isEmpty() ? QStringList{} : QStringList{message}));
}

bool IrcSession::noteAwayReply(bool away)
{
    if (away != m_away) {
        m_away = away;
        // The server tells the others (away-notify), not us: our line in
        // the members follows
        const QString text = away ? IrcFormatter::strip(m_awayText) : QString();
        updateUser(nick(), [&](UserInfo &u) {
            u.away = away;
            u.awayMessage = text;
        });
        emit awayChanged();
    }
    // The answer to an AWAY of adIRC's own: not shown
    m_quietAway.removeIf([](const QDeadlineTimer &d) { return d.hasExpired(); });
    if (m_quietAway.isEmpty())
        return false;
    m_quietAway.removeFirst();
    return true;
}

void IrcSession::applyReaction(Buffer *buffer, const QString &msgid, const QString &emoji, const QString &nick,
                               bool add, bool self)
{
    const MessageLine *message = buffer->messages()->react(msgid, emoji, nick, add, self);
    if (message && m_log) {
        m_log->setReactions(m_logKey, logName(buffer), message->time, message->msgid,
                            MessageModel::encodeReactions(message->reactions));
    }
}

void IrcSession::noteAnswerToUser(MessageLine &line, const Buffer *buffer, const QList<MessageLine> &others) const
{
    if (line.self || line.highlight || line.replyTo.isEmpty() || buffer->type() == Buffer::Server)
        return;
    if (const MessageLine *answered = buffer->messages()->message(line.replyTo)) {
        line.highlight = answered->self;
        return;
    }
    for (const MessageLine &other : others) {
        if (other.msgid == line.replyTo) {
            line.highlight = other.self;
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Incoming
// ---------------------------------------------------------------------------

MessageLine IrcSession::line(int kind, const QString &text, const QString &sender, const QDateTime &time) const
{
    MessageLine l;
    l.time = time.isValid() ? time : QDateTime::currentDateTime();
    l.kind = kind;
    l.sender = sender;
    l.text = text;
    return l;
}

void IrcSession::sendCtcp(const QString &nick, const QString &text, bool reply)
{
    m_conn->send(IrcMessage::make(reply ? QStringLiteral("NOTICE") : QStringLiteral("PRIVMSG"), {nick, kCtcp + text + kCtcp}));
}

Buffer *IrcSession::dccLine(const QString &bufferName, const QString &text, bool isError)
{
    Buffer *b = ensureBuffer(bufferName, Buffer::Query);
    if (isError)
        error(b, text);
    else
        info(b, text);
    return b;
}

QString IrcSession::ownHost() const
{
    const auto it = m_users.constFind(m_conn->nick().toLower());
    return it == m_users.cend() ? QString() : it->host;
}

QString IrcSession::unwritableNote(const TextEncoding &encoding)
{
    return tr("%1, the encoding of this network, does not have some of these characters: they went as ?. It can be "
              "changed in Servers and channels (Ctrl+,).")
        .arg(encoding.name());
}

void IrcSession::showUnwritable()
{
    const QString text = unwritableNote(encoding());
    for (const QPointer<Buffer> &b : std::exchange(m_unwritableIn, {})) {
        if (b)
            b->addMessage(line(MessageModel::Warning, text));
    }
}

void IrcSession::info(Buffer *buffer, const QString &text)
{
    buffer->addMessage(line(MessageModel::Info, text));
}

void IrcSession::error(Buffer *buffer, const QString &text)
{
    buffer->addMessage(line(MessageModel::Error, text));
}

QString IrcSession::nick() const
{
    return m_conn->state() == IrcConnection::Disconnected ? m_conn->wantedNick() : m_conn->nick();
}

void IrcSession::notifyNick()
{
    const QString now = nick();
    if (now == m_shownNick)
        return;
    m_shownNick = now;
    emit nickChanged();
}

void IrcSession::updateNickPattern()
{
    const QString nick = m_conn->nick();
    if (nick.isEmpty()) {
        m_nickPattern = QRegularExpression();
        return;
    }
    m_nickPattern = QRegularExpression(
        QStringLiteral("(?<![A-Za-z0-9_\\-\\[\\]\\\\`^{}|])%1(?![A-Za-z0-9_\\-\\[\\]\\\\`^{}|])")
            .arg(QRegularExpression::escape(nick)),
        QRegularExpression::CaseInsensitiveOption);
}

bool IrcSession::mentionsMe(const QString &text) const
{
    return m_nickPattern.isValid() && !m_nickPattern.pattern().isEmpty() && m_nickPattern.match(text).hasMatch();
}

// Our nick, or one of the words to highlight, from someone who is not one of
// those who never highlight (bots)
bool IrcSession::isHighlight(const QString &address, const QString &text) const
{
    const QString plain = IrcFormatter::strip(text);
    if (!mentionsMe(plain) && !(m_highlighter && m_highlighter->matches(plain)))
        return false;
    return !(m_highlighter && m_highlighter->isExempt(address));
}

// ---------------------------------------------------------------------------
// Friends
// ---------------------------------------------------------------------------

void IrcSession::setFriends(const QStringList &nicks)
{
    m_conn->setWatchedNicks(nicks);
    emit presenceChanged();
}

int IrcSession::presenceOf(const QString &nick) const
{
    return m_conn->presence(nick);
}

// In the console: who is online once connected, then who comes and goes
// (in the conversation with them too)
void IrcSession::onPresenceChanged(const QStringList &nicks, bool online, bool initial)
{
    emit presenceChanged();
    if (initial) {
        if (online) {
            m_friendsFound += nicks;
            if (!m_friendsFoundTimer.isActive())
                m_friendsFoundTimer.start();
        }
        return;
    }
    for (const QString &nick : nicks) {
        const QString text = online ? tr("%1 is online").arg(nick) : tr("%1 is offline").arg(nick);
        info(m_server, text);
        Buffer *query = findBuffer(nick);
        if (query && query->type() == Buffer::Query && !query->isDirectChat())
            info(query, text);
    }
    if (online)
        emit friendsCameOnline(nicks);
}

// /notify: the friends, and whether they are online here. /notify nick...
// adds them, /notify -nick removes; /unnotify nick... removes them.
void IrcSession::notifyCommand(Buffer *buffer, const QString &args, bool remove)
{
    const QStringList argv = args.split(u' ', Qt::SkipEmptyParts);
    if (argv.isEmpty()) {
        if (remove)
            return error(buffer, tr("Usage: %1").arg(tr("/unnotify <nick>…")));
        const QStringList friends = m_conn->watchedNicks();
        if (friends.isEmpty())
            return info(buffer, tr("No friends yet: /notify nick adds someone, and adIRC tells you when they come "
                                   "online."));
        QStringList described;
        for (const QString &nick : friends) {
            switch (m_conn->presence(nick)) {
            case IrcConnection::Online:
                described << tr("%1 (online)").arg(nick);
                break;
            case IrcConnection::Offline:
                described << tr("%1 (offline)").arg(nick);
                break;
            default:
                described << nick;
            }
        }
        return info(buffer, tr("Friends: %1").arg(described.join(QStringLiteral(", "))));
    }
    for (QString nick : argv) {
        bool removing = remove;
        if (nick.size() > 1 && nick.startsWith(u'-')) {
            removing = true;
            nick.remove(0, 1);
        }
        if (!IrcConnection::isWatchable(nick)) {
            error(buffer, tr("%1 is not a nick.").arg(nick));
            continue;
        }
        const bool known = m_conn->isWatched(nick);
        if (removing) {
            if (!known) {
                error(buffer, tr("%1 is not one of your friends.").arg(nick));
                continue;
            }
            emit friendEdited(nick, false);
            info(buffer, tr("%1 is no longer one of your friends.").arg(nick));
        } else if (known) {
            info(buffer, tr("%1 is already one of your friends.").arg(nick));
        } else {
            emit friendEdited(nick, true);
            info(buffer, tr("%1 is now one of your friends: adIRC tells you when they come online.").arg(nick));
        }
    }
}

void IrcSession::onStateChanged(IrcConnection::State state)
{
    const bool wasConnected = m_server->isActive();
    m_server->setActive(state == IrcConnection::Connected);
    notifyNick();
    if (state == IrcConnection::Disconnected) {
        m_nickAsked.clear();
        // The bouncer's networks are listed again on the next connection
        m_bouncerBatch.clear();
        if (m_bouncerListed) {
            m_bouncerListed = false;
            emit bouncerChanged();
        }
        // The netsplit lines waiting came before
        showSplitLines();
        m_splitAway.clear();
        m_splitBatches.clear();
        m_multiline.clear();
        for (Buffer *b : std::as_const(m_buffers)) {
            b->clearTyping();
            if (b->type() == Buffer::Channel && b->isActive()) {
                b->setActive(false);
                b->users()->clear();
                info(b, tr("Disconnected"));
            }
        }
        m_typingOut.clear();
        m_typingTimer.stop();
        m_typingLast.clear();
        m_typingRefused.clear();
        m_heardFrom.clear();
        m_quietAway.clear();
        m_autoAwaySent = false;
        if (m_away) {
            m_away = false;
            emit awayChanged();
        }
        m_users.clear();
        m_whoOnJoin.clear();
        m_whoPending.clear();
        m_loginTimer.stop();
        m_loginService.clear();
        m_loginLate = false;
        m_joinAfterLogin.clear();
        m_needLogin.clear();
        m_modeRequests.clear();
        m_creationRequest.clear();
        m_listRequests.clear();
        m_whois.clear();
        m_whox = false;
        if (m_channelList->isLoading())
            m_channelList->fail(tr("The connection was lost."));
        m_friendsFound.clear();
        m_friendsFoundTimer.stop();
        resetServerHistory();
        emit presenceChanged(); // unknown now
    }
    emit stateChanged();
    emit tagsChanged();
    if (wasConnected && state != IrcConnection::Connected && scriptsHear(QStringLiteral("disconnect")))
        emit scriptEvent(QStringLiteral("disconnect"), {});
}

void IrcSession::requestChannelList(const QString &args)
{
    if (!isConnected())
        return;
    m_channelList->begin();
    m_conn->sendRaw(args.trimmed().isEmpty() ? QStringLiteral("LIST") : QStringLiteral("LIST ") + args.trimmed());
}

void IrcSession::onRegistered()
{
    // What was here before this connection: the server's history is asked
    // from there (lines that come now are not taken for it)
    resetServerHistory();
    m_seenBefore = m_lastSeen;
    m_seenBeforeKnown = m_lastSeenKnown || !m_log;
    for (const Buffer *b : std::as_const(m_buffers)) {
        if (!isLogPending(b))
            m_historyAfter.insert(b, b->messages()->lastMessageTime());
    }

    if (!m_rejectedCertificate.isEmpty()) {
        m_rejectedCertificate.clear();
        emit rejectedCertificateChanged();
    }
    m_loginService.clear();
    m_joinAfterLogin.clear();
    runConnectCommands();
    // Away is for a connection: told again
    m_autoAwaySent = false;
    if (!m_userAway.isEmpty()) {
        sendAway(m_userAway, true);
    } else if (m_autoAway) {
        sendAway(m_autoAwayText, true);
        m_autoAwaySent = true;
    }
    if (m_firstRegistration) {
        // Show the first channel rather than the server console on startup
        m_focusNextJoin = !m_autojoin.isEmpty();
        m_firstRegistration = false;
    }
    // A login among them: the channels wait for its answer, as those open
    // to logged-in people only would refuse us before it
    if (!bouncerNetwork().isEmpty()) {
        // A network of a bouncer: it joins its channels itself, those the
        // user left elsewhere meanwhile not
    } else if (!m_loginService.isEmpty()) {
        m_joinAfterLogin = m_autojoin;
    } else {
        joinChannels(m_autojoin);
    }
    // The channel of a link that started the connection
    if (!m_linkChannel.isEmpty())
        openLinkTarget(std::exchange(m_linkChannel, {}), false, std::exchange(m_linkKey, {}));
    if (scriptsHear(QStringLiteral("connect")))
        emit scriptEvent(QStringLiteral("connect"), {});
}

// Identification and the like, before joining: one command per line, with or
// without the leading slash, $me for the nick (as mIRC's Perform has it:
// "mode $me +x"). Messages are sent without being shown.
void IrcSession::runConnectCommands()
{
    static const QRegularExpression me(QStringLiteral(R"(\$me\b)"), QRegularExpression::CaseInsensitiveOption);
    m_silentEcho.clear();
    for (const QString &entry : std::as_const(m_commands)) {
        QString text = entry.trimmed();
        if (text.startsWith(u'/'))
            text.remove(0, 1);
        if (text.isEmpty())
            continue;
        text.replace(me, m_conn->nick());
        const QString command = text.section(u' ', 0, 0).toLower();
        const QString args = text.section(u' ', 1);
        if (command == QLatin1String("msg") || command == QLatin1String("privmsg")) {
            const QString target = args.section(u' ', 0, 0);
            const QString message = args.section(u' ', 1);
            if (target.isEmpty() || message.isEmpty())
                continue;
            m_silentEcho.insert(target.toLower() + u' ' + message);
            m_conn->send(IrcMessage::make(QStringLiteral("PRIVMSG"), {target, message}));
            noteLoginSent(target, message);
        } else {
            processCommand(m_server, command, args);
        }
    }
}

void IrcSession::openLinkTarget(const QString &target, bool user, const QString &key)
{
    if (target.isEmpty()) {
        emit bufferActivated(m_server);
        return;
    }
    if (user) {
        emit bufferActivated(ensureBuffer(target, Buffer::Query));
        return;
    }
    const QString channel = isChannel(target) ? target : m_chanTypes.left(1) + target;
    if (Buffer *existing = findBuffer(channel); existing && existing->isActive()) {
        emit bufferActivated(existing);
        return;
    }
    if (m_conn->state() != IrcConnection::Connected) {
        // Joined once registered (onRegistered)
        m_linkChannel = channel;
        m_linkKey = key;
        emit bufferActivated(m_server);
        return;
    }
    m_focusOnJoin << channel.toLower();
    QStringList params{channel};
    if (!key.isEmpty())
        params << key;
    m_conn->send(IrcMessage::make(QStringLiteral("JOIN"), params));
}

QVariantMap IrcSession::accountRegistration() const
{
    static const QString cap = QStringLiteral("draft/account-registration");
    QVariantMap result{{QStringLiteral("connected"), isConnected()},
                       {QStringLiteral("cap"), m_conn->hasCap(cap)},
                       {QStringLiteral("nick"), nick()}};
    for (const QString &token : m_conn->capValue(cap).split(u',', Qt::SkipEmptyParts)) {
        const QString key = token.section(u'=', 0, 0).trimmed().toLower();
        const int number = token.section(u'=', 1).toInt();
        if (key == QLatin1String("email-required"))
            result.insert(QStringLiteral("emailRequired"), true);
        else if (key == QLatin1String("custom-account-name"))
            result.insert(QStringLiteral("customAccountName"), true);
        else if (key == QLatin1String("min-password-length") && number > 0)
            result.insert(QStringLiteral("minPassword"), number);
        else if (key == QLatin1String("max-password-length") && number > 0)
            result.insert(QStringLiteral("maxPassword"), number);
    }
    return result;
}

void IrcSession::registerAccount(const QString &account, const QString &email, const QString &password)
{
    if (!isConnected() || password.isEmpty())
        return;
    m_registeringSince.start();
    if (m_conn->hasCap(QStringLiteral("draft/account-registration"))) {
        m_registeringByService = false;
        m_registering = account.isEmpty() ? nick() : account;
        m_conn->send(IrcMessage::make(QStringLiteral("REGISTER"),
                                      {account.isEmpty() ? QStringLiteral("*") : account,
                                       email.isEmpty() ? QStringLiteral("*") : email, password}));
    } else {
        // NickServ (Atheme, as Libera.Chat has it): REGISTER <password> <email>,
        // for the current nick
        m_registeringByService = true;
        m_registering = nick();
        QString text = QStringLiteral("REGISTER ") + password;
        if (!email.isEmpty())
            text += u' ' + email;
        m_conn->send(IrcMessage::make(QStringLiteral("PRIVMSG"), {QStringLiteral("NickServ"), text}));
    }
}

void IrcSession::verifyAccount(const QString &account, const QString &code)
{
    if (!isConnected() || code.trimmed().isEmpty())
        return;
    m_registeringSince.start();
    m_conn->send(IrcMessage::make(QStringLiteral("VERIFY"),
                                  {account.isEmpty() ? QStringLiteral("*") : account, code.trimmed()}));
}

// The answers to REGISTER and VERIFY; NickServ's for a minute after its
// REGISTER (shown as usual too). False to let the message go its way.
bool IrcSession::handleRegistration(const IrcMessage &m)
{
    const QString &cmd = m.command;
    const QString text = m.params.isEmpty() ? QString() : m.params.constLast();
    if ((cmd == QLatin1String("REGISTER") || cmd == QLatin1String("VERIFY")) && m.params.size() >= 2) {
        const QString result = m.param(0).toUpper();
        const QString account = m.param(1);
        if (result == QLatin1String("SUCCESS")) {
            info(m_server, tr("Account %1 created: you are signed in to it.").arg(account));
            emit registrationAnswered(QStringLiteral("success"), account, {}, text);
        } else if (result == QLatin1String("VERIFICATION_REQUIRED")) {
            info(m_server, text);
            emit registrationAnswered(QStringLiteral("verify"), account, {}, text);
        }
        m_registering.clear();
        return true;
    }
    if (cmd == QLatin1String("FAIL") && m.params.size() >= 3
        && (m.param(0).compare(QLatin1String("REGISTER"), Qt::CaseInsensitive) == 0
            || m.param(0).compare(QLatin1String("VERIFY"), Qt::CaseInsensitive) == 0)) {
        // FAIL REGISTER <code> [<account>] <text>: shown as the other
        // standard replies
        const QString account = m.params.size() >= 4 ? m.param(2) : m_registering;
        emit registrationAnswered(QStringLiteral("failed"), account, m.param(1).toUpper(), text);
        return false;
    }
    if (m_registeringByService && cmd == QLatin1String("NOTICE") && m.nick().compare(u"NickServ", Qt::CaseInsensitive) == 0
        && m_registeringSince.isValid() && m_registeringSince.elapsed() < 60000) {
        emit registrationAnswered(QStringLiteral("service"), m_registering, {}, IrcFormatter::strip(text));
    }
    return false;
}

// A bot (IRCv3 bot mode): its message carries the bot tag (any value
// ignored), or WHO said so
bool IrcSession::isBot(const IrcMessage &m, const QString &nick) const
{
    if (nick.isEmpty())
        return false;
    if (m.tags.contains(QStringLiteral("bot")))
        return true;
    const auto it = m_users.constFind(nick.toLower());
    return it != m_users.cend() && it->bot;
}

// A personal command: its commands run in turn, as typed in the
// conversation; five deep at most (one that calls itself stops there)
bool IrcSession::runAlias(Buffer *buffer, const QString &command, const QString &args)
{
    if (!m_aliases)
        return false;
    const auto expansion = m_aliases->expansionOf(command);
    if (!expansion)
        return false;
    if (m_aliasDepth >= 5) {
        error(buffer, tr("/%1 calls personal commands too deep: stopped.").arg(command));
        return true;
    }
    int missing = 0;
    const QString chan = buffer && buffer->type() != Buffer::Server ? buffer->name() : QString();
    const QStringList lines = Aliases::expand(*expansion, args, m_conn->nick(), chan, &missing);
    if (missing > 0) {
        error(buffer, tr("/%1 needs at least %2 words: %3").arg(command).arg(missing).arg(*expansion));
        return true;
    }
    ++m_aliasDepth;
    for (const QString &l : lines)
        processLine(buffer, l);
    --m_aliasDepth;
    return true;
}

void IrcSession::joinChannels(const QStringList &channels)
{
    // Batch to stay well under the 512 bytes line limit
    QStringList batch;
    int length = 0;
    for (const QString &c : channels) {
        if (length + c.size() > 400) {
            m_conn->send(IrcMessage::make(QStringLiteral("JOIN"), {batch.join(u',')}));
            batch.clear();
            length = 0;
        }
        batch << c;
        length += int(c.size()) + 1;
    }
    if (!batch.isEmpty())
        m_conn->send(IrcMessage::make(QStringLiteral("JOIN"), {batch.join(u',')}));
}

void IrcSession::noteLoginSent(const QString &target, const QString &text)
{
    if (target.isEmpty() || isChannel(target) || !isLogin(text))
        return;
    // Q@CServe.quakenet.org: Q answers
    m_loginService = target.section(u'@', 0, 0).toLower();
    m_loginLate = false;
    m_loginTimer.start(kLoginWaitMs);
}

void IrcSession::loginAnswered()
{
    // It may answer more than once, the first time before the login is done
    // (NickServ: "This nickname is registered"): its next answers, a while
    // longer, bring the channels refused meanwhile
    if (!m_loginService.isEmpty()) {
        m_loginLate = true;
        m_loginTimer.start(kLoginLateMs);
    }
    QStringList channels = std::exchange(m_joinAfterLogin, {});
    for (const QString &channel : std::exchange(m_needLogin, {})) {
        if (!channels.contains(channel, Qt::CaseInsensitive))
            channels << channel;
    }
    channels.removeIf([this](const QString &channel) {
        const Buffer *b = findBuffer(channel);
        return b && b->isActive();
    });
    joinChannels(channels);
}

void IrcSession::onLoginTimeout()
{
    if (m_loginLate) {
        m_loginService.clear(); // no answer: given up
        m_loginLate = false;
        return;
    }
    // No answer yet: the channels are joined all the same, and those that
    // refuse us for want of the login joined again when it comes
    m_loginLate = true;
    m_loginTimer.start(kLoginLateMs);
    joinChannels(std::exchange(m_joinAfterLogin, {}));
}

QString IrcSession::joinRefusal(int code, const QString &channel)
{
    switch (code) {
    case 471: return tr("The channel is full (+l).");
    case 473: return tr("The channel is invite-only (+i).");
    case 474: return tr("You are banned from the channel (+b).");
    case 475: return tr("The channel has a key (+k): /join %1 <key>").arg(channel);
    case 477:
        return tr("Only open to people logged in to the network's services (NickServ, Q, X…): "
                  "adIRC joins it as soon as you are.");
    case 489: return tr("The channel only takes secure connections (TLS).");
    case 405: return tr("You are in too many channels.");
    }
    return {};
}

void IrcSession::handleIsupport(const IrcMessage &m)
{
    for (qsizetype i = 1; i < m.params.size() - 1; ++i) {
        const QString &token = m.params.at(i);
        const QString key = token.section(u'=', 0, 0);
        const QString value = token.section(u'=', 1);

        if (key == QLatin1String("NETWORK") && !value.isEmpty()) {
            m_networkName = value;
            updateName();
        } else if (key == QLatin1String("PREFIX")) {
            const qsizetype close = value.indexOf(u')');
            if (value.startsWith(u'(') && close > 0) {
                m_prefixModes = value.mid(1, close - 1);
                m_prefixSymbols = value.mid(close + 1);
                for (Buffer *b : std::as_const(m_buffers))
                    b->users()->setPrefixOrder(m_prefixSymbols, m_prefixModes);
            }
        } else if (key == QLatin1String("CHANTYPES")) {
            m_chanTypes = value;
        } else if (key == QLatin1String("BOT")) {
            // The user mode of bots, also their flag in WHO
            m_botMode = value.isEmpty() ? QChar() : value.at(0);
        } else if (key == QLatin1String("CHANMODES")) {
            const QStringList groups = value.split(u',');
            m_chanModesA = groups.value(0);
            m_chanModesB = groups.value(1);
            m_chanModesC = groups.value(2);
            m_chanModesD = groups.value(3);
        } else if (key == QLatin1String("WHOX")) {
            m_whox = true;
        }
    }
}

ChannelModeKinds IrcSession::modeKinds() const
{
    return {m_prefixModes, m_chanModesA, m_chanModesB, m_chanModesC, m_chanModesD};
}

void IrcSession::applyChannelModes(Buffer *buffer, const QStringList &args, const QString &source,
                                   const QDateTime &time)
{
    const ChannelModeKinds kinds = modeKinds();
    for (const ModeChange &change : parseModeChanges(args, kinds)) {
        switch (kinds.kindOf(change.mode)) {
        case ChannelModeKinds::Rank:
            if (const qsizetype p = m_prefixModes.indexOf(change.mode); p < m_prefixSymbols.size())
                buffer->users()->setPrefix(change.argument, m_prefixSymbols.at(p), change.set);
            break;
        case ChannelModeKinds::List:
            if (MaskListModel *list = buffer->existingMaskList(change.mode); list && !change.argument.isEmpty()) {
                if (change.set)
                    list->added({change.argument, source, time});
                else
                    list->removed(change.argument);
            }
            break;
        default:
            buffer->setMode(change.mode, change.set, change.argument);
            break;
        }
    }
}

bool IrcSession::handleChannelReply(const IrcMessage &m)
{
    if (!m.isNumeric())
        return false;
    const int code = m.command.toInt();
    const QString channel = m.param(1);
    const QString key = channel.toLower();
    Buffer *b = findBuffer(channel);
    if (b && b->type() != Buffer::Channel)
        b = nullptr;
    const auto secondsSinceEpoch = [](const QString &text) {
        bool ok = false;
        const qint64 seconds = text.toLongLong(&ok);
        return ok && seconds > 0 ? QDateTime::fromSecsSinceEpoch(seconds) : QDateTime();
    };

    switch (code) {
    case 324: { // RPL_CHANNELMODEIS <me> <channel> <modes> [<argument>...]
        if (b) {
            const ChannelModeKinds kinds = modeKinds();
            QMap<QChar, QString> modes;
            for (const ModeChange &change : parseModeChanges(m.params.mid(2), kinds)) {
                const ChannelModeKinds::Kind kind = kinds.kindOf(change.mode);
                if (change.set && kind != ChannelModeKinds::Rank && kind != ChannelModeKinds::List)
                    modes.insert(change.mode, change.argument);
            }
            b->setModes(modes);
        }
        if (m_modeRequests.remove(key)) {
            m_creationRequest = key;
            return true;
        }
        m_creationRequest.clear();
        // /mode #channel
        info(b ? b : m_server, tr("Modes of %1: %2").arg(channel, m.params.mid(2).join(u' ')));
        return true;
    }
    case 329: { // RPL_CREATIONTIME <me> <channel> <time>
        const QDateTime created = secondsSinceEpoch(m.param(2));
        if (b)
            b->setCreated(created);
        if (m_creationRequest == key) {
            m_creationRequest.clear();
            return true;
        }
        if (created.isValid())
            info(b ? b : m_server, tr("%1 was created on %2").arg(channel, QLocale().toString(created, QLocale::ShortFormat)));
        return true;
    }
    case 333: // RPL_TOPICWHOTIME <me> <channel> <who> <time>
        if (b)
            b->setTopicAuthor(m.param(2), secondsSinceEpoch(m.param(3)));
        return true;
    case 331: // RPL_NOTOPIC: shown too
        if (b)
            b->setTopic({});
        return false;
    case 367: // RPL_BANLIST <me> <channel> <mask> [<who> <time>]
    case 368: // RPL_ENDOFBANLIST
    case 348: // RPL_EXCEPTLIST
    case 349: // RPL_ENDOFEXCEPTLIST
    case 346: // RPL_INVEXLIST
    case 347: { // RPL_ENDOFINVEXLIST
        const QChar mode = code >= 367 ? u'b' : code >= 348 ? u'e' : u'I';
        const bool end = code == 368 || code == 349 || code == 347;
        if (b) {
            MaskListModel *list = b->ensureMaskList(mode);
            if (end)
                list->finish();
            else
                list->receive({m.param(2), m.param(3), secondsSinceEpoch(m.param(4))});
        }
        auto asked = m_listRequests.find(key);
        if (asked == m_listRequests.end() || !asked->contains(mode))
            return false; // /mode #channel +b: shown
        if (end) {
            asked->removeOne(mode);
            if (asked->isEmpty())
                m_listRequests.erase(asked);
        }
        return true;
    }
    case 482: // ERR_CHANOPRIVSNEEDED <me> <channel> :reason
    case 442: // ERR_NOTONCHANNEL
    case 403: { // ERR_NOSUCHCHANNEL
        // The answer to the first list still asked of that channel
        auto asked = m_listRequests.find(key);
        if (asked == m_listRequests.end() || asked->isEmpty())
            return false;
        const QChar mode = asked->takeFirst();
        if (asked->isEmpty())
            m_listRequests.erase(asked);
        if (b) {
            if (MaskListModel *list = b->existingMaskList(mode))
                list->refuse(m.params.mid(2).join(u' '));
        }
        return true;
    }
    default:
        break;
    }
    return false;
}

void IrcSession::requestChannelModes(Buffer *channel)
{
    if (!channel || channel->type() != Buffer::Channel || !channel->isActive() || !isConnected())
        return;
    m_modeRequests.insert(channel->name().toLower());
    m_conn->send(IrcMessage::make(QStringLiteral("MODE"), {channel->name()}));
}

void IrcSession::requestMaskList(Buffer *channel, const QString &mode)
{
    if (!channel || channel->type() != Buffer::Channel || !channel->isActive() || !isConnected()
        || mode.size() != 1 || modeKinds().kindOf(mode.at(0)) != ChannelModeKinds::List) {
        return;
    }
    QList<QChar> &asked = m_listRequests[channel->name().toLower()];
    if (asked.contains(mode.at(0)))
        return; // the answer is on its way
    asked << mode.at(0);
    channel->ensureMaskList(mode.at(0))->request();
    m_conn->send(IrcMessage::make(QStringLiteral("MODE"), {channel->name(), QStringLiteral("+") + mode}));
}

void IrcSession::setTopic(Buffer *channel, const QString &topic)
{
    if (!channel || channel->type() != Buffer::Channel || !isConnected())
        return;
    // One line
    QString text = topic;
    text.replace(u'\r', u' ').replace(u'\n', u' ');
    m_conn->send(IrcMessage::make(QStringLiteral("TOPIC"), {channel->name(), text}));
}

void IrcSession::setChannelMode(Buffer *channel, const QString &mode, bool set, const QString &value)
{
    if (!channel || channel->type() != Buffer::Channel || !isConnected() || mode.size() != 1)
        return;
    const QChar letter = mode.at(0);
    QStringList params{channel->name(), (set ? QStringLiteral("+") : QStringLiteral("-")) + mode};
    if (modeKinds().takesArgument(letter, set)) {
        QString argument = value.trimmed();
        // The key to unset it: the one known, or any
        if (argument.isEmpty() && !set)
            argument = channel->modes().value(letter);
        if (argument.isEmpty() && !set)
            argument = QStringLiteral("*");
        if (argument.isEmpty() || argument.contains(u' '))
            return;
        params << argument;
    }
    m_conn->send(IrcMessage::make(QStringLiteral("MODE"), params));
}

int IrcSession::topicLength() const
{
    return m_conn->isupport(QStringLiteral("TOPICLEN")).toInt();
}

void IrcSession::handleMessage(const IrcMessage &m)
{
    const QString &cmd = m.command;
    const bool self = sameName(m.nick(), m_conn->nick());

    // Every line, for the scripts that want them: not those of the login
    // (AUTHENTICATE), nor our own messages that carry a password, as the
    // server sends them back (echo-message)
    if (scriptsHear(QStringLiteral("raw")) && cmd != QLatin1String("AUTHENTICATE")
        && !(self && (cmd == QLatin1String("PRIVMSG") || cmd == QLatin1String("NOTICE")) && isSensitive(m.param(1)))) {
        QVariantMap event = scriptEventOf(m);
        QByteArray raw = m.serialize();
        raw.chop(2); // CRLF
        event.insert(QStringLiteral("line"), QString::fromUtf8(raw));
        event.insert(QStringLiteral("command"), cmd);
        event.insert(QStringLiteral("params"), m.params);
        event.insert(QStringLiteral("source"), m.source);
        event.insert(QStringLiteral("tags"), tagsOf(m));
        emit scriptEvent(QStringLiteral("raw"), event);
    }
    processMessage(m);
}

void IrcSession::processMessage(const IrcMessage &m)
{
    const QString &cmd = m.command;
    const QString nick = m.nick();
    const bool self = sameName(nick, m_conn->nick());
    const QDateTime time = m.time();

    // What the server passes on may change: known once the connection read it
    if (cmd == QLatin1String("005") || cmd == QLatin1String("CAP"))
        QMetaObject::invokeMethod(this, &IrcSession::tagsChanged, Qt::QueuedConnection);
    if (handleBouncer(m) || handleMultiline(m) || handleBatch(m))
        return;
    // The answer of the service asked to log us in, or the server saying we
    // are (ircu with +x: our hidden host): the channels that wait are joined
    if (!m_loginService.isEmpty() && (cmd == QLatin1String("NOTICE") || cmd == QLatin1String("PRIVMSG"))
        && sameName(nick, m_loginService) && sameName(m.param(0), m_conn->nick()))
        loginAnswered();
    else if (cmd == QLatin1String("900")) // RPL_LOGGEDIN
        loginAnswered();
    else if (cmd == QLatin1String("396") && m_loginService.isEmpty() && !m_needLogin.isEmpty()) // RPL_HOSTHIDDEN
        loginAnswered();
    if (cmd == QLatin1String("001")) {
        m_welcomeTime = time;
    } else if (cmd == QLatin1String("376") || cmd == QLatin1String("422")) {
        // The end of the welcome: how far the conversations open here were
        // read, then what was said in them meanwhile
        for (const Buffer *b : std::as_const(m_buffers)) {
            if (b->type() == Buffer::Query)
                requestReadMarker(b->name());
        }
        requestMissed();
        // A bouncer that does not tell its networks by itself: asked for them
        if (isBouncerConnection() && !m_conn->hasCap(Bouncer::NotifyCap))
            m_conn->send(IrcMessage::make(QStringLiteral("BOUNCER"), {QStringLiteral("LISTNETWORKS")}));
    }
    // The server's history asked by adIRC: not for the user
    if (cmd == QLatin1String("FAIL") && m.param(0).compare(QLatin1String("CHATHISTORY"), Qt::CaseInsensitive) == 0) {
        // FAIL CHATHISTORY <code> <subcommand> <target> ...: the pages that came are shown
        const QString target = m.param(3);
        if (m_historyFetches.contains(target.toLower()))
            showHistory(target, QStringLiteral("chathistory"), m_historyFetches.take(target.toLower()).lines);
        return;
    }
    // The read markers, neither: what was read elsewhere is applied here
    if (cmd == QLatin1String("MARKREAD")) {
        handleReadMarker(m);
        return;
    }
    if (cmd == QLatin1String("FAIL") && m.param(0).compare(QLatin1String("MARKREAD"), Qt::CaseInsensitive) == 0)
        return;
    // IRCv3 bot mode: whoever sends the bot tag is a bot
    if (m.tags.contains(QStringLiteral("bot")) && !m.nick().isEmpty() && !sameName(m.nick(), m_conn->nick())) {
        const auto it = m_users.constFind(m.nick().toLower());
        if (it == m_users.cend() || !it->bot)
            updateUser(m.nick(), [](UserInfo &u) { u.bot = true; });
    }
    if (handleRegistration(m))
        return;
    if (handleStandardReply(m, time))
        return;

    if (handleUserInfo(m) || handleWhois(m) || handleChannelReply(m))
        return;

    if (cmd == QLatin1String("PRIVMSG") || cmd == QLatin1String("NOTICE")) {
        handleTextMessage(m, cmd == QLatin1String("NOTICE"));
        return;
    }
    // A message deleted (draft/message-redaction): said in its place
    if (cmd == QLatin1String("REDACT")) {
        applyRedaction(redactedIn(m), m);
        return;
    }
    // Never shown: what the tags carry (reactions) is
    if (cmd == QLatin1String("TAGMSG")) {
        handleTagMessage(m);
        return;
    }

    if (cmd == QLatin1String("JOIN")) {
        const QString channel = m.param(0);
        Buffer *b = ensureBuffer(channel, Buffer::Channel);
        // Told to the scripts last: once the channel knows it (its members,
        // active) and shows it
        const auto tellScripts = [&] {
            if (!scriptsHear(QStringLiteral("join")))
                return;
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("channel"), b->name());
            // extended-join: their account ("*": none) and real name
            const bool extended = m.params.size() >= 3;
            event.insert(QStringLiteral("account"),
                         extended && m.param(1) != QLatin1String("*") ? m.param(1) : QString());
            event.insert(QStringLiteral("realName"), extended ? IrcFormatter::strip(m.param(2)) : QString());
            emit scriptEvent(QStringLiteral("join"), event);
        };
        if (self) {
            m_typingRefused.remove(channel.toLower());
            m_needLogin.removeIf([&channel](const QString &c) { return sameName(c, channel); });
            b->users()->clear();
            b->setActive(true);
            m_whoOnJoin.insert(channel.toLower());
            addAutojoin(b->name());
            MessageLine l = line(MessageModel::Join, tr("You have joined %1").arg(channel), nick, time);
            l.self = true;
            b->addMessage(l);
            // What was said while we were away
            requestServerHistory(b);
            const qsizetype idx = m_focusOnJoin.indexOf(channel.toLower());
            if (idx >= 0) {
                m_focusOnJoin.removeAt(idx);
                emit bufferActivated(b);
            } else if (m_focusNextJoin) {
                emit startupChannelJoined(b);
            }
            m_focusNextJoin = false;
            tellScripts();
        } else {
            // extended-join: account ("*": none) and real name
            updateUser(nick, [&](UserInfo &u) {
                u.ident = m.ident();
                u.host = m.host();
                if (m.params.size() >= 3) {
                    u.account = m.param(1) == QLatin1String("*") ? QString() : m.param(1);
                    u.realName = IrcFormatter::strip(m.param(2));
                }
            }, false);
            b->users()->add(nick);
            MessageLine l = line(MessageModel::Join, tr("%1 (%2@%3) has joined").arg(nick, m.ident(), m.host()),
                                 nick, time);
            // Back from a netsplit (in the channels they were in): one line
            // for all of them
            Netsplit split = splitOf(m, kNetjoinBatch);
            const auto away = m_splitAway.find(nick.toLower());
            if (away != m_splitAway.end() && away->channels.contains(b->name().toLower())) {
                if (!split.isValid() && away->time.secsTo(l.time) <= kSplitMemory)
                    split = away->split;
                away->channels.removeOne(b->name().toLower());
                if (away->channels.isEmpty())
                    m_splitAway.erase(away);
            }
            if (split.isValid()) {
                addToSplitLine(m_splitJoins, b->name(), split, nick, l.time);
                waitForSplitLines();
                tellScripts();
                return;
            }
            l.quiet = !b->spokeRecently(nick, l.time);
            b->addMessage(l);
            tellScripts();
        }
        return;
    }

    if (cmd == QLatin1String("PART")) {
        Buffer *b = findBuffer(m.param(0));
        if (!b)
            return;
        const QString reason = m.param(1);
        if (self) {
            b->setActive(false);
            b->users()->clear();
            b->clearTyping();
            forgetAbsentUsers();
            removeAutojoin(b->name());
            MessageLine l = line(MessageModel::Part, tr("You have left %1").arg(b->name()), nick, time);
            l.self = true;
            b->addMessage(l);
        } else {
            b->users()->remove(nick);
            b->stopTyping(nick);
            forgetUser(nick);
            const QString text = reason.isEmpty() ? tr("%1 has left").arg(nick)
                                                  : tr("%1 has left (%2)").arg(nick, reason);
            MessageLine l = line(MessageModel::Part, text, nick, time);
            l.quiet = !b->spokeRecently(nick, l.time);
            b->addMessage(l);
        }
        if (scriptsHear(QStringLiteral("part"))) {
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("channel"), b->name());
            event.insert(QStringLiteral("reason"), reason);
            emit scriptEvent(QStringLiteral("part"), event);
        }
        return;
    }

    if (cmd == QLatin1String("QUIT")) {
        const QString reason = m.param(0);
        const QString text = reason.isEmpty() ? tr("%1 has quit").arg(nick) : tr("%1 has quit (%2)").arg(nick, reason);
        // In a netsplit, the channels have one line for all of them; a
        // private conversation has its own
        const Netsplit split = self ? Netsplit() : splitOf(m, kNetsplitBatch);
        const QDateTime when = time.isValid() ? time : QDateTime::currentDateTime();
        QStringList splitChannels;
        QStringList channels; // where they were
        for (Buffer *b : std::as_const(m_buffers)) {
            const bool inChannel = b->type() == Buffer::Channel && b->users()->remove(nick);
            const bool isQuery = b->type() == Buffer::Query && sameName(b->name(), nick);
            if (!inChannel && !isQuery)
                continue;
            b->stopTyping(nick);
            if (inChannel)
                channels << b->name();
            if (inChannel && split.isValid()) {
                addToSplitLine(m_splitQuits, b->name(), split, nick, when);
                splitChannels << b->name().toLower();
                continue;
            }
            MessageLine l = line(MessageModel::Quit, text, nick, when);
            l.quiet = inChannel && !b->spokeRecently(nick, l.time);
            b->addMessage(l);
        }
        if (!splitChannels.isEmpty()) {
            m_splitAway.insert(nick.toLower(), {split, when, splitChannels});
            waitForSplitLines();
        }
        m_users.remove(nick.toLower());
        m_heardFrom.remove(nick.toLower());
        if (scriptsHear(QStringLiteral("quit"))) {
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("reason"), reason);
            event.insert(QStringLiteral("channels"), channels);
            event.insert(QStringLiteral("netsplit"), split.isValid());
            emit scriptEvent(QStringLiteral("quit"), event);
        }
        return;
    }

    if (cmd == QLatin1String("NICK")) {
        const QString newNick = m.param(0);
        const QString text = self ? tr("You are now known as %1").arg(newNick)
                                  : tr("%1 is now known as %2").arg(nick, newNick);
        if (const auto it = m_users.constFind(nick.toLower()); it != m_users.cend()) {
            const UserInfo info = it.value();
            m_users.erase(it);
            m_users.insert(newNick.toLower(), info);
        }
        if (m_heardFrom.remove(nick.toLower()))
            m_heardFrom.insert(newNick.toLower());
        bool renamedQuery = false;
        MessageLine l = line(MessageModel::Nick, text, newNick, time);
        l.self = self;
        QStringList channels; // where they are
        for (Buffer *b : std::as_const(m_buffers)) {
            b->renameTyping(nick, newNick);
            if (b->type() == Buffer::Channel && b->users()->rename(nick, newNick)) {
                channels << b->name();
                MessageLine change = l;
                change.quiet = !self && !b->spokeRecently(nick, l.time);
                b->renameSpeaker(nick, newNick);
                b->addMessage(change);
            } else if (b->type() == Buffer::Query && sameName(b->name(), nick)) {
                b->setName(newNick);
                b->addMessage(l);
                renamedQuery = true;
            }
        }
        if (self) {
            m_server->addMessage(l);
            m_nickAsked.clear();
        } else {
            emit userRenamed(nick, newNick);
        }
        if (renamedQuery)
            emit buffersChanged();
        if (scriptsHear(QStringLiteral("nick"))) {
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("self"), self);
            event.insert(QStringLiteral("newNick"), newNick);
            event.insert(QStringLiteral("channels"), channels);
            emit scriptEvent(QStringLiteral("nick"), event);
        }
        return;
    }

    if (cmd == QLatin1String("KICK")) {
        Buffer *b = findBuffer(m.param(0));
        if (!b)
            return;
        const QString victim = m.param(1);
        const QString reason = m.param(2);
        if (sameName(victim, m_conn->nick())) {
            b->setActive(false);
            b->users()->clear();
            b->clearTyping();
            forgetAbsentUsers();
            removeAutojoin(b->name());
            b->addMessage(line(MessageModel::Kick,
                               tr("You were kicked from %1 by %2 (%3)").arg(b->name(), nick, reason), nick, time));
        } else {
            b->users()->remove(victim);
            b->stopTyping(victim);
            forgetUser(victim);
            b->addMessage(line(MessageModel::Kick, tr("%1 was kicked by %2 (%3)").arg(victim, nick, reason), nick, time));
        }
        if (scriptsHear(QStringLiteral("kick"))) {
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("channel"), b->name());
            event.insert(QStringLiteral("kicked"), victim);
            event.insert(QStringLiteral("kickedSelf"), sameName(victim, m_conn->nick()));
            event.insert(QStringLiteral("reason"), reason);
            emit scriptEvent(QStringLiteral("kick"), event);
        }
        return;
    }

    if (cmd == QLatin1String("TOPIC")) {
        if (Buffer *b = findBuffer(m.param(0))) {
            b->setTopic(m.param(1), nick, time);
            b->addMessage(line(MessageModel::Topic, tr("%1 changed the topic to: %2").arg(nick, m.param(1)), nick, time));
            if (scriptsHear(QStringLiteral("topic"))) {
                QVariantMap event = scriptEventOf(m);
                event.insert(QStringLiteral("channel"), b->name());
                event.insert(QStringLiteral("topic"), m.param(1));
                emit scriptEvent(QStringLiteral("topic"), event);
            }
        }
        return;
    }

    if (cmd == QLatin1String("MODE")) {
        const QString target = m.param(0);
        const QString modes = m.params.mid(1).join(u' ');
        if (isChannel(target)) {
            if (Buffer *b = findBuffer(target)) {
                applyChannelModes(b, m.params.mid(1), m.source, time);
                const MessageLine l = line(MessageModel::Mode, tr("%1 sets mode %2").arg(nick, modes), nick, time);
                // A server giving their ranks back to those of a netsplit:
                // after the line of their return
                const bool fromServer = !m.source.contains(u'!') && !m.source.contains(u'@');
                if (!fromServer || !holdAfterSplitLine(b->name(), l))
                    b->addMessage(l);
            }
        } else {
            m_server->addMessage(line(MessageModel::Mode, tr("%1 sets mode %2 on %3").arg(nick, modes, target), nick, time));
        }
        if (scriptsHear(QStringLiteral("mode"))) {
            QVariantMap event = scriptEventOf(m);
            event.insert(QStringLiteral("target"), target);
            event.insert(QStringLiteral("channel"), isChannel(target) ? target : QString());
            event.insert(QStringLiteral("modes"), m.param(1));
            event.insert(QStringLiteral("args"), m.params.mid(2));
            emit scriptEvent(QStringLiteral("mode"), event);
        }
        return;
    }

    if (cmd == QLatin1String("INVITE")) {
        if (!m_ignores.ignores(m.source, IgnoreList::Invite)) {
            info(m_server, tr("%1 invites you to %2").arg(nick, m.param(1)));
            if (scriptsHear(QStringLiteral("invite"))) {
                QVariantMap event = scriptEventOf(m);
                event.insert(QStringLiteral("channel"), m.param(1));
                emit scriptEvent(QStringLiteral("invite"), event);
            }
        }
        return;
    }

    if (cmd == QLatin1String("005")) {
        handleIsupport(m);
        return;
    }

    if (cmd == QLatin1String("332")) { // RPL_TOPIC
        if (Buffer *b = findBuffer(m.param(1))) {
            // Who set it follows (RPL_TOPICWHOTIME); the same topic asked
            // again (/topic) keeps its author meanwhile
            if (b->topic() != m.param(2))
                b->setTopic(m.param(2));
            MessageLine l = line(MessageModel::Topic, tr("Topic: %1").arg(m.param(2)), {}, time);
            l.persist = false; // repeated on every join
            b->addMessage(l);
        }
        return;
    }

    if (cmd == QLatin1String("353")) { // RPL_NAMREPLY
        if (Buffer *b = findBuffer(m.param(2)); b && b->isActive()) {
            const QStringList entries = m.param(3).split(u' ', Qt::SkipEmptyParts);
            // userhost-in-names: "@nick!user@host"
            for (const QString &entry : entries) {
                const qsizetype bang = entry.indexOf(u'!');
                const qsizetype at = entry.indexOf(u'@', bang);
                if (bang <= 0 || at < 0)
                    continue;
                qsizetype start = 0;
                while (start < bang && m_prefixSymbols.contains(entry.at(start)))
                    ++start;
                updateUser(entry.mid(start, bang - start), [&](UserInfo &u) {
                    u.ident = entry.mid(bang + 1, at - bang - 1);
                    u.host = entry.mid(at + 1);
                }, false);
            }
            b->users()->addNames(entries);
            return;
        }
        info(m_server, m.params.mid(2).join(u' '));
        return;
    }

    if (cmd == QLatin1String("366")) { // RPL_ENDOFNAMES
        if (Buffer *b = findBuffer(m.param(1))) {
            b->users()->endNames();
            if (m_whoOnJoin.remove(b->name().toLower()))
                requestWho(b);
        }
        return;
    }

    // The channel list goes to its own window, not to the console. A list
    // that we did not ask for (LIST sent with /quote) opens it too.
    if (cmd == QLatin1String("321") || cmd == QLatin1String("322")) {
        if (!m_channelList->isLoading()) {
            m_channelList->begin();
            emit channelListRequested();
        }
        if (cmd == QLatin1String("322"))
            m_channelList->add(m.param(1), m.param(2).toInt(), m.param(3));
        return;
    }
    if (cmd == QLatin1String("323")) {
        m_channelList->finish();
        return;
    }
    // LIST refused (too soon after the last one, or too long a list)
    if (m_channelList->isLoading()
        && ((cmd == QLatin1String("263") && m.param(1).compare(QLatin1String("LIST"), Qt::CaseInsensitive) == 0)
            || cmd == QLatin1String("416"))) {
        m_channelList->fail(m.params.mid(2).join(u' '));
        return;
    }

    static const QStringList silent = {
        QStringLiteral("PING"),   QStringLiteral("PONG"),    QStringLiteral("CAP"),
        QStringLiteral("AUTHENTICATE"),
        QStringLiteral("333"),    QStringLiteral("ERROR"),
    };
    if (silent.contains(cmd))
        return;

    if (m.isNumeric() && answersTyping(m))
        return;
    if ((cmd == QLatin1String("305") || cmd == QLatin1String("306")) && noteAwayReply(cmd == QLatin1String("306")))
        return;
    if (m.isNumeric()) {
        const int code = cmd.toInt();
        const QString text = m.params.mid(1).join(u' ');
        // Not let into a channel: why, for its window. Those open to
        // logged-in people only are joined again once logged in.
        if (const QString channel = m.param(1); isChannel(channel)) {
            Buffer *b = findBuffer(channel);
            const QString why = joinRefusal(code, channel);
            if (!why.isEmpty() && (!b || (b->type() == Buffer::Channel && !b->isActive()))) {
                if (b)
                    b->setJoinError(why);
                if (code == 477 && !m_needLogin.contains(channel, Qt::CaseInsensitive))
                    m_needLogin << (b ? b->name() : channel);
            }
        }
        int kind = MessageModel::Info;
        if (code >= 400 && code < 600)
            kind = MessageModel::Error;
        else if (code == 372 || code == 375 || code == 376)
            kind = MessageModel::Motd;
        m_server->addMessage(line(kind, text, {}, time));
        // Errors about a channel/nick are also shown where the user is looking
        if (kind == MessageModel::Error) {
            Buffer *about = findBuffer(m.param(1));
            if (about)
                about->addMessage(line(kind, m.params.mid(2).join(u' '), {}, time));
            // The nick asked with /nick (in use, invalid...): told where it was asked
            if ((code == 432 || code == 433 || code == 437) && !m_nickAsked.isEmpty()
                && sameName(m.param(1), m_nickAsked)) {
                if (m_nickAskedIn && m_nickAskedIn != m_server && m_nickAskedIn != about)
                    m_nickAskedIn->addMessage(line(kind, tr("Nickname %1 refused: %2")
                                                             .arg(m.param(1), m.params.mid(2).join(u' ')),
                                                   {}, time));
                m_nickAsked.clear();
            }
        }
        return;
    }

    info(m_server, cmd + u' ' + m.params.join(u' '));
}

bool IrcSession::handleStandardReply(const IrcMessage &m, const QDateTime &time)
{
    const QString &type = m.command;
    const bool fail = type == QLatin1String("FAIL");
    if ((!fail && type != QLatin1String("WARN") && type != QLatin1String("NOTE")) || m.params.size() < 3)
        return false;
    // The command it answers ("*": none), a code for programs, details for
    // developers, and what it means, for the user
    const QString command = m.param(0).toUpper();
    QString text = m.params.constLast().trimmed();
    if (text.isEmpty())
        text = m.param(1);
    const int kind = fail ? MessageModel::Error : type == QLatin1String("WARN") ? MessageModel::Warning : MessageModel::Info;
    m_server->addMessage(line(kind, text, {}, time));

    // A nick asked with /nick (Ergo: reserved for another account): told
    // where it was asked, as its numerics are
    if (fail && command == QLatin1String("NICK") && m.params.size() >= 4 && !m_nickAsked.isEmpty()
        && sameName(m.param(2), m_nickAsked)) {
        if (m_nickAskedIn && m_nickAskedIn != m_server)
            m_nickAskedIn->addMessage(line(kind, tr("Nickname %1 refused: %2").arg(m.param(2), text), {}, time));
        m_nickAsked.clear();
        return true;
    }
    // Also in the channel it is about, open here, or else where the command
    // was given
    Buffer *about = nullptr;
    for (qsizetype i = 2; i < m.params.size() - 1 && !about; ++i) {
        if (isChannel(m.param(i)))
            about = findBuffer(m.param(i));
    }
    if (!about && command != QLatin1String("*"))
        about = askedIn(command);
    if (about && about != m_server)
        about->addMessage(line(kind, text, {}, time));
    return true;
}

Buffer *IrcSession::askedIn(const QString &command) const
{
    const auto it = m_askedIn.constFind(command);
    if (it == m_askedIn.cend() || !it->buffer || it->since.hasExpired(kAskedAnswerMs))
        return nullptr;
    return it->buffer;
}

// ---------------------------------------------------------------------------
// What is known about people
// ---------------------------------------------------------------------------

// Updates m_users; returns true when the message is fully handled
bool IrcSession::handleUserInfo(const IrcMessage &m)
{
    const QString &cmd = m.command;
    const QString nick = m.nick();

    // Every message says where its sender comes from
    if (!nick.isEmpty() && m.source.contains(u'!')) {
        const auto it = m_users.find(nick.toLower());
        if (it != m_users.end() && (it->ident != m.ident() || it->host != m.host())) {
            it->ident = m.ident();
            it->host = m.host();
            notifyUser(nick);
        }
    }

    if (cmd == QLatin1String("AWAY")) { // away-notify
        updateUser(nick, [&](UserInfo &u) {
            u.away = !m.param(0).isEmpty();
            u.awayMessage = IrcFormatter::strip(m.param(0));
        });
        return true;
    }
    if (cmd == QLatin1String("ACCOUNT")) { // account-notify
        updateUser(nick, [&](UserInfo &u) { u.account = m.param(0) == QLatin1String("*") ? QString() : m.param(0); });
        return true;
    }
    if (cmd == QLatin1String("CHGHOST")) {
        updateUser(nick, [&](UserInfo &u) {
            u.ident = m.param(0);
            u.host = m.param(1);
        });
        return true;
    }
    if (cmd == QLatin1String("SETNAME")) {
        updateUser(nick, [&](UserInfo &u) { u.realName = IrcFormatter::strip(m.param(0)); });
        return true;
    }

    // WHO after joining a channel: not shown. Flags: H here, G gone (away)
    if (cmd == QLatin1String("352")) { // me channel user host server nick flags :hops realname
        if (!m_whoPending.contains(m.param(1).toLower()))
            return false;
        updateUser(m.param(5), [&](UserInfo &u) {
            u.ident = m.param(2);
            u.host = m.param(3);
            u.away = m.param(6).startsWith(u'G');
            u.bot = !m_botMode.isNull() && m.param(6).contains(m_botMode);
            u.realName = IrcFormatter::strip(m.param(7).section(u' ', 1));
        }, false);
        return true;
    }
    if (cmd == QLatin1String("354")) { // WHOX %tcuhnfar: me token channel user host nick flags account realname
        if (m.param(1) != QLatin1String("742"))
            return false;
        updateUser(m.param(5), [&](UserInfo &u) {
            u.ident = m.param(3);
            u.host = m.param(4);
            u.away = m.param(6).startsWith(u'G');
            u.bot = !m_botMode.isNull() && m.param(6).contains(m_botMode);
            u.account = m.param(7) == QLatin1String("0") ? QString() : m.param(7);
            u.realName = IrcFormatter::strip(m.param(8));
        }, false);
        return true;
    }
    if (cmd == QLatin1String("315")) { // end of WHO
        if (!m_whoPending.remove(m.param(1).toLower()))
            return false;
        if (Buffer *b = findBuffer(m.param(1)))
            b->users()->allInfoChanged();
        return true;
    }

    // WHOIS replies are shown, and teach something about people we know
    const auto known = [this](const QString &n) { return m_users.contains(n.toLower()); };
    if (cmd == QLatin1String("311") && known(m.param(1))) { // me nick user host * :realname
        updateUser(m.param(1), [&](UserInfo &u) {
            u.ident = m.param(2);
            u.host = m.param(3);
            u.realName = IrcFormatter::strip(m.param(5));
        });
    } else if (cmd == QLatin1String("330") && known(m.param(1))) { // me nick account :is logged in as
        updateUser(m.param(1), [&](UserInfo &u) { u.account = m.param(2); });
    } else if (cmd == QLatin1String("301") && known(m.param(1))) { // me nick :away message
        updateUser(m.param(1), [&](UserInfo &u) {
            u.away = true;
            u.awayMessage = IrcFormatter::strip(m.param(2));
        });
    }
    return false;
}

void IrcSession::whois(const QString &nick)
{
    QString who = nick.trimmed();
    if (who.startsWith(u'=')) // a DCC chat
        who.remove(0, 1);
    if (who.isEmpty() || !isConnected())
        return;
    // Channels and masks: the replies are shown as they come
    if (!isChannel(who) && !who.contains(u',') && !who.contains(u'*') && !who.contains(u'?'))
        ++m_whois[who.toLower()].count;
    m_conn->send(IrcMessage::make(QStringLiteral("WHOIS"), {who}));
}

bool IrcSession::handleWhois(const IrcMessage &m)
{
    if (m_whois.isEmpty() || !m.isNumeric())
        return false;
    const auto it = m_whois.find(m.param(1).toLower());
    if (it == m_whois.end())
        return false;
    if (m.command != QLatin1String("318"))
        return it->reply.add(m);

    // The end
    QVariantMap whois = it->reply.toMap();
    const QString nick = it->reply.nick.isEmpty() ? m.param(1) : it->reply.nick;
    whois.insert(QStringLiteral("nick"), nick);
    whois.insert(QStringLiteral("color"), nickColor(nick));
    whois.insert(QStringLiteral("self"), sameName(nick, m_conn->nick()));
    QVariantList channels;
    for (const QString &entry : std::as_const(it->reply.channels)) {
        const qsizetype start = WhoisReply::channelStart(entry, m_prefixSymbols, m_chanTypes);
        const QString name = entry.mid(start);
        const Buffer *b = findBuffer(name);
        channels << QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("prefix"), entry.left(start)},
            {QStringLiteral("joined"), b && b->type() == Buffer::Channel && b->isActive()},
        };
    }
    whois.insert(QStringLiteral("channels"), channels);
    if (--it->count > 0)
        it->reply = {};
    else
        m_whois.erase(it);
    emit whoisReceived(whois);
    return true;
}

void IrcSession::updateUser(const QString &nick, const std::function<void(UserInfo &)> &change, bool notify)
{
    if (nick.isEmpty())
        return;
    change(m_users[nick.toLower()]);
    if (notify)
        notifyUser(nick);
}

void IrcSession::notifyUser(const QString &nick)
{
    for (Buffer *b : std::as_const(m_buffers)) {
        if (b->type() == Buffer::Channel)
            b->users()->infoChanged(nick);
    }
}

// Someone who shares no channel with us anymore
void IrcSession::forgetUser(const QString &nick)
{
    for (Buffer *b : std::as_const(m_buffers)) {
        if (b->type() == Buffer::Channel && b->users()->contains(nick))
            return;
    }
    m_users.remove(nick.toLower());
}

void IrcSession::forgetAbsentUsers()
{
    QSet<QString> present;
    for (Buffer *b : std::as_const(m_buffers)) {
        if (b->type() != Buffer::Channel)
            continue;
        for (const QString &n : b->users()->nicks())
            present.insert(n.toLower());
    }
    for (auto it = m_users.begin(); it != m_users.end();) {
        if (present.contains(it.key()))
            ++it;
        else
            it = m_users.erase(it);
    }
}

// Real names, accounts and away states of a channel just joined. Big
// channels are left out: thousands of replies for a tooltip.
void IrcSession::requestWho(Buffer *channel)
{
    constexpr int kMaxMembers = 500;
    if (!isConnected() || channel->users()->count() > kMaxMembers)
        return;
    m_whoPending.insert(channel->name().toLower());
    m_conn->send(IrcMessage::make(QStringLiteral("WHO"), m_whox ? QStringList{channel->name(), QStringLiteral("%tcuhnfar,742")}
                                                                : QStringList{channel->name()}));
}

QVariantList IrcSession::modeOptions() const
{
    const auto rankName = [](QChar mode) {
        switch (mode.unicode()) {
        case 'q': return tr("Owner");
        case 'a': return tr("Admin");
        case 'o': return tr("Operator");
        case 'h': return tr("Half-operator");
        case 'v': return tr("Voice");
        case 'Y': return tr("IRC operator");
        }
        return tr("Rank %1").arg(mode);
    };
    const auto describe = [](QChar mode) {
        switch (mode.unicode()) {
        case 'b': return tr("Ban");
        case 'e': return tr("Ban exception");
        case 'I': return tr("Invite exception");
        case 'q': return tr("Quiet: can join but not speak");
        case 'k': return tr("Key: password to join");
        case 'l': return tr("Limit of members");
        case 'f': return tr("Forward or flood protection, depending on the network");
        case 'j': return tr("Join throttle");
        case 'L': return tr("Overflow channel");
        case 'i': return tr("Invite only");
        case 'm': return tr("Moderated: only voiced members speak");
        case 'n': return tr("No messages from outside");
        case 't': return tr("Only operators change the topic");
        case 's': return tr("Secret");
        case 'p': return tr("Private");
        case 'r': return tr("Registered users only, or registered channel");
        case 'R': return tr("Registered users only");
        case 'c': return tr("No colors");
        case 'C': return tr("No CTCPs");
        case 'S': return tr("Colors removed");
        case 'z': return tr("Secure connections only");
        case 'P': return tr("Permanent");
        case 'g': return tr("Anyone can invite");
        case 'T': return tr("No notices");
        case 'M': return tr("Only registered users speak");
        case 'N': return tr("No nick changes");
        case 'u': return tr("Auditorium");
        case 'Q': return tr("No forwarding, or no kicks");
        }
        return tr("Mode %1").arg(mode);
    };

    QVariantList out;
    const auto add = [&](QChar mode, const QString &param, const QString &symbol, const QString &description) {
        out << QVariantMap{{QStringLiteral("mode"), QString(mode)},
                           {QStringLiteral("param"), param},
                           {QStringLiteral("symbol"), symbol},
                           {QStringLiteral("description"), description}};
    };
    for (qsizetype i = 0; i < m_prefixModes.size(); ++i) // ranks, highest first
        add(m_prefixModes.at(i), QStringLiteral("nick"), i < m_prefixSymbols.size() ? QString(m_prefixSymbols.at(i)) : QString(), rankName(m_prefixModes.at(i)));
    for (QChar c : m_chanModesA)
        add(c, QStringLiteral("mask"), {}, describe(c));
    for (QChar c : m_chanModesB + m_chanModesC)
        add(c, QStringLiteral("value"), {}, describe(c));
    for (QChar c : m_chanModesD)
        add(c, {}, {}, describe(c));
    return out;
}

void IrcSession::handleTextMessage(const IrcMessage &m, bool notice)
{
    QString target = m.param(0);
    QString text = m.param(1);
    const QString nick = m.nick();
    const bool self = sameName(nick, m_conn->nick());
    int kind = notice ? MessageModel::Notice : MessageModel::Message;

    // STATUSMSG: "@#channel"
    while (target.size() > 1 && m_prefixSymbols.contains(target.at(0)) && !isChannel(target))
        target.remove(0, 1);

    // CTCP
    QString ctcp, arg;
    const bool isCtcp = text.size() > 1 && text.startsWith(kCtcp);
    if (isCtcp) {
        QString body = text.mid(1);
        if (body.endsWith(kCtcp))
            body.chop(1);
        ctcp = body.section(u' ', 0, 0).toUpper();
        arg = body.section(u' ', 1);
    }

    // Ignored people: neither shown, logged, answered nor announced
    if (!self && m.source.contains(u'!')) {
        const IgnoreList::Type type = isCtcp && ctcp == QLatin1String("DCC")    ? IgnoreList::Dcc
                                      : isCtcp && ctcp != QLatin1String("ACTION") ? IgnoreList::Ctcp
                                      : notice                                           ? IgnoreList::Notice
                                      : isChannel(target)                                ? IgnoreList::Channel
                                                                                         : IgnoreList::Private;
        if (m_ignores.ignores(m.source, type))
            return;
    }

    if (isCtcp) {
        if (ctcp == QLatin1String("ACTION")) {
            kind = MessageModel::Action;
            text = arg;
        } else if (ctcp == QLatin1String("DCC")) {
            // To us only: an offer to a whole channel is not one
            if (!self && !isChannel(target)) {
                if (notice)
                    emit dccReplyReceived(nick, arg);
                else
                    emit dccRequestReceived(nick, arg);
            }
            return;
        } else {
            if (notice) {
                info(m_server, tr("CTCP %1 reply from %2: %3").arg(ctcp, nick, arg));
            } else if (!self) {
                info(m_server, tr("CTCP %1 request from %2").arg(ctcp, nick));
                replyCtcp(nick, ctcp, arg);
                if (scriptsHear(QStringLiteral("ctcp"))) {
                    QVariantMap event = scriptEventOf(m);
                    event.insert(QStringLiteral("target"), target);
                    event.insert(QStringLiteral("channel"), isChannel(target) ? target : QString());
                    event.insert(QStringLiteral("command"), ctcp);
                    event.insert(QStringLiteral("args"), arg);
                    emit scriptEvent(QStringLiteral("ctcp"), event);
                }
            }
            return;
        }
    }

    // Echo of a connect command (identification): neither shown nor logged
    if (self && !m_silentEcho.isEmpty() && m_silentEcho.remove(target.toLower() + u' ' + text))
        return;

    Buffer *b = nullptr;
    const bool fromServer = !m.source.contains(u'!');
    if (!self && !fromServer && !isChannel(target))
        m_heardFrom.insert(nick.toLower());
    if (isChannel(target)) {
        b = ensureBuffer(target, Buffer::Channel);
    } else if (notice) {
        if (!fromServer && isConnected())
            b = findBuffer(self ? conversationOf(target) : nick);
        if (!b)
            b = m_server;
    } else {
        b = ensureBuffer(self ? conversationOf(target) : nick, Buffer::Query);
    }

    MessageLine l = line(kind, text, nick.isEmpty() ? m.source : nick, m.time());
    l.self = self;
    l.bot = !self && isBot(m, nick);
    l.msgid = m.tags.value(QStringLiteral("msgid"));
    l.replyTo = replyOf(m);
    l.highlight = !self && b->type() != Buffer::Server
                  && isHighlight(m.source.contains(u'!') ? m.source : addressOf(nick), text);
    noteAnswerToUser(l, b);
    // Server notices ("*** Looking up your hostname...") are not worth keeping
    l.persist = !(notice && fromServer) && !(self && isSensitive(text));
    b->addMessage(l);

    // What the others say, for the scripts: not our own messages, which
    // could make a script answer itself
    const QString type = notice ? QStringLiteral("notice") : QStringLiteral("message");
    if (!self && scriptsHear(type)) {
        QVariantMap event = scriptEventOf(m);
        event.insert(QStringLiteral("target"), target);
        event.insert(QStringLiteral("channel"), b->type() == Buffer::Channel ? b->name() : QString());
        // Where it is shown: "" for the server's console
        event.insert(QStringLiteral("window"), b->type() == Buffer::Server ? QString() : b->name());
        event.insert(QStringLiteral("text"), text);
        event.insert(QStringLiteral("action"), kind == MessageModel::Action);
        event.insert(QStringLiteral("private"), !isChannel(target));
        event.insert(QStringLiteral("server"), fromServer);
        event.insert(QStringLiteral("highlight"), l.highlight);
        event.insert(QStringLiteral("msgid"), l.msgid);
        event.insert(QStringLiteral("tags"), tagsOf(m));
        emit scriptEvent(type, event);
    }
}

QString IrcSession::addressOf(const QString &nick) const
{
    const auto it = m_users.constFind(nick.toLower());
    if (it == m_users.cend())
        return nick + QStringLiteral("!@");
    return nick + u'!' + it->ident + u'@' + it->host;
}

QStringList IrcSession::ignoresOf(const QString &nick) const
{
    return nick.isEmpty() ? QStringList() : m_ignores.matching(addressOf(nick));
}

QVariantList IrcSession::ignoreEntries() const
{
    QVariantList out;
    for (const IgnoreList::Entry &e : m_ignores.entries())
        out << QVariantMap{{QStringLiteral("mask"), e.mask}, {QStringLiteral("types"), IgnoreList::describe(e.types)}};
    return out;
}

int IrcSession::addIgnores(const QStringList &lines)
{
    int changed = 0;
    for (const QString &line : lines) {
        IgnoreList::Entry entry;
        if (!IgnoreList::parse(line, &entry))
            continue;
        for (const IgnoreList::Entry &e : m_ignores.entries()) {
            if (e.mask.compare(entry.mask, Qt::CaseInsensitive) == 0)
                entry.types |= e.types;
        }
        if (m_ignores.add(entry))
            ++changed;
    }
    if (changed > 0)
        emit ignoresChanged();
    return changed;
}

// /ignore [nick|mask [type...]]
void IrcSession::ignoreCommand(Buffer *buffer, const QString &args)
{
    if (args.trimmed().isEmpty()) {
        if (m_ignores.isEmpty()) {
            info(buffer, tr("Nobody is ignored on %1.").arg(name()));
            return;
        }
        info(buffer, tr("Ignored on %1:").arg(name()));
        for (const IgnoreList::Entry &e : m_ignores.entries())
            info(buffer, QStringLiteral("  %1 (%2)").arg(e.mask, IgnoreList::describe(e.types)));
        return;
    }

    IgnoreList::Entry entry;
    QStringList unknown;
    IgnoreList::parse(args, &entry, &unknown);
    if (!unknown.isEmpty()) {
        error(buffer, tr("Unknown type: %1. What can be ignored: %2 (all of it if none is given).")
                          .arg(unknown.join(u' '), IgnoreList::typeNames().join(u' ')));
        return;
    }
    if (!m_ignores.add(entry)) {
        info(buffer, tr("%1 is already ignored (%2).").arg(entry.mask, IgnoreList::describe(entry.types)));
        return;
    }
    info(buffer, tr("Ignoring %1 (%2) on %3. /unignore %1 to stop.")
                     .arg(entry.mask, IgnoreList::describe(entry.types), name()));
    emit ignoresChanged();
}

// /unignore nick|mask
void IrcSession::unignoreCommand(Buffer *buffer, const QString &args)
{
    const QString what = args.trimmed().section(u' ', 0, 0);
    if (what.isEmpty()) {
        error(buffer, tr("Usage: %1").arg(tr("/unignore nick|mask")));
        return;
    }
    QStringList removed;
    if (m_ignores.remove(what))
        removed << IgnoreList::normalizedMask(what);
    else if (!what.contains(u'!') && !what.contains(u'@'))
        removed = m_ignores.removeMatching(addressOf(what)); // a nick: whatever ignores them
    if (removed.isEmpty()) {
        info(buffer, tr("%1 is not ignored.").arg(what));
        return;
    }
    info(buffer, tr("No longer ignoring %1.").arg(removed.join(QStringLiteral(", "))));
    emit ignoresChanged();
}

void IrcSession::replyCtcp(const QString &nick, const QString &command, const QString &arg)
{
    QString reply;
    if (command == QLatin1String("VERSION"))
        reply = QStringLiteral("adIRC %1 (Qt %2, %3)")
                    .arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion()), QSysInfo::prettyProductName());
    else if (command == QLatin1String("PING"))
        reply = arg;
    else if (command == QLatin1String("TIME"))
        reply = QDateTime::currentDateTime().toString(Qt::RFC2822Date);
    else if (command == QLatin1String("CLIENTINFO"))
        reply = QStringLiteral("ACTION CLIENTINFO PING TIME VERSION");
    else
        return;

    const QString payload = kCtcp + command + (reply.isEmpty() ? QString() : u' ' + reply) + kCtcp;
    m_conn->send(IrcMessage::make(QStringLiteral("NOTICE"), {nick, payload}));
}

// ---------------------------------------------------------------------------
// Outgoing
// ---------------------------------------------------------------------------

void IrcSession::sendInput(Buffer *buffer, const QString &text)
{
    const QPointer<Buffer> outer = m_inputIn;
    m_inputIn = buffer;
    const auto restore = qScopeGuard([this, outer] { m_inputIn = outer; });
    // Each command runs; the lines of text between them go as one message
    // where the server takes messages of several lines, otherwise one
    // message each (a long one in several), without the blank ones
    for (const InputPart &part : inputParts(text)) {
        if (part.command) {
            processLine(buffer, part.lines.first());
        } else if (!sendMultiline(buffer, part.lines)) {
            for (const QString &l : part.lines) {
                if (!isBlank(l))
                    sayText(buffer, l);
            }
        }
    }
}

IrcSession::Outgoing IrcSession::outgoing(Buffer *buffer, const QString &text) const
{
    Outgoing out;
    if (!buffer || (!buffer->isDirectChat() && (buffer->type() == Buffer::Server || !isConnected())))
        return out;
    const int bytes = textBytes(buffer->name(), false);
    int maxBytes = 0;
    int maxLines = 0;
    const bool multiline = !buffer->isDirectChat() && multilineLimits(bytes, &maxBytes, &maxLines);
    for (const InputPart &part : inputParts(text)) {
        if (part.command)
            continue;
        int chunks = 0;
        for (const QString &l : part.lines) {
            if (isBlank(l))
                continue;
            ++out.lines;
            chunks += buffer->isDirectChat() ? 1 : int(splitUtf8(l, bytes).size());
        }
        out.messages += multiline && chunks > 1 ? int(multilineMessages(part.lines, bytes, maxBytes, maxLines).size())
                                                : chunks;
    }
    return out;
}

bool IrcSession::multilineLimits(int lineBytes, int *maxBytes, int *maxLines) const
{
    if (!m_conn->hasCap(kMultilineBatch) || !m_conn->hasCap(QStringLiteral("batch")))
        return false;
    // max-bytes=4096,max-lines=100: max-bytes is required, max-lines not
    int bytes = 0;
    int lines = 0;
    for (const QString &item : m_conn->capValue(kMultilineBatch).split(u',', Qt::SkipEmptyParts)) {
        const QString key = item.section(u'=', 0, 0);
        if (key == QLatin1String("max-bytes"))
            bytes = item.section(u'=', 1).toInt();
        else if (key == QLatin1String("max-lines"))
            lines = qMax(0, item.section(u'=', 1).toInt());
    }
    // Room for a whole line of a batch, and for two of them
    if (bytes < lineBytes || lines == 1)
        return false;
    *maxBytes = bytes;
    *maxLines = lines;
    return true;
}

QList<QList<IrcSession::MultilinePart>> IrcSession::multilineMessages(const QStringList &lines, int lineBytes,
                                                                        int maxBytes, int maxLines)
{
    QList<QList<MultilinePart>> messages;
    QList<MultilinePart> current;
    int bytes = 0; // of the text of `current`, a byte for each line break
    const auto close = [&] {
        while (!current.isEmpty() && current.last().text.isEmpty())
            current.removeLast();
        if (!current.isEmpty())
            messages << current;
        current.clear();
        bytes = 0;
    };
    for (const QString &line : lines) {
        const bool blank = isBlank(line);
        if (blank && current.isEmpty())
            continue; // a message does not start with one
        const QStringList chunks = blank ? QStringList{QString()} : splitUtf8(line, lineBytes, true);
        for (qsizetype i = 0; i < chunks.size(); ++i) {
            MultilinePart part{chunks.at(i), i > 0};
            const int size = int(part.text.toUtf8().size());
            const int added = size + (part.concat ? 0 : 1);
            if (!current.isEmpty() && ((maxLines > 0 && current.size() >= maxLines) || bytes + added > maxBytes)) {
                // The next message, which a blank line does not start: this
                // line, or what is left of it, on a line of its own
                close();
                if (blank)
                    break;
                part.concat = false;
            }
            bytes += current.isEmpty() ? size : size + (part.concat ? 0 : 1);
            current << part;
        }
    }
    close();
    return messages;
}

bool IrcSession::sendMultiline(Buffer *buffer, const QStringList &lines)
{
    if (buffer->isDirectChat() || buffer->type() == Buffer::Server || !isConnected())
        return false;
    const QString target = buffer->name();
    const int bytes = textBytes(target, false);
    int maxBytes = 0;
    int maxLines = 0;
    if (!multilineLimits(bytes, &maxBytes, &maxLines))
        return false;
    const QList<QList<MultilinePart>> messages = multilineMessages(lines, bytes, maxBytes, maxLines);
    // A line alone goes as usual
    if (messages.isEmpty() || (messages.size() == 1 && messages.first().size() == 1))
        return false;

    QString replyTo = buffer->takeReply();
    if (!canReply())
        replyTo.clear();
    const bool echo = m_conn->hasCap(QStringLiteral("echo-message"));
    for (const QList<MultilinePart> &message : messages) {
        const QString replied = std::exchange(replyTo, QString());
        if (message.size() == 1) {
            sendText(target, message.first().text, false, replied);
            continue;
        }
        noteMessageSent(target);
        noteLoginSent(target, message.first().text);
        const QString reference = QStringLiteral("multiline") + QString::number(++m_multilineSent);
        IrcMessage open = IrcMessage::make(QStringLiteral("BATCH"), {u'+' + reference, kMultilineBatch, target});
        if (!replied.isEmpty()) {
            // On the batch: a line of it carries none
            open.tags.insert(QStringLiteral("+reply"), replied);
            open.tags.insert(QStringLiteral("+draft/reply"), replied);
        }
        m_conn->send(open);
        QString text;
        for (const MultilinePart &part : message) {
            IrcMessage m = IrcMessage::make(QStringLiteral("PRIVMSG"), {target, part.text});
            m.tags.insert(QStringLiteral("batch"), reference);
            if (part.concat)
                m.tags.insert(kMultilineConcat, QString());
            m_conn->send(m);
            if (!text.isEmpty() && !part.concat)
                text += u'\n';
            text += part.text;
        }
        m_conn->send(IrcMessage::make(QStringLiteral("BATCH"), {u'-' + reference}));
        if (echo)
            continue; // the server sends it back to us, in a batch
        Buffer *b = isChannel(target) ? findBuffer(target) : ensureBuffer(conversationOf(target), Buffer::Query);
        if (!b)
            continue;
        MessageLine l = line(MessageModel::Message, encoding().writable(text), m_conn->nick());
        l.self = true;
        l.replyTo = replied;
        l.persist = !isSensitive(text);
        b->addMessage(l);
    }
    return true;
}

void IrcSession::processLine(Buffer *buffer, const QString &text)
{
    if (text.startsWith(u'/') && !text.startsWith(QLatin1String("//"))) {
        const QString command = text.section(u' ', 0, 0).mid(1).toLower();
        const QString args = text.section(u' ', 1);
        processCommand(buffer, command, args);
        return;
    }
    sayText(buffer, text.startsWith(QLatin1String("//")) ? text.mid(1) : text);
}

void IrcSession::sayText(Buffer *buffer, const QString &message)
{
    if (buffer->isDirectChat()) {
        emit directInput(buffer, message, false);
        return;
    }
    if (buffer->type() == Buffer::Server) {
        error(buffer, tr("This is the server console: use /quote to send raw commands, or /join a channel."));
        return;
    }
    if (!isConnected()) {
        error(buffer, tr("Not connected."));
        return;
    }
    const QString replyTo = buffer->takeReply();
    sendText(buffer->name(), message, false, canReply() ? replyTo : QString());
}

void IrcSession::sendText(const QString &target, const QString &text, bool action, const QString &replyTo)
{
    noteMessageSent(target);
    if (!action)
        noteLoginSent(target, text);
    const int maxBytes = textBytes(target, action);
    const bool echo = m_conn->hasCap(QStringLiteral("echo-message"));

    QString answered = replyTo; // by the first part
    for (const QString &chunk : splitUtf8(text, maxBytes)) {
        const QString payload = action ? kCtcp + QStringLiteral("ACTION ") + chunk + kCtcp : chunk;
        IrcMessage m = IrcMessage::make(QStringLiteral("PRIVMSG"), {target, payload});
        if (!answered.isEmpty()) {
            // Both names: +draft/reply for the clients of before
            m.tags.insert(QStringLiteral("+reply"), answered);
            m.tags.insert(QStringLiteral("+draft/reply"), answered);
        }
        m_conn->send(m);
        const QString replied = std::exchange(answered, QString());
        if (echo)
            continue; // the server sends it back to us
        Buffer *b = isChannel(target) ? findBuffer(target) : ensureBuffer(conversationOf(target), Buffer::Query);
        if (!b)
            continue;
        MessageLine l = line(action ? MessageModel::Action : MessageModel::Message, encoding().writable(chunk),
                             m_conn->nick());
        l.self = true;
        l.replyTo = replied;
        l.persist = !isSensitive(chunk);
        b->addMessage(l);
    }
}

namespace {

// One channel or one nick (not "a,b", nor a direct chat "=nick")
bool isOneTarget(const QString &target)
{
    static const QRegularExpression invalid(QStringLiteral("[\\s,:\\x00]"));
    return !target.isEmpty() && !target.startsWith(u'=') && !target.contains(invalid);
}

QStringList textLines(const QString &text)
{
    static const QRegularExpression newlines(QStringLiteral("[\r\n]+"));
    return text.split(newlines, Qt::SkipEmptyParts);
}

} // namespace

bool IrcSession::say(const QString &target, const QString &text, bool action)
{
    const QStringList lines = textLines(text);
    if (!isConnected() || !isOneTarget(target) || lines.isEmpty())
        return false;
    for (const QString &l : lines)
        sendText(target, l, action);
    return true;
}

bool IrcSession::sendNotice(const QString &target, const QString &text)
{
    const QStringList lines = textLines(text);
    if (!isConnected() || !isOneTarget(target) || lines.isEmpty())
        return false;
    // Shown where the conversation with them is, as /notice shows it
    Buffer *b = findBuffer(isChannel(target) ? target : conversationOf(target));
    if (!b)
        b = m_server;
    const int maxBytes = qMax(100, 400 - int(target.toUtf8().size()));
    const bool echo = m_conn->hasCap(QStringLiteral("echo-message"));
    for (const QString &l : lines) {
        for (const QString &chunk : splitUtf8(l, maxBytes)) {
            m_conn->send(IrcMessage::make(QStringLiteral("NOTICE"), {target, chunk}));
            if (echo)
                continue;
            MessageLine shown =
                line(MessageModel::Notice, tr("→ %1: %2").arg(target, encoding().writable(chunk)), m_conn->nick());
            shown.self = true;
            b->addMessage(shown);
        }
    }
    return true;
}

QStringList IrcSession::commandNames()
{
    // As processCommand reads them
    return {
        QStringLiteral("join"),     QStringLiteral("j"),          QStringLiteral("part"),
        QStringLiteral("leave"),    QStringLiteral("msg"),        QStringLiteral("query"),
        QStringLiteral("q"),        QStringLiteral("me"),         QStringLiteral("notice"),
        QStringLiteral("nick"),     QStringLiteral("quit"),       QStringLiteral("disconnect"),
        QStringLiteral("connect"),  QStringLiteral("reconnect"),  QStringLiteral("server"),
        QStringLiteral("topic"),    QStringLiteral("whois"),      QStringLiteral("wi"),
        QStringLiteral("away"),     QStringLiteral("back"),       QStringLiteral("mode"),
        QStringLiteral("op"),       QStringLiteral("deop"),       QStringLiteral("voice"),
        QStringLiteral("devoice"),  QStringLiteral("kick"),       QStringLiteral("invite"),
        QStringLiteral("names"),    QStringLiteral("ctcp"),       QStringLiteral("list"),
        QStringLiteral("dcc"),      QStringLiteral("raw"),        QStringLiteral("quote"),
        QStringLiteral("close"),    QStringLiteral("clear"),      QStringLiteral("ignore"),
        QStringLiteral("unignore"), QStringLiteral("notify"),     QStringLiteral("unnotify"),
        QStringLiteral("friends"),  QStringLiteral("channel"),    QStringLiteral("help"),
        QStringLiteral("alias"),    QStringLiteral("unalias"),    QStringLiteral("say"),
    };
}

void IrcSession::processCommand(Buffer *buffer, const QString &command, const QString &args)
{
    const QStringList argv = args.split(u' ', Qt::SkipEmptyParts);
    const QString current = buffer->type() == Buffer::Server ? QString() : buffer->name();
    const QString currentChannel = buffer->type() == Buffer::Channel ? buffer->name() : QString();
    auto send = [this](const QString &cmd, const QStringList &params) {
        m_conn->send(IrcMessage::make(cmd, params));
    };
    auto requireConnection = [&] {
        if (isConnected())
            return true;
        error(buffer, tr("Not connected."));
        return false;
    };
    auto usage = [&](const QString &text) { error(buffer, tr("Usage: %1").arg(text)); };

    if (command == QLatin1String("join") || command == QLatin1String("j")) {
        if (argv.isEmpty())
            return usage(tr("/join #channel [key]"));
        if (!requireConnection())
            return;
        QStringList channels = argv.at(0).split(u',', Qt::SkipEmptyParts);
        for (QString &c : channels) {
            if (!isChannel(c))
                c.prepend(u'#');
            m_focusOnJoin << c.toLower();
            if (Buffer *existing = findBuffer(c); existing && existing->isActive())
                emit bufferActivated(existing);
        }
        QStringList params{channels.join(u',')};
        if (argv.size() > 1)
            params << argv.at(1);
        send(QStringLiteral("JOIN"), params);
    } else if (command == QLatin1String("part") || command == QLatin1String("leave")) {
        QString channel = currentChannel;
        QString reason = args;
        if (!argv.isEmpty() && isChannel(argv.at(0))) {
            channel = argv.at(0);
            reason = args.section(u' ', 1);
        }
        if (channel.isEmpty())
            return usage(tr("/part [#channel] [reason]"));
        QStringList params{channel};
        if (!reason.isEmpty())
            params << reason;
        send(QStringLiteral("PART"), params);
    } else if (command == QLatin1String("msg")) {
        if (argv.size() < 2)
            return usage(tr("/msg <target> <message>"));
        // =nick: the direct chat with them
        if (argv.at(0).startsWith(u'=')) {
            Buffer *chat = findBuffer(argv.at(0));
            if (!chat)
                return error(buffer, tr("There is no direct chat with %1: /dcc chat %1 offers one.").arg(argv.at(0).mid(1)));
            emit directInput(chat, args.section(u' ', 1), false);
            return;
        }
        if (requireConnection())
            sendText(argv.at(0), args.section(u' ', 1), false);
    } else if (command == QLatin1String("query") || command == QLatin1String("q")) {
        if (argv.isEmpty())
            return usage(tr("/query <nick> [message]"));
        Buffer *q = ensureBuffer(argv.at(0), Buffer::Query);
        emit bufferActivated(q);
        if (argv.size() > 1 && requireConnection())
            sendText(argv.at(0), args.section(u' ', 1), false);
    } else if (command == QLatin1String("me")) {
        if (buffer->isDirectChat()) {
            emit directInput(buffer, args, true);
            return;
        }
        if (current.isEmpty())
            return error(buffer, tr("/me only works in a channel or a query."));
        if (requireConnection()) {
            const QString replyTo = buffer->takeReply();
            sendText(current, args, true, canReply() ? replyTo : QString());
        }
    } else if (command == QLatin1String("notice")) {
        if (argv.size() < 2)
            return usage(tr("/notice <target> <message>"));
        if (!requireConnection())
            return;
        send(QStringLiteral("NOTICE"), {argv.at(0), args.section(u' ', 1)});
        if (!m_conn->hasCap(QStringLiteral("echo-message"))) {
            MessageLine l = line(MessageModel::Notice, tr("→ %1: %2").arg(argv.at(0), args.section(u' ', 1)), m_conn->nick());
            l.self = true;
            buffer->addMessage(l);
        }
    } else if (command == QLatin1String("nick")) {
        if (argv.isEmpty())
            return usage(tr("/nick <newnick>"));
        if (m_conn->state() != IrcConnection::Disconnected) {
            m_nickAsked = argv.at(0);
            m_nickAskedIn = buffer;
            m_conn->changeNick(argv.at(0));
        } else {
            IrcConnection::Settings s = m_conn->settings();
            s.nick = argv.at(0);
            m_conn->setSettings(s);
            // Asked even when the settings had it (another one taken since)
            m_conn->changeNick(argv.at(0));
            notifyNick();
            info(buffer, tr("Nickname will be %1 on next connection.").arg(argv.at(0)));
        }
    } else if (command == QLatin1String("quit") || command == QLatin1String("disconnect")) {
        m_conn->close(args);
    } else if (command == QLatin1String("connect") || command == QLatin1String("reconnect")
               || command == QLatin1String("server")) {
        m_conn->reconnect();
    } else if (command == QLatin1String("topic")) {
        QString channel = currentChannel;
        QString topic = args;
        if (!argv.isEmpty() && isChannel(argv.at(0))) {
            channel = argv.at(0);
            topic = args.section(u' ', 1);
        }
        if (channel.isEmpty())
            return usage(tr("/topic [#channel] [new topic]"));
        send(QStringLiteral("TOPIC"), topic.isEmpty() ? QStringList{channel} : QStringList{channel, topic});
    } else if (command == QLatin1String("whois") || command == QLatin1String("wi")) {
        if (argv.isEmpty() && buffer->type() != Buffer::Query)
            return usage(tr("/whois <nick>"));
        if (requireConnection())
            whois(argv.isEmpty() ? buffer->name() : argv.at(0));
    } else if (command == QLatin1String("away")) {
        // The user's own: told again on each connection, until /back;
        // without a message, the preferences' one (an AWAY without one
        // would tell the server that they are back)
        if (args.trimmed().isEmpty())
            m_userAway = m_defaultAwayText.isEmpty() ? tr("Away") : m_defaultAwayText;
        else
            m_userAway = args;
        m_autoAwaySent = false;
        sendAway(m_userAway, false);
    } else if (command == QLatin1String("back")) {
        m_userAway.clear();
        m_autoAwaySent = false;
        sendAway(QString(), false);
    } else if (command == QLatin1String("mode")) {
        if (argv.isEmpty())
            return usage(tr("/mode [target] <modes> [params]"));
        QStringList params = argv;
        if ((argv.at(0).startsWith(u'+') || argv.at(0).startsWith(u'-')) && !current.isEmpty())
            params.prepend(current);
        send(QStringLiteral("MODE"), params);
    } else if (command == QLatin1String("op") || command == QLatin1String("deop") || command == QLatin1String("voice")
               || command == QLatin1String("devoice")) {
        if (currentChannel.isEmpty() || argv.isEmpty())
            return usage(tr("/%1 <nick> [nick...] (in a channel)").arg(command));
        const QString flag = (command.startsWith(QLatin1String("de")) ? QStringLiteral("-") : QStringLiteral("+"))
                             + (command.endsWith(QLatin1String("op")) ? QStringLiteral("o") : QStringLiteral("v"));
        for (const QString &n : argv)
            send(QStringLiteral("MODE"), {currentChannel, flag, n});
    } else if (command == QLatin1String("kick")) {
        if (currentChannel.isEmpty() || argv.isEmpty())
            return usage(tr("/kick <nick> [reason] (in a channel)"));
        QStringList params{currentChannel, argv.at(0)};
        if (argv.size() > 1)
            params << args.section(u' ', 1);
        send(QStringLiteral("KICK"), params);
    } else if (command == QLatin1String("invite")) {
        if (argv.isEmpty())
            return usage(tr("/invite <nick> [#channel]"));
        const QString channel = argv.size() > 1 ? argv.at(1) : currentChannel;
        if (channel.isEmpty())
            return usage(tr("/invite <nick> [#channel]"));
        send(QStringLiteral("INVITE"), {argv.at(0), channel});
    } else if (command == QLatin1String("names")) {
        const QString channel = argv.isEmpty() ? currentChannel : argv.at(0);
        if (!channel.isEmpty())
            send(QStringLiteral("NAMES"), {channel});
    } else if (command == QLatin1String("ctcp")) {
        if (argv.size() < 2)
            return usage(tr("/ctcp <target> <command> [args]"));
        const QString rest = args.section(u' ', 1);
        send(QStringLiteral("PRIVMSG"), {argv.at(0), kCtcp + rest.section(u' ', 0, 0).toUpper()
                                                         + (rest.contains(u' ') ? u' ' + rest.section(u' ', 1) : QString())
                                                         + kCtcp});
    } else if (command == QLatin1String("list")) {
        if (!requireConnection())
            return;
        requestChannelList(args);
        emit channelListRequested();
    } else if (command == QLatin1String("dcc")) {
        const QString what = argv.value(0).toLower();
        // In a conversation, the nick can go without saying
        QString nick = argv.value(1);
        if (nick.isEmpty() && buffer->type() == Buffer::Query)
            nick = buffer->isDirectChat() ? buffer->name().mid(1) : buffer->name();
        if (what.isEmpty() || what == QLatin1String("list")) {
            emit transfersRequested();
        } else if (what == QLatin1String("send")) {
            if (nick.isEmpty())
                return usage(tr("/dcc send <nick> [file]"));
            if (!requireConnection())
                return;
            QString path = args.section(u' ', 2, -1, QString::SectionSkipEmpty).trimmed();
            if (path.size() > 1 && path.startsWith(u'"') && path.endsWith(u'"'))
                path = path.mid(1, path.size() - 2);
            emit dccSendRequested(nick, path);
        } else if (what == QLatin1String("chat")) {
            if (nick.isEmpty())
                return usage(tr("/dcc chat <nick>"));
            if (requireConnection())
                emit dccChatRequested(nick);
        } else {
            usage(tr("/dcc [send <nick> [file] | chat <nick>]"));
        }
    } else if (command == QLatin1String("raw") || command == QLatin1String("quote")) {
        if (requireConnection())
            m_conn->sendRaw(args);
    } else if (command == QLatin1String("close")) {
        if (buffer == m_server)
            return error(buffer, tr("The server console cannot be closed: use Server ▸ Remove this server."));
        emit closeRequested(buffer);
    } else if (command == QLatin1String("clear")) {
        buffer->messages()->clear();
    } else if (command == QLatin1String("ignore")) {
        ignoreCommand(buffer, args);
    } else if (command == QLatin1String("unignore")) {
        unignoreCommand(buffer, args);
    } else if (command == QLatin1String("notify")) {
        notifyCommand(buffer, args, false);
    } else if (command == QLatin1String("unnotify")) {
        notifyCommand(buffer, args, true);
    } else if (command == QLatin1String("friends")) {
        emit friendsRequested();
    } else if (command == QLatin1String("channel")) {
        Buffer *channel = argv.isEmpty() ? buffer : findBuffer(argv.at(0));
        if (!channel || channel->type() != Buffer::Channel)
            return usage(tr("/channel [#channel] (a channel open here)"));
        emit channelSettingsRequested(channel);
    } else if (command == QLatin1String("help")) {
        info(buffer, tr("Commands: /join /part /msg /query /me /notice /nick /topic /channel /whois /away /back /mode "
                        "/op /deop /voice /devoice /kick /invite /names /ctcp /dcc /quote /list /motd /who /ignore "
                        "/unignore /notify /unnotify /friends /scripts /say /alias /unalias /close /clear /reconnect /quit"));
        if (const QStringList names = m_scriptCommandNames ? m_scriptCommandNames() : QStringList(); !names.isEmpty())
            info(buffer, tr("Commands of the scripts: %1").arg(u'/' + names.join(QStringLiteral(" /"))));
        info(buffer, tr("Shortcuts: Ctrl+K quick switcher · Alt+↑/↓ previous/next buffer · Alt+A next unread · "
                        "Ctrl+F search this buffer · Ctrl+Shift+F search all logs · Ctrl+J join a channel · Ctrl+L channel list · "
                        "Ctrl+T transfers · Ctrl+Shift+M mentions · Ctrl+Shift+L links · Ctrl+, servers and channels · Ctrl+P preferences · "
                        "Ctrl+N new server · Ctrl+W close buffer · F6 next part of the window · "
                        "Tab nick completion"));
        info(buffer, tr("While typing: / lists the commands, then their arguments · @ the members · :name the emoji "
                        "(e.g. :smile) · ↑/↓ choose · Tab or Enter complete · Esc close"));
        info(buffer, tr("Formatting: Ctrl+B bold · Ctrl+I italic · Ctrl+U underline · Ctrl+R reverse · Ctrl+O plain · "
                        "Ctrl+Shift+K colors · Shift+Enter another line"));
    } else if (command == QLatin1String("say")) {
        // The text as a message of the conversation, even with a / before it
        if (args.isEmpty())
            return usage(tr("/say text"));
        sayText(buffer, args);
    } else if (command == QLatin1String("alias")) {
        if (!m_aliases)
            return;
        const QString name = argv.value(0).startsWith(u'/') ? argv.value(0).mid(1) : argv.value(0);
        const QString expansion = args.section(u' ', 1).trimmed();
        if (name.isEmpty()) {
            if (m_aliases->list().isEmpty())
                info(buffer, tr("No personal commands. /alias name command: one, e.g. /alias hi say Hello $1!"));
            for (const Aliases::Alias &a : m_aliases->list())
                info(buffer, u'/' + a.name + QStringLiteral(" = ") + a.expansion);
        } else if (expansion.isEmpty()) {
            if (const auto e = m_aliases->expansionOf(name))
                info(buffer, u'/' + name.toLower() + QStringLiteral(" = ") + *e);
            else
                error(buffer, tr("No personal command /%1.").arg(name));
        } else if (commandNames().contains(name.toLower())) {
            error(buffer, tr("/%1 is a command of adIRC: choose another name.").arg(name));
        } else if (!m_aliases->set(name, expansion)) {
            usage(tr("/alias name command (letters, digits, - and _ in the name)"));
        } else {
            info(buffer, tr("/%1 runs %2").arg(name.toLower(), expansion));
        }
    } else if (command == QLatin1String("unalias")) {
        if (argv.isEmpty())
            return usage(tr("/unalias name"));
        const QString name = argv.at(0).startsWith(u'/') ? argv.at(0).mid(1) : argv.at(0);
        if (m_aliases && m_aliases->remove(name))
            info(buffer, tr("/%1 removed.").arg(name.toLower()));
        else
            error(buffer, tr("No personal command /%1.").arg(name));
    } else if (runAlias(buffer, command, args)) {
        // A personal command (/alias)
    } else if (m_runScriptCommand && m_runScriptCommand(buffer, command, args)) {
        // A command of the scripts (ScriptManager), connected or not
    } else {
        // Unknown command: send it as-is (e.g. /list, /motd, /who, services aliases...)
        if (requireConnection())
            m_conn->sendRaw(command.toUpper() + (args.isEmpty() ? QString() : u' ' + args));
    }
}
