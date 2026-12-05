// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcontroller.h"

#include "dccmanager.h"
#include "ircsession.h"
#include "logsearch.h"
#include "messagelog.h"
#include "notifier.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>

namespace {

QStringList toStringList(const QVariant &value, const QRegularExpression &separator)
{
    QStringList raw;
    if (value.typeId() == QMetaType::QStringList) {
        raw = value.toStringList();
    } else if (value.typeId() == QMetaType::QVariantList) {
        for (const QVariant &v : value.toList())
            raw << v.toString();
    } else {
        raw = value.toString().split(separator, Qt::SkipEmptyParts);
    }
    QStringList out;
    for (const QString &s : std::as_const(raw)) {
        const QString item = s.trimmed();
        if (!item.isEmpty())
            out << item;
    }
    return out;
}

ServerConfig configFromMap(const QVariantMap &c)
{
    static const QRegularExpression listSeparator(QStringLiteral("[,\\s]+"));
    static const QRegularExpression lineSeparator(QStringLiteral("[\\r\\n]+"));

    ServerConfig config;
    IrcConnection::Settings &s = config.connection;
    s.host = c.value(QStringLiteral("host")).toString().trimmed();
    s.port = quint16(c.value(QStringLiteral("port"), 6697).toUInt());
    s.tls = c.value(QStringLiteral("tls"), true).toBool();
    s.nick = c.value(QStringLiteral("nick")).toString().trimmed();
    s.user = c.value(QStringLiteral("user")).toString().trimmed();
    s.realName = c.value(QStringLiteral("realName")).toString();
    s.password = c.value(QStringLiteral("password")).toString();
    s.saslUser = c.value(QStringLiteral("saslUser")).toString().trimmed();
    s.saslPassword = c.value(QStringLiteral("saslPassword")).toString();
    for (QString channel : toStringList(c.value(QStringLiteral("channels")), listSeparator)) {
        if (!channel.startsWith(u'#') && !channel.startsWith(u'&'))
            channel.prepend(u'#');
        if (!s.autojoin.contains(channel, Qt::CaseInsensitive))
            s.autojoin << channel;
    }
    if (s.port == 0)
        s.port = s.tls ? 6697 : 6667;

    config.name = c.value(QStringLiteral("name")).toString().trimmed();
    config.commands = toStringList(c.value(QStringLiteral("commands")), lineSeparator);
    config.ignores = toStringList(c.value(QStringLiteral("ignores")), lineSeparator);
    config.logKey = c.value(QStringLiteral("logKey")).toString().trimmed();
    if (config.logKey.isEmpty())
        config.logKey = s.host.toLower();
    config.autoConnect = c.value(QStringLiteral("autoConnect"), true).toBool();
    config.collapsed = c.value(QStringLiteral("collapsed"), false).toBool();
    return config;
}

// The profile folder (see main.cpp): the settings and the logs
QString dataDirectory()
{
    const QString profile = qApp->property("adircProfile").toString();
    return profile.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : profile;
}

QString settingsFile()
{
    return QDir(dataDirectory()).filePath(QStringLiteral("adIRC.ini"));
}

} // namespace

ClientController::ClientController(QObject *parent)
    : QObject(parent)
    , m_buffers(new BufferListModel(this))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1500);
    connect(&m_saveTimer, &QTimer::timeout, this, &ClientController::saveSettings);

    // Before the sessions: they load their history from it
    if (QSettings(settingsFile(), QSettings::IniFormat).value(QStringLiteral("logging/enabled"), true).toBool()) {
        const QString dir = dataDirectory();
        QDir().mkpath(dir);
        m_log = new MessageLog(QDir(dir).filePath(QStringLiteral("logs.sqlite")), this);
    }
    m_logSearch = new LogSearch(m_log, this);
    m_logSearch->setNetworkNamer([this](const QString &key) {
        const IrcSession *s = sessionForLogKey(key);
        return s ? s->name() : QString();
    });
    connect(m_logSearch, &LogSearch::openRequested, this, &ClientController::openLogBuffer);
    m_notifier = new Notifier(settingsFile(), this);
    m_dcc = new DccManager(settingsFile(), this);
    connect(m_dcc, &DccManager::bufferRequested, this, &ClientController::setCurrentBuffer);
    // Offers are for the user, like private messages
    connect(m_dcc, &DccManager::offerReceived, this, [this](DccTransfer *t, Buffer *b) {
        const QString text = t->isChat() ? tr("offers to chat with you directly")
                                         : t->size() >= 0 ? tr("offers to send you %1 (%2)").arg(t->fileName(), Dcc::formatSize(t->size()))
                                                          : tr("offers to send you %1").arg(t->fileName());
        m_notifier->notifyEvent(b, t->nick(), text, QGuiApplication::applicationState() == Qt::ApplicationActive);
    });

    loadSettings();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &ClientController::shutdown);
    // Asked to quit, Qt closes the windows before it quits
    qApp->installEventFilter(this);

    // Away from the window: what arrives in the current buffer comes after
    // the "new messages" line
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (!m_current)
            return;
        if (state == Qt::ApplicationActive)
            m_current->messages()->disarmMarker();
        else
            m_current->messages()->armMarker();
    });
}

ClientController::~ClientController()
{
    shutdown();
}

bool ClientController::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && event->type() == QEvent::Quit && !m_quitting) {
        m_quitting = true;
        emit quittingChanged();
    }
    return QObject::eventFilter(watched, event);
}

QString ClientController::logPath() const
{
    return m_log ? QDir::toNativeSeparators(m_log->path()) : QString();
}

bool ClientController::loggingEnabled() const
{
    return QSettings(settingsFile(), QSettings::IniFormat).value(QStringLiteral("logging/enabled"), true).toBool();
}

void ClientController::setLoggingEnabled(bool enabled)
{
    if (enabled == loggingEnabled())
        return;
    QSettings(settingsFile(), QSettings::IniFormat).setValue(QStringLiteral("logging/enabled"), enabled);
    emit loggingEnabledChanged();
}

void ClientController::openProfileFolder() const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(dataDirectory()));
}

QString ClientController::profilePath() const
{
    return QDir::toNativeSeparators(dataDirectory());
}

QUrl ClientController::settingsUrl() const
{
    return QUrl::fromLocalFile(settingsFile());
}

QString ClientController::version() const
{
    return QCoreApplication::applicationVersion();
}

QString ClientController::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

void ClientController::setCurrentBuffer(Buffer *buffer)
{
    if (m_current == buffer)
        return;
    if (m_current)
        m_current->setCurrent(false);
    m_current = buffer;
    if (m_current) {
        m_current->setCurrent(true);
        // A buffer of a folded server becomes visible when it is selected
        if (m_current->type() != Buffer::Server)
            m_current->session()->setCollapsed(false);
    }
    updateSearchTarget();
    emit currentBufferChanged();
}

void ClientController::updateSearchTarget()
{
    if (!m_current) {
        m_logSearch->setTarget({}, {}, {}, {});
        return;
    }
    const IrcSession *s = m_current->session();
    m_logSearch->setTarget(s->logKey(), IrcSession::logName(m_current), m_current->name(), s->name());
}

IrcSession *ClientController::addServer(const QVariantMap &map)
{
    ServerConfig config = configFromMap(map);
    // Two accounts on one network keep separate logs
    const QString key = config.logKey;
    for (int n = 2; sessionForLogKey(config.logKey); ++n)
        config.logKey = key + u'#' + QString::number(n);

    IrcSession *s = createSession(config);
    if (!s)
        return nullptr;
    setCurrentBuffer(s->serverBuffer());
    saveSettings();
    return s;
}

QVariantMap ClientController::defaults() const
{
    QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    user.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9_\\-\\[\\]\\\\`^{}|]")));
    if (user.isEmpty() || user.at(0).isDigit())
        user = QStringLiteral("adirc_user");
    return {
        {QStringLiteral("nick"), user.left(16)},
        {QStringLiteral("realName"), QStringLiteral("adIRC user")},
    };
}

QVariantMap ClientController::serverConfig(IrcSession *session) const
{
    if (!session)
        return {};
    const ServerConfig c = session->config();
    const IrcConnection::Settings &s = c.connection;
    return {
        {QStringLiteral("name"), c.name},
        {QStringLiteral("host"), s.host},
        {QStringLiteral("port"), s.port},
        {QStringLiteral("tls"), s.tls},
        {QStringLiteral("nick"), s.nick},
        {QStringLiteral("user"), s.user},
        {QStringLiteral("realName"), s.realName},
        {QStringLiteral("password"), s.password},
        {QStringLiteral("saslUser"), s.saslUser},
        {QStringLiteral("saslPassword"), s.saslPassword},
        {QStringLiteral("channels"), s.autojoin},
        {QStringLiteral("commands"), c.commands},
        {QStringLiteral("ignores"), c.ignores},
        {QStringLiteral("autoConnect"), c.autoConnect},
    };
}

bool ClientController::updateServer(IrcSession *session, const QVariantMap &map)
{
    if (!session || !m_sessions.contains(session))
        return false;
    ServerConfig config = configFromMap(map);
    if (config.connection.host.isEmpty() || config.connection.nick.isEmpty())
        return false;
    const ServerConfig current = session->config();
    if (!map.contains(QStringLiteral("ignores")))
        config.ignores = current.ignores;
    config.logKey = current.logKey;
    config.collapsed = current.collapsed;
    config.connection.autoReconnect = current.connection.autoReconnect;

    const bool reconnectNeeded = session->applyConfig(config);
    updateSearchTarget();
    saveSettings();
    return reconnectNeeded;
}

IrcSession *ClientController::createSession(const ServerConfig &config)
{
    if (config.connection.host.isEmpty() || config.connection.nick.isEmpty())
        return nullptr;

    auto *s = new IrcSession(config, m_log, this);
    m_sessions.append(s);
    m_buffers->addSession(s);

    connect(s, &IrcSession::bufferActivated, this, &ClientController::setCurrentBuffer);
    connect(s, &IrcSession::startupChannelJoined, this, [this, s](Buffer *b) {
        // Only when the user is still looking at this server's console
        if (m_current == s->serverBuffer())
            setCurrentBuffer(b);
    });
    connect(s, &IrcSession::closeRequested, this, &ClientController::closeBuffer);
    m_dcc->addSession(s);
    connect(s, &IrcSession::channelListRequested, this, [this, s] { emit channelListRequested(s); });
    connect(s, &IrcSession::bufferAboutToBeRemoved, this, [this, s](Buffer *b) {
        if (m_current == b)
            setCurrentBuffer(s->serverBuffer());
    });
    connect(s, &IrcSession::nameChanged, this, [this, s] {
        if (m_current && m_current->session() == s)
            updateSearchTarget();
    });
    connect(s, &IrcSession::channelsChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::collapsedChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::ignoresChanged, this, &ClientController::scheduleSave);
    // Mentions and private messages where the user is not looking
    connect(s, &IrcSession::messageAdded, this, [this](Buffer *b, const MessageLine &l) {
        m_notifier->notify(b, b->name(), b->type() == Buffer::Query, l, b == m_current,
                           QGuiApplication::applicationState() == Qt::ApplicationActive);
    });

    if (!m_current)
        setCurrentBuffer(s->serverBuffer());

    if (config.autoConnect)
        s->connection()->open();
    emit sessionsChanged();
    return s;
}

IrcSession *ClientController::sessionForLogKey(const QString &key) const
{
    for (IrcSession *s : m_sessions) {
        if (s->logKey() == key)
            return s;
    }
    return nullptr;
}

void ClientController::removeServer(IrcSession *session)
{
    if (!session || !m_sessions.contains(session))
        return;
    const bool wasCurrent = m_current && m_current->session() == session;
    session->connection()->close();
    m_dcc->removeSession(session);
    m_buffers->removeSession(session);
    m_sessions.removeAll(session);
    if (wasCurrent)
        setCurrentBuffer(m_buffers->bufferAt(0));
    session->deleteLater();
    emit sessionsChanged();
    saveSettings();
}

void ClientController::connectServer(IrcSession *session)
{
    if (session)
        session->connection()->open();
}

void ClientController::disconnectServer(IrcSession *session)
{
    if (session)
        session->connection()->close();
}

void ClientController::reconnectServer(IrcSession *session)
{
    if (session)
        session->connection()->reconnect();
}

void ClientController::setAllCollapsed(bool collapsed)
{
    for (IrcSession *s : std::as_const(m_sessions))
        s->setCollapsed(collapsed);
}

void ClientController::sendInput(const QString &text)
{
    if (m_current)
        m_current->session()->sendInput(m_current, text);
}

void ClientController::runCommand(Buffer *buffer, const QString &text)
{
    if (buffer)
        buffer->session()->sendInput(buffer, text);
}

void ClientController::closeBuffer(Buffer *buffer)
{
    // Removing a server is a separate, confirmed action
    if (buffer && buffer->type() != Buffer::Server)
        buffer->session()->closeBuffer(buffer);
}

void ClientController::openQuery(const QString &nick)
{
    if (!m_current || nick.isEmpty())
        return;
    setCurrentBuffer(m_current->session()->ensureBuffer(nick, Buffer::Query));
}

void ClientController::openLogBuffer(const QString &network, const QString &name)
{
    IrcSession *s = sessionForLogKey(network);
    if (!s)
        return;
    if (name == IrcSession::serverLogName()) {
        setCurrentBuffer(s->serverBuffer());
        return;
    }
    // A channel the user has left opens read-only, with its history
    setCurrentBuffer(s->ensureBuffer(name, s->isChannel(name) ? Buffer::Channel : Buffer::Query));
}

void ClientController::selectRelative(int delta, bool skipFolded)
{
    const int count = m_buffers->rowCount();
    if (count == 0)
        return;
    int row = m_buffers->indexOf(m_current);
    if (row < 0) {
        setCurrentBuffer(m_buffers->bufferAt(0));
        return;
    }
    for (int i = 0; i < count; ++i) {
        row = ((row + delta) % count + count) % count;
        Buffer *b = m_buffers->bufferAt(row);
        if (skipFolded && b->type() != Buffer::Server && b->session()->isCollapsed())
            continue;
        setCurrentBuffer(b);
        return;
    }
}

void ClientController::selectNextUnread()
{
    const int count = m_buffers->rowCount();
    const int start = m_buffers->indexOf(m_current);
    Buffer *firstUnread = nullptr;
    for (int i = 1; i <= count; ++i) {
        Buffer *b = m_buffers->bufferAt((start + i + count) % count);
        if (b->mention()) {
            setCurrentBuffer(b);
            return;
        }
        if (!firstUnread && b->unreadCount() > 0)
            firstUnread = b;
    }
    if (firstUnread)
        setCurrentBuffer(firstUnread);
}

QVariantList ClientController::searchBuffers(const QString &query) const
{
    QVariantList out;
    const QString q = query.trimmed();
    for (int i = 0; i < m_buffers->rowCount(); ++i) {
        Buffer *b = m_buffers->bufferAt(i);
        if (!q.isEmpty() && !b->name().contains(q, Qt::CaseInsensitive))
            continue;
        out << QVariantMap{
            {QStringLiteral("buffer"), QVariant::fromValue<QObject *>(b)},
            {QStringLiteral("name"), b->name()},
            {QStringLiteral("network"), b->session()->name()},
            {QStringLiteral("type"), int(b->type())},
            {QStringLiteral("unread"), b->unreadCount()},
        };
    }
    return out;
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

void ClientController::loadSettings()
{
    QSettings settings(settingsFile(), QSettings::IniFormat);
    const int count = settings.beginReadArray(QStringLiteral("servers"));
    QList<QVariantMap> configs;
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        QVariantMap c;
        for (const QString &key : settings.childKeys())
            c.insert(key, settings.value(key));
        configs << c;
    }
    settings.endArray();

    for (const QVariantMap &c : configs)
        createSession(configFromMap(c));
}

void ClientController::scheduleSave()
{
    if (!m_shutdown)
        m_saveTimer.start();
}

void ClientController::saveSettings() const
{
    // TODO: store passwords in the system keychain (QtKeychain)
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginWriteArray(QStringLiteral("servers"), int(m_sessions.size()));
    for (int i = 0; i < m_sessions.size(); ++i) {
        const ServerConfig config = m_sessions.at(i)->config();
        const IrcConnection::Settings &c = config.connection;
        settings.setArrayIndex(i);
        settings.setValue(QStringLiteral("name"), config.name);
        settings.setValue(QStringLiteral("host"), c.host);
        settings.setValue(QStringLiteral("port"), c.port);
        settings.setValue(QStringLiteral("tls"), c.tls);
        settings.setValue(QStringLiteral("nick"), c.nick);
        settings.setValue(QStringLiteral("user"), c.user);
        settings.setValue(QStringLiteral("realName"), c.realName);
        settings.setValue(QStringLiteral("password"), c.password);
        settings.setValue(QStringLiteral("saslUser"), c.saslUser);
        settings.setValue(QStringLiteral("saslPassword"), c.saslPassword);
        settings.setValue(QStringLiteral("channels"), c.autojoin.join(u','));
        settings.setValue(QStringLiteral("commands"), config.commands.join(u'\n'));
        settings.setValue(QStringLiteral("ignores"), config.ignores.join(u'\n'));
        settings.setValue(QStringLiteral("logKey"), config.logKey);
        settings.setValue(QStringLiteral("autoConnect"), config.autoConnect);
        settings.setValue(QStringLiteral("collapsed"), config.collapsed);
    }
    settings.endArray();
}

void ClientController::shutdown()
{
    if (m_shutdown)
        return;
    m_shutdown = true;
    m_saveTimer.stop();
    saveSettings();
    for (IrcSession *s : std::as_const(m_sessions))
        s->connection()->close(QStringLiteral("adIRC"));
}
