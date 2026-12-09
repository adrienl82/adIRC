// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcontroller.h"

#include "announcer.h"
#include "autoaway.h"
#include "certificateinfo.h"
#include "clientcertificate.h"
#include "conversationexport.h"

#include "dccmanager.h"
#include "clientconfig.h"
#include "ircformatter.h"
#include "ircsession.h"
#include "ircurl.h"
#include "linkhandler.h"
#include "language.h"
#include "linklist.h"
#include "linkpreviewer.h"
#include "logsearch.h"
#include "manual.h"
#include "mentionbadge.h"
#include "mentionlist.h"
#include "messagelog.h"
#include "notifier.h"
#include "scriptmanager.h"
#include "secretstore.h"
#include "serversecrets.h"
#include "spellbackend.h"
#include "spellchecker.h"

#include <QClipboard>
#include <QColor>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoop>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUuid>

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
    static const QRegularExpression commaSeparator(QStringLiteral(","));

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
    for (const QString &fingerprint : toStringList(c.value(QStringLiteral("trustedCertificates")), listSeparator))
        s.trustedCertificates << fingerprint.toLower();
    s.clientCertificate = c.value(QStringLiteral("clientCertificate")).toString().trimmed();
    s.proxy.type = IrcConnection::Settings::Proxy::typeNamed(c.value(QStringLiteral("proxyType")).toString());
    s.proxy.host = c.value(QStringLiteral("proxyHost")).toString().trimmed();
    s.proxy.port = quint16(c.value(QStringLiteral("proxyPort")).toUInt());
    s.proxy.user = c.value(QStringLiteral("proxyUser")).toString().trimmed();
    s.proxy.password = c.value(QStringLiteral("proxyPassword")).toString();
    s.encoding = TextEncoding::named(c.value(QStringLiteral("encoding")).toString()).value_or(TextEncoding());
    for (QString channel : toStringList(c.value(QStringLiteral("channels")), listSeparator)) {
        if (!channel.startsWith(u'#') && !channel.startsWith(u'&'))
            channel.prepend(u'#');
        if (!s.autojoin.contains(channel, Qt::CaseInsensitive))
            s.autojoin << channel;
    }
    if (s.port == 0)
        s.port = s.tls ? 6697 : 6667;

    config.name = c.value(QStringLiteral("name")).toString().trimmed();
    config.bouncer = c.value(QStringLiteral("bouncer")).toString().trimmed();
    s.bouncerNetwork = c.value(QStringLiteral("bouncerNetwork")).toString().trimmed();
    config.commands = toStringList(c.value(QStringLiteral("commands")), lineSeparator);
    config.ignores = toStringList(c.value(QStringLiteral("ignores")), lineSeparator);
    config.logKey = c.value(QStringLiteral("logKey")).toString().trimmed();
    if (config.logKey.isEmpty())
        config.logKey = s.host.toLower();
    config.autoConnect = c.value(QStringLiteral("autoConnect"), true).toBool();
    config.collapsed = c.value(QStringLiteral("collapsed"), false).toBool();
    config.notifyLevels =
        IrcSession::parseNotifyLevels(toStringList(c.value(QStringLiteral("notifications")), commaSeparator));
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

// The profile's own id ([profile] id): its entries in the keychain are kept
// apart from those of other profiles (adIRC --profile)
QString profileId()
{
    QSettings settings(settingsFile(), QSettings::IniFormat);
    QString id = settings.value(QStringLiteral("profile/id")).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::Id128).left(8);
        settings.setValue(QStringLiteral("profile/id"), id);
    }
    return id;
}

ServerSecrets::Secrets secretsOf(const ServerConfig &config)
{
    return {config.connection.password, config.connection.saslPassword, config.commands,
            config.connection.proxy.password};
}

// `notConnected`: it was to connect at startup, and did not. Not without its
// passwords: a bouncer, or a network that wants SASL, would turn the
// connection away, again at each attempt.
void reportUnreadSecrets(IrcSession *session, const QString &error, bool notConnected)
{
    const QString text = notConnected
                             ? ClientController::tr("The passwords and commands on connect of this server could not be "
                                                    "read from %1 (%2), so adIRC did not connect to it: enter them "
                                                    "again in Servers and channels (Ctrl+,), or connect without them.")
                             : ClientController::tr("The passwords and commands on connect of this server could not be "
                                                    "read from %1 (%2): enter them again in Servers and channels "
                                                    "(Ctrl+,).");
    session->serverLine(text.arg(SecretStore::keychainName(), error), true);
}

// The server of adIRC that is this network of another client: one of its
// hosts, or its name
IrcSession *sessionForNetwork(const QList<IrcSession *> &sessions, const ClientConfig::Network &network)
{
    for (IrcSession *s : sessions) {
        if (network.hosts.contains(s->host().toLower()) || s->name().compare(network.name, Qt::CaseInsensitive) == 0)
            return s;
    }
    return nullptr;
}

QString loginName(ClientConfig::Login login)
{
    switch (login) {
    case ClientConfig::Login::Sasl:
        return QStringLiteral("sasl");
    case ClientConfig::Login::SaslExternal:
        return QStringLiteral("external");
    case ClientConfig::Login::ServerPassword:
        return QStringLiteral("password");
    case ClientConfig::Login::NickServ:
        return QStringLiteral("nickserv");
    case ClientConfig::Login::Other:
        return QStringLiteral("other");
    case ClientConfig::Login::Password:
        return QStringLiteral("unknown");
    case ClientConfig::Login::None:
        break;
    }
    return {};
}

// What is left to the user for a network imported from another client,
// with what the client's own identifiers or commands look like
QStringList importNotes(const QString &client, const QString &scripts, const ClientConfig::Network &n)
{
    QStringList notes;
    switch (n.login) {
    case ClientConfig::Login::Sasl:
        notes << ClientController::tr("%1 signed in to the account %2 with SASL: enter its password in Servers and "
                                      "channels (Ctrl+,).")
                     .arg(client, n.saslUser);
        break;
    case ClientConfig::Login::NickServ:
        notes << ClientController::tr("%1 identified you with NickServ: in Servers and channels (Ctrl+,), enter "
                                      "your account and its password as SASL or, if the network has no SASL, add "
                                      "/msg NickServ IDENTIFY followed by your password to the commands on connect.")
                     .arg(client);
        break;
    case ClientConfig::Login::ServerPassword:
        notes << ClientController::tr("%1 sent a server password: enter it in Servers and channels (Ctrl+,).")
                     .arg(client);
        break;
    case ClientConfig::Login::SaslExternal:
        notes << ClientController::tr("%1 signed in with a client certificate: choose it in Servers and channels "
                                      "(Ctrl+,).")
                     .arg(client);
        break;
    case ClientConfig::Login::Other:
        notes << ClientController::tr("%1 signed in with a command (QuakeNet's Q, or one of yours): add it with "
                                      "your password to the commands on connect, in Servers and channels (Ctrl+,).")
                     .arg(client);
        break;
    case ClientConfig::Login::Password:
        notes << ClientController::tr("%1 had a password for this network: the server's, or to sign in with SASL "
                                      "or NickServ. Enter yours in Servers and channels (Ctrl+,).")
                     .arg(client);
        break;
    case ClientConfig::Login::None:
        break;
    }
    if (n.commandsLeftOut == 1)
        notes << ClientController::tr("A command on connect was left out, as it holds a password: add it again "
                                      "with yours.");
    else if (n.commandsLeftOut > 1)
        notes << ClientController::tr("%1 commands on connect were left out, as they hold a password: add them "
                                      "again with yours.")
                     .arg(n.commandsLeftOut);
    if (n.scriptedCommandsLeftOut == 1)
        notes << ClientController::tr("A command on connect was left out, as it uses identifiers, variables or "
                                      "commands of %1 (%2): adIRC only knows $me, your nick.")
                     .arg(client, scripts);
    else if (n.scriptedCommandsLeftOut > 1)
        notes << ClientController::tr("%1 commands on connect were left out, as they use identifiers, variables or "
                                      "commands of %2 (%3): adIRC only knows $me, your nick.")
                     .arg(n.scriptedCommandsLeftOut)
                     .arg(client, scripts);
    if (n.channelCommandsLeftOut == 1)
        notes << ClientController::tr("A command %1 sent on joining a channel was left out: adIRC sends none.")
                     .arg(client);
    else if (n.channelCommandsLeftOut > 1)
        notes << ClientController::tr("%1 commands %2 sent on joining a channel were left out: adIRC sends none.")
                     .arg(n.channelCommandsLeftOut)
                     .arg(client);
    if (!n.keyedChannelsLeftOut.isEmpty())
        notes << ClientController::tr("Not joined, as their key was not imported: %1. Join them with /join "
                                      "#channel key.")
                     .arg(n.keyedChannelsLeftOut.join(QStringLiteral(", ")));
    if (!n.encodingLeftOut.isEmpty())
        notes << ClientController::tr("%1 used %2 on this network, an encoding adIRC does not have: UTF-8 instead.")
                     .arg(client, n.encodingLeftOut);
    return notes;
}

// The lines that are not in the text yet, whatever their case
QStringList missingLines(const QString &text, const QStringList &lines)
{
    QStringList present;
    for (const QString &line : text.split(u'\n'))
        present << line.trimmed();
    QStringList missing;
    for (const QString &line : lines) {
        if (!present.contains(line, Qt::CaseInsensitive)) {
            missing << line;
            present << line;
        }
    }
    return missing;
}

// The text with these lines at its end
QString withLines(const QString &text, const QStringList &lines)
{
    QString out = text;
    for (const QString &line : lines) {
        if (!out.isEmpty() && !out.endsWith(u'\n'))
            out += u'\n';
        out += line;
    }
    return out;
}

} // namespace

ClientController::ClientController(QObject *parent)
    : QObject(parent)
    , m_buffers(new BufferListModel(this))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1500);
    connect(&m_saveTimer, &QTimer::timeout, this, &ClientController::saveSettings);
    // Not a MARKREAD for each line of a busy channel
    m_readTimer.setSingleShot(true);
    m_readTimer.setInterval(2000);
    connect(&m_readTimer, &QTimer::timeout, this, [this] { markCurrentRead(); });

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
    m_exporter = new ConversationExport(m_log, settingsFile(), this);
    m_exporter->setNetworkNamer([this](const QString &key) {
        const IrcSession *s = sessionForLogKey(key);
        return s ? s->name() : QString();
    });
    m_mentions = new MentionList(m_log, this);
    m_links = new LinkList(m_log, this);
    for (LogLineList *list : {static_cast<LogLineList *>(m_mentions), static_cast<LogLineList *>(m_links)}) {
        list->setNetworkNamer([this](const QString &key) {
            const IrcSession *s = sessionForLogKey(key);
            return s ? s->name() : QString();
        });
        list->setBufferFinder([this](const QString &network, const QString &name) -> Buffer * {
            const IrcSession *s = sessionForLogKey(network);
            if (!s)
                return nullptr;
            return name == IrcSession::serverLogName() ? s->serverBuffer() : s->findBuffer(name);
        });
        connect(list, &LogLineList::openRequested, this, &ClientController::openLogBuffer);
    }
    m_notifier = new Notifier(settingsFile(), this);
    m_announcer = new Announcer(settingsFile(), this);
    connect(m_notifier, &Notifier::settingsChanged, this, &ClientController::scheduleMentionCount);
    m_away = new AutoAway(settingsFile(), this);
    connect(m_away, &AutoAway::awayChanged, this, &ClientController::applyAway);
    connect(m_away, &AutoAway::settingsChanged, this, &ClientController::applyAway);
    // Its default message is in the language of the interface
    connect(this, &ClientController::languageChanged, m_away, &AutoAway::settingsChanged);
    // The other clients whose settings can be imported, those found on this
    // system first
    QVariantList absent;
    for (const ClientConfig::Client &c : ClientConfig::clients()) {
        const QString folder = QDir::toNativeSeparators(ClientConfig::defaultFolder(c.id));
        (folder.isEmpty() ? absent : m_importClients)
            << QVariantMap{{QStringLiteral("id"), c.id}, {QStringLiteral("name"), c.name},
                           {QStringLiteral("folder"), folder}};
    }
    m_importClients << absent;
    m_dcc = new DccManager(settingsFile(), this);
    connect(m_dcc, &DccManager::bufferRequested, this, &ClientController::setCurrentBuffer);
    // The dictionary by default is that of the interface's language
    m_spelling = new SpellChecker(settingsFile(), SpellBackend::createSystem(), this);
    m_spelling->setInterfaceLanguage(Language::current());
    connect(this, &ClientController::languageChanged, m_spelling,
            [this] { m_spelling->setInterfaceLanguage(Language::current()); });
    // Right in a conversation: the nicks there, the user's, that of the network
    m_spelling->setNameFinder([](QObject *context, const QString &word) {
        const auto *buffer = qobject_cast<Buffer *>(context);
        if (!buffer)
            return false;
        const auto is = [&word](const QString &name) { return name.compare(word, Qt::CaseInsensitive) == 0; };
        const IrcSession *session = buffer->session();
        if (session && (is(session->nick()) || is(session->name())))
            return true;
        if (buffer->type() == Buffer::Query)
            return is(buffer->isDirectChat() ? buffer->name().mid(1) : buffer->name());
        return buffer->type() == Buffer::Channel && buffer->users()->contains(word);
    });
    m_previews = new LinkPreviewer(this);
    // Offers are for the user, like private messages
    connect(m_dcc, &DccManager::offerReceived, this, [this](DccTransfer *t, Buffer *b) {
        const QString text = t->isChat() ? tr("offers to chat with you directly")
                                         : t->size() >= 0 ? tr("offers to send you %1 (%2)").arg(t->fileName(), Dcc::formatSize(t->size()))
                                                          : tr("offers to send you %1").arg(t->fileName());
        const bool active = QGuiApplication::applicationState() == Qt::ApplicationActive;
        const Buffer::NotifyLevel level = b ? b->notifyLevel() : Buffer::NotifyDefault;
        m_notifier->notifyEvent(b, t->nick(), text, active, level);
        m_announcer->eventAdded(t->nick() + u' ' + text, active,
                                level == Buffer::NotifyDefault ? m_notifier->privateMessages()
                                                               : level != Buffer::NotifyNothing);
    });

    // The passwords and commands on connect, in the system's keychain
    m_secretStore = new SecretStore(QStringLiteral("adIRC"), this);
    m_secrets = new ServerSecrets(m_secretStore, profileId(), this);
    connect(m_secrets, &ServerSecrets::changed, this, &ClientController::scheduleSave);
    connect(m_secrets, &ServerSecrets::loaded, this,
            [this](const QString &server, const ServerSecrets::Secrets &secrets, const QString &error) {
                IrcSession *s = sessionForLogKey(server);
                if (!s)
                    return;
                const bool connectNow = m_connectWhenLoaded.remove(server) && s->state() == IrcConnection::Disconnected;
                if (!error.isEmpty()) {
                    reportUnreadSecrets(s, error, connectNow);
                    return;
                }
                s->setSecrets(secrets.password, secrets.saslPassword, secrets.commands, secrets.proxyPassword);
                if (connectNow)
                    s->connection()->open();
            });
    connect(m_secrets, &ServerSecrets::storeFailed, this, [this](const QString &server, const QString &error) {
        if (IrcSession *s = sessionForLogKey(server))
            s->serverLine(tr("The passwords and commands on connect of this server could not be stored in %1 "
                             "(%2): they are kept in adIRC.ini.")
                              .arg(SecretStore::keychainName(), error),
                          true);
    });

    // The scripts hear the networks from the start, and run in the window
    // the user is looking at
    m_scripts = new ScriptManager(QDir(dataDirectory()).filePath(QStringLiteral("scripts")), settingsFile(), this);
    m_scripts->setCurrentBuffer([this] { return m_current.data(); });

    loadSettings();
    // Once the networks are there (they connect afterwards)
    m_scripts->start();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &ClientController::shutdown);
    // Asked to quit, Qt closes the windows before it quits
    qApp->installEventFilter(this);

    // Away from the window: what arrives in the current buffer comes after
    // the "new messages" line
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        // Back: what came in the current buffer is in sight
        if (state == Qt::ApplicationActive && m_unseenInCurrent > 0) {
            m_unseenInCurrent = 0;
            scheduleMentionCount();
        }
        if (!m_current)
            return;
        markCurrentRead(state != Qt::ApplicationActive);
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

namespace {

const QString &manualFolder()
{
    static const QString folder = Manual::folder(QCoreApplication::applicationDirPath());
    return folder;
}

} // namespace

bool ClientController::hasManual() const
{
    return !manualFolder().isEmpty();
}

void ClientController::openManual() const
{
    if (hasManual())
        QDesktopServices::openUrl(Manual::page(manualFolder(), Language::current()));
}

void ClientController::openLink(const QString &link)
{
    if (!IrcUrl::isIrcUrl(link)) {
        QDesktopServices::openUrl(QUrl(link));
        return;
    }
    const IrcUrl url = IrcUrl::parse(link);
    if (!url.isValid())
        return;
    // The network that answers best: by its address, its name, its domain;
    // a direct connection before a bouncer's network, a connected one first
    IrcSession *best = nullptr;
    int bestScore = 0;
    for (IrcSession *s : std::as_const(m_sessions)) {
        const int match = IrcUrl::match(s->host(), s->name(), url);
        if (match == 0)
            continue;
        const int score = match * 4 + (s->bouncerNetwork().isEmpty() ? 2 : 0) + (s->isConnected() ? 1 : 0);
        if (score > bestScore) {
            best = s;
            bestScore = score;
        }
    }
    if (!best) {
        emit ircLinkUnknown({{QStringLiteral("host"), url.host},
                             {QStringLiteral("port"), url.port},
                             {QStringLiteral("tls"), url.tls},
                             {QStringLiteral("channel"), url.channel()}});
        return;
    }
    if (best->state() == IrcConnection::Disconnected)
        connectServer(best);
    best->openLinkTarget(url.target, url.user, url.key);
}

void ClientController::applySts(const QString &host)
{
    for (IrcSession *s : std::as_const(m_sessions)) {
        if (s->host().compare(host, Qt::CaseInsensitive) == 0)
            applyStsTo(s);
    }
}

void ClientController::applyStsTo(IrcSession *session)
{
    const auto policy = m_sts.policyFor(session->host(), QDateTime::currentDateTimeUtc());
    session->connection()->setStsPolicy(policy ? policy->port : 0, policy ? policy->expiry : QDateTime());
}

QVariantList ClientController::aliasList() const
{
    QVariantList list;
    if (m_aliases) {
        for (const Aliases::Alias &a : m_aliases->list())
            list << QVariantMap{{QStringLiteral("name"), a.name}, {QStringLiteral("expansion"), a.expansion}};
    }
    return list;
}

QString ClientController::aliasesText() const
{
    return m_aliases ? m_aliases->text() : QString();
}

QStringList ClientController::setAliasesText(const QString &text)
{
    if (!m_aliases)
        return {};
    QStringList refused = m_aliases->setText(text);
    // adIRC's own commands keep their names
    for (const Aliases::Alias &a : QList<Aliases::Alias>(m_aliases->list())) {
        if (IrcSession::commandNames().contains(a.name)) {
            m_aliases->remove(a.name);
            refused << a.name + QStringLiteral(" = ") + a.expansion;
        }
    }
    return refused;
}

QVariantMap ClientController::stsPolicy(IrcSession *session) const
{
    if (!session || !m_sessions.contains(session))
        return {};
    const auto policy = m_sts.policyFor(session->host(), QDateTime::currentDateTimeUtc());
    if (!policy)
        return {};
    // A date in the language of the interface, without the day of the week
    const QLocale locale(Language::current());
    QString format = locale.dateFormat(QLocale::LongFormat);
    format.remove(QRegularExpression(QStringLiteral("d{4}[,.]?\\s*")));
    return {{QStringLiteral("port"), policy->port},
            {QStringLiteral("until"), locale.toString(policy->expiry.toLocalTime().date(), format.trimmed())}};
}

int ClientController::linkHandlerState() const
{
    return LinkHandler(QCoreApplication::applicationFilePath(), dataDirectory()).state();
}

bool ClientController::setLinkHandler(bool on)
{
    return LinkHandler(QCoreApplication::applicationFilePath(), dataDirectory()).set(on);
}

void ClientController::copyText(const QString &text) const
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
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
    if (m_current) {
        // What came while it was shown
        markCurrentRead();
        m_current->setCurrent(false);
        // What the user writes no longer goes there
        m_current->session()->leaveInput(m_current);
    }
    m_current = buffer;
    m_unseenInCurrent = 0;
    scheduleMentionCount();
    if (m_current) {
        m_current->setCurrent(true);
        markCurrentRead();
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
    m_secrets->update(config.logKey, secretsOf(config));
    setCurrentBuffer(s->serverBuffer());
    saveSettings();
    return s;
}

QString ClientController::importFolder(const QString &client) const
{
    for (const QVariant &v : m_importClients) {
        const QVariantMap c = v.toMap();
        if (c.value(QStringLiteral("id")).toString() == client)
            return c.value(QStringLiteral("folder")).toString();
    }
    return {};
}

QVariantMap ClientController::readClientConfig(const QString &client, const QString &folder) const
{
    const ClientConfig config = ClientConfig::read(client, folder.trimmed().isEmpty() ? importFolder(client) : folder);
    QVariantList networks;
    for (qsizetype i = 0; i < config.networks.size(); ++i) {
        const ClientConfig::Network &n = config.networks.at(i);
        networks << QVariantMap{
            {QStringLiteral("index"), int(i)},
            {QStringLiteral("name"), n.name},
            {QStringLiteral("host"), n.host},
            {QStringLiteral("port"), n.port},
            {QStringLiteral("tls"), n.tls},
            {QStringLiteral("nick"), n.nick},
            {QStringLiteral("channels"), n.channels},
            {QStringLiteral("keyedChannelsLeftOut"), n.keyedChannelsLeftOut},
            {QStringLiteral("commands"), int(n.commands.size())},
            {QStringLiteral("commandsLeftOut"), n.commandsLeftOut},
            {QStringLiteral("scriptedCommandsLeftOut"), n.scriptedCommandsLeftOut},
            {QStringLiteral("channelCommandsLeftOut"), n.channelCommandsLeftOut},
            {QStringLiteral("autoConnect"), n.autoConnect},
            {QStringLiteral("login"), loginName(n.login)},
            {QStringLiteral("saslUser"), n.saslUser},
            {QStringLiteral("encoding"), n.encoding},
            {QStringLiteral("encodingLeftOut"), n.encodingLeftOut},
            {QStringLiteral("used"), n.used},
            {QStringLiteral("existing"), sessionForNetwork(m_sessions, n) != nullptr},
        };
    }
    // The friends and highlights adIRC has already are not offered again
    QStringList friends;
    for (const QString &nick : config.friends) {
        if (IrcConnection::isWatchable(nick) && !isFriend(nick))
            friends << nick;
    }
    return {
        {QStringLiteral("client"), client},
        {QStringLiteral("clientName"), ClientConfig::clientName(client)},
        {QStringLiteral("found"), config.found},
        {QStringLiteral("folder"), QDir::toNativeSeparators(config.folder)},
        {QStringLiteral("networks"), networks},
        {QStringLiteral("friends"), friends},
        {QStringLiteral("ignores"), config.ignores},
        {QStringLiteral("ignoreExceptionsLeftOut"), config.ignoreExceptionsLeftOut},
        {QStringLiteral("ignoresLeftOut"), config.ignoresLeftOut},
        {QStringLiteral("highlightWords"), missingLines(m_notifier->highlightWords(), config.highlightWords)},
        {QStringLiteral("highlightExceptions"),
         missingLines(m_notifier->highlightExceptions(), config.highlightExceptions)},
        {QStringLiteral("alwaysHighlightLeftOut"), config.alwaysHighlightLeftOut},
        {QStringLiteral("highlightsLeftOut"), config.highlightsLeftOut},
        {QStringLiteral("aliases"), int(newAliases(config).size())},
    };
}

// The user commands of another client that adIRC does not have yet: not
// one of its own commands, nor a personal command of that name
QList<ClientConfig::Alias> ClientController::newAliases(const ClientConfig &config) const
{
    QList<ClientConfig::Alias> result;
    for (const ClientConfig::Alias &a : config.aliases) {
        if (!IrcSession::commandNames().contains(a.name) && !(m_aliases && m_aliases->expansionOf(a.name)))
            result << a;
    }
    return result;
}

QVariantMap ClientController::importClientConfig(const QString &client, const QString &folder,
                                                 const QVariantList &chosen, bool friends, bool ignores,
                                                 bool highlights)
{
    // Read again: what was shown, never a password
    const ClientConfig config = ClientConfig::read(client, folder.trimmed().isEmpty() ? importFolder(client) : folder);
    if (!config.found)
        return {};
    const QString name = ClientConfig::clientName(client);
    const QString scripts = ClientConfig::clientScripts(client);

    const QVariantMap fallback = defaults();
    QVariantList networks;
    QList<IrcSession *> added;
    QSet<int> done;
    int channels = 0;
    for (const QVariant &value : chosen) {
        const int index = value.toInt();
        if (index < 0 || index >= config.networks.size() || done.contains(index))
            continue;
        done.insert(index);
        const ClientConfig::Network &n = config.networks.at(index);
        // Never twice
        if (sessionForNetwork(m_sessions, n))
            continue;
        ServerConfig server = configFromMap({
            {QStringLiteral("name"), n.name},
            {QStringLiteral("host"), n.host},
            {QStringLiteral("port"), n.port},
            {QStringLiteral("tls"), n.tls},
            {QStringLiteral("nick"), n.nick.isEmpty() ? fallback.value(QStringLiteral("nick")) : n.nick},
            {QStringLiteral("user"), n.user},
            {QStringLiteral("realName"),
             n.realName.isEmpty() ? fallback.value(QStringLiteral("realName")) : n.realName},
            {QStringLiteral("saslUser"), n.saslUser},
            {QStringLiteral("channels"), n.channels},
            {QStringLiteral("commands"), n.commands},
            {QStringLiteral("ignores"), ignores ? config.ignores : QStringList()},
            {QStringLiteral("autoConnect"), n.autoConnect},
            {QStringLiteral("encoding"), n.encoding},
        });
        const QString key = server.logKey;
        for (int k = 2; sessionForLogKey(server.logKey); ++k)
            server.logKey = key + u'#' + QString::number(k);
        // Not connected yet: the passwords are to be entered, and the other
        // client may be connected with the same nick
        IrcSession *s = createSession(server, false);
        if (!s)
            continue;
        m_secrets->update(server.logKey, secretsOf(server));
        added << s;
        channels += int(server.connection.autojoin.size());
        const QStringList notes = importNotes(name, scripts, n);
        s->serverLine(tr("Imported from %1.").arg(name));
        for (const QString &note : notes)
            s->serverLine(note);
        networks << QVariantMap{
            {QStringLiteral("name"), s->name()},
            {QStringLiteral("session"), QVariant::fromValue(s)},
            {QStringLiteral("autoConnect"), n.autoConnect},
            {QStringLiteral("notes"), notes},
        };
    }

    // The ignore list is for every network
    int ignoreNetworks = 0;
    if (ignores && !config.ignores.isEmpty()) {
        for (IrcSession *s : std::as_const(m_sessions)) {
            if (!added.contains(s))
                s->addIgnores(config.ignores);
        }
        ignoreNetworks = int(m_sessions.size());
    }
    int friendCount = 0;
    if (friends) {
        for (const QString &nick : config.friends)
            friendCount += addFriend(nick) ? 1 : 0;
    }
    int words = 0;
    int exceptions = 0;
    if (highlights) {
        const QStringList newWords = missingLines(m_notifier->highlightWords(), config.highlightWords);
        const QStringList newExceptions = missingLines(m_notifier->highlightExceptions(), config.highlightExceptions);
        m_notifier->setHighlightWords(withLines(m_notifier->highlightWords(), newWords));
        m_notifier->setHighlightExceptions(withLines(m_notifier->highlightExceptions(), newExceptions));
        words = int(newWords.size());
        exceptions = int(newExceptions.size());
    }

    // What was left out, unless the user did not want that kind: said too
    // when there was nothing of it to import
    const bool ignoreNotes = ignores || config.ignores.isEmpty();
    const bool highlightNotes =
        highlights
        || (missingLines(m_notifier->highlightWords(), config.highlightWords).isEmpty()
            && missingLines(m_notifier->highlightExceptions(), config.highlightExceptions).isEmpty());
    QStringList leftOut;
    if (ignoreNotes && config.ignoreExceptionsLeftOut == 1)
        leftOut << tr("An exception of the ignore list of %1: adIRC has none.").arg(name);
    else if (ignoreNotes && config.ignoreExceptionsLeftOut > 1)
        leftOut << tr("%1 exceptions of the ignore list of %2: adIRC has none.")
                       .arg(config.ignoreExceptionsLeftOut)
                       .arg(name);
    if (ignoreNotes && config.ignoresLeftOut == 1)
        leftOut << tr("An entry of the ignore list of %1 was left out: adIRC imports the people ignored on every "
                      "network, for their messages, notices, CTCP, invitations or DCC, not on one network or in some "
                      "channels only, for a text, for a while or with a regular expression.")
                       .arg(name);
    else if (ignoreNotes && config.ignoresLeftOut > 1)
        leftOut << tr("%1 entries of the ignore list of %2 were left out: adIRC imports the people ignored on every "
                      "network, for their messages, notices, CTCP, invitations or DCC, not on one network or in some "
                      "channels only, for a text, for a while or with a regular expression.")
                       .arg(config.ignoresLeftOut)
                       .arg(name);
    if (highlightNotes && !config.alwaysHighlightLeftOut.isEmpty())
        leftOut << tr("The nicks whose messages always highlight (%1): adIRC has no such list.")
                       .arg(config.alwaysHighlightLeftOut.join(QStringLiteral(", ")));
    if (highlightNotes && !config.highlightsLeftOut.isEmpty())
        leftOut << tr("Highlights written for %1 that adIRC cannot take as they are (%2): enter them again in "
                      "Preferences › Notifications, as words (with * and ?) or /regular expressions/.")
                       .arg(name, config.highlightsLeftOut.join(QStringLiteral(", ")));

    // Its user commands, as personal commands
    int aliases = 0;
    if (m_aliases) {
        for (const ClientConfig::Alias &a : newAliases(config))
            aliases += m_aliases->set(a.name, a.expansion) ? 1 : 0;
    }
    if (config.aliasesLeftOut == 1)
        leftOut << tr("A user command of %1 was left out: it uses what adIRC has not (its variables, its "
                      "version...).").arg(name);
    else if (config.aliasesLeftOut > 1)
        leftOut << tr("%1 user commands of %2 were left out: they use what adIRC has not (its variables, its "
                      "version...).").arg(config.aliasesLeftOut).arg(name);

    if (!added.isEmpty())
        setCurrentBuffer(added.first()->serverBuffer());
    saveSettings();
    return {
        {QStringLiteral("networks"), networks},
        {QStringLiteral("channels"), channels},
        {QStringLiteral("friends"), friendCount},
        {QStringLiteral("ignores"), ignores ? int(config.ignores.size()) : 0},
        {QStringLiteral("ignoreNetworks"), ignoreNetworks},
        {QStringLiteral("highlightWords"), words},
        {QStringLiteral("highlightExceptions"), exceptions},
        {QStringLiteral("aliases"), aliases},
        {QStringLiteral("leftOut"), leftOut},
    };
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
        {QStringLiteral("secretsError"), m_secrets->readError(c.logKey)},
        {QStringLiteral("trustedCertificates"), s.trustedCertificates},
        {QStringLiteral("clientCertificate"), s.clientCertificate},
        {QStringLiteral("proxyType"), IrcConnection::Settings::Proxy::nameOf(s.proxy.type)},
        {QStringLiteral("proxyHost"), s.proxy.host},
        {QStringLiteral("proxyPort"), s.proxy.port},
        {QStringLiteral("proxyUser"), s.proxy.user},
        {QStringLiteral("proxyPassword"), s.proxy.password},
        {QStringLiteral("encoding"), s.encoding.name()},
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
    config.notifyLevels = current.notifyLevels;
    config.connection.autoReconnect = current.connection.autoReconnect;
    // Trusted in the certificate dialog, forgotten with forgetCertificates()
    config.connection.trustedCertificates = current.connection.trustedCertificates;

    const bool reconnectNeeded = session->applyConfig(config);
    applyStsTo(session);
    m_secrets->update(config.logKey, secretsOf(config));
    // Its networks, if it is a bouncer, connect as it does
    for (IrcSession *network : networksOf(session))
        network->applyConfig(networkConfig(session, network->config()));
    updateSearchTarget();
    saveSettings();
    return reconnectNeeded;
}

void ClientController::useAccount(IrcSession *session, const QString &account, const QString &password)
{
    if (!session || !m_sessions.contains(session) || account.trimmed().isEmpty() || password.isEmpty())
        return;
    QVariantMap map = serverConfig(session);
    map.insert(QStringLiteral("saslUser"), account.trimmed());
    map.insert(QStringLiteral("saslPassword"), password);
    updateServer(session, map);
}

IrcSession *ClientController::createSession(const ServerConfig &config, bool connectNow, int position)
{
    if (config.connection.host.isEmpty() || config.connection.nick.isEmpty())
        return nullptr;

    auto *s = new IrcSession(config, m_log, this);
    if (position < 0 || position > m_sessions.size())
        position = int(m_sessions.size());
    m_sessions.insert(position, s);
    m_buffers->addSession(s, position);
    // A bouncer: its networks on their own
    connect(s, &IrcSession::bouncerChanged, this, [this, s] { syncBouncer(s); });
    connect(s, &IrcSession::bouncerReplied, this, [this, s](const QString &command, const QString &id) {
        if (command == QLatin1String("ADDNETWORK"))
            showNetwork(s, id);
    });
    connect(s, &IrcSession::stateChanged, this, [this, s] {
        if (s->state() == IrcConnection::Disconnected) {
            m_bouncersWithoutSasl.remove(s->logKey());
            // STS: the policy runs again from the end of the connection
            if (m_sts.policyFor(s->host(), QDateTime::currentDateTimeUtc())) {
                m_sts.closed(s->host(), QDateTime::currentDateTimeUtc());
                applySts(s->host());
                scheduleSave();
            }
        }
    });
    connect(s->connection(), &IrcConnection::stsPolicy, this, [this, s](quint16 port, qint64 duration, bool preload) {
        m_sts.received(s->host(), port, duration, preload, QDateTime::currentDateTimeUtc());
        applySts(s->host());
        scheduleSave();
    });
    applyStsTo(s);
    s->setAliases(m_aliases);

    connect(s, &IrcSession::bufferActivated, this, &ClientController::setCurrentBuffer);
    connect(s, &IrcSession::startupChannelJoined, this, [this, s](Buffer *b) {
        // Only when the user is still looking at this server's console
        if (m_current == s->serverBuffer())
            setCurrentBuffer(b);
    });
    connect(s, &IrcSession::closeRequested, this, &ClientController::closeBuffer);
    m_dcc->addSession(s);
    m_scripts->addSession(s);
    s->setHighlighter(&m_notifier->highlighter());
    s->setFriends(m_friends);
    connect(s, &IrcSession::friendEdited, this, [this](const QString &nick, bool add) {
        if (add)
            addFriend(nick);
        else
            removeFriend(nick);
    });
    connect(s, &IrcSession::friendsRequested, this, &ClientController::friendsRequested);
    connect(s, &IrcSession::presenceChanged, this, &ClientController::friendPresenceChanged);
    connect(s, &IrcSession::friendsCameOnline, this, [this, s](const QStringList &nicks) {
        const bool active = QGuiApplication::applicationState() == Qt::ApplicationActive;
        m_notifier->notifyFriends(s->serverBuffer(), nicks, s->name(), active);
        // As the notification says it
        const QString online = nicks.size() == 1 ? Notifier::tr("is online on %1") : Notifier::tr("are online on %1");
        m_announcer->eventAdded(nicks.join(QStringLiteral(", ")) + u' ' + online.arg(s->name()), active,
                                m_notifier->friends());
    });
    connect(s, &IrcSession::channelListRequested, this, [this, s] { emit channelListRequested(s); });
    connect(s, &IrcSession::certificateRejected, this, [this, s] { emit certificateRejected(s); });
    connect(s, &IrcSession::whoisReceived, this, [this, s](const QVariantMap &whois) { emit whoisReceived(s, whois); });
    connect(s, &IrcSession::channelSettingsRequested, this, &ClientController::channelSettingsRequested);
    connect(s, &IrcSession::bufferAboutToBeRemoved, this, [this, s](Buffer *b) {
        if (m_current == b)
            setCurrentBuffer(s->serverBuffer());
        // Its mentions go with it
        scheduleMentionCount();
    });
    connect(s, &IrcSession::nameChanged, this, [this, s] {
        if (m_current && m_current->session() == s)
            updateSearchTarget();
    });
    connect(s, &IrcSession::channelsChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::collapsedChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::ignoresChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::notifyLevelsChanged, this, &ClientController::scheduleSave);
    connect(s, &IrcSession::notifyLevelsChanged, this, &ClientController::scheduleMentionCount);
    // Mentions and private messages where the user is not looking
    // A message deleted: no longer among them
    connect(s, &IrcSession::messageRedacted, this, [this, s](const QString &conversation, const QString &msgid) {
        m_mentions->remove(s->logKey(), conversation, msgid);
        m_links->remove(s->logKey(), conversation, msgid);
    });
    connect(s, &IrcSession::messageAdded, this, [this, s](Buffer *b, const MessageLine &l) {
        m_mentions->add(s->logKey(), b, l);
        m_links->add(b, l);
        // What the others say, for the recap if the user is away
        if (Buffer::isSpokenByOthers(l) && b->type() != Buffer::Server && !b->isMuted())
            m_away->noteMessage(s->logKey(), s->name(), b->name(), b->type() == Buffer::Query, l);
        const bool active = QGuiApplication::applicationState() == Qt::ApplicationActive;
        const bool privateConversation = b->type() == Buffer::Query;
        // Shown: the conversation of the window, or one in a window of its own
        const bool shown = b == m_current || b->isShownApart();
        m_notifier->notify(b, b->name(), privateConversation, l, shown, active, b->notifyLevel());
        m_announcer->lineAdded(b->type() == Buffer::Server ? s->name() : b->name(), privateConversation, l,
                               shown, active, b->notifyLevel(), m_notifier->mentions(),
                               m_notifier->privateMessages());
        // The current buffer counts no unread line (Buffer::addMessage):
        // those meant for the user count here while they are away
        if (b == m_current && !active && Buffer::isSpokenByOthers(l)
            && Buffer::wants(b->notifyLevel(), privateConversation, l.highlight, m_notifier->mentions(),
                             m_notifier->privateMessages()))
            ++m_unseenInCurrent;
        // Seen as it comes: told read soon
        const bool spoken =
            l.kind == MessageModel::Message || l.kind == MessageModel::Action || l.kind == MessageModel::Notice;
        if (b == m_current && active && spoken && !m_readTimer.isActive())
            m_readTimer.start();
        scheduleMentionCount();
    });
    connect(s, &IrcSession::readElsewhere, this, &ClientController::readElsewhere);

    if (!m_current)
        setCurrentBuffer(s->serverBuffer());

    s->setDefaultAwayMessage(m_away->awayMessage());
    s->setAutoAway(m_away->isAway() && m_away->isEnabled(), m_away->awayMessage());
    if (config.autoConnect && connectNow)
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
    for (IrcSession *network : networksOf(session))
        dropSession(network);
    dropSession(session);
    saveSettings();
}

void ClientController::dropSession(IrcSession *session)
{
    const bool wasCurrent = m_current && m_current->session() == session;
    IrcSession *bouncer = bouncerOf(session);
    session->connection()->close();
    // A bouncer's network has no secrets of its own
    if (!bouncer)
        m_secrets->remove(session->logKey());
    m_connectWhenLoaded.remove(session->logKey());
    m_awaitingBouncer.remove(session->logKey());
    m_dcc->removeSession(session);
    m_scripts->removeSession(session);
    m_buffers->removeSession(session);
    m_sessions.removeAll(session);
    if (wasCurrent)
        setCurrentBuffer(bouncer ? bouncer->serverBuffer() : m_buffers->bufferAt(0));
    scheduleMentionCount();
    session->deleteLater();
    emit sessionsChanged();
}

QList<IrcSession *> ClientController::servers() const
{
    QList<IrcSession *> out;
    for (IrcSession *s : m_sessions) {
        if (s->bouncerKey().isEmpty())
            out << s;
    }
    return out;
}

IrcSession *ClientController::bouncerOf(IrcSession *session) const
{
    if (!session || session->bouncerKey().isEmpty())
        return nullptr;
    return sessionForLogKey(session->bouncerKey());
}

QList<IrcSession *> ClientController::networksOf(const IrcSession *bouncer) const
{
    QList<IrcSession *> out;
    if (!bouncer || !bouncer->bouncerKey().isEmpty())
        return out;
    for (IrcSession *s : m_sessions) {
        if (s->bouncerKey() == bouncer->logKey())
            out << s;
    }
    return out;
}

ServerConfig ClientController::networkConfig(const IrcSession *bouncer, ServerConfig network) const
{
    const QString id = network.connection.bouncerNetwork;
    const QStringList channels = network.connection.autojoin;
    const bool reconnect = network.connection.autoReconnect;
    network.connection = bouncer->config().connection;
    network.connection.bouncerNetwork = id;
    network.connection.autojoin = channels;
    network.connection.autoReconnect = reconnect;
    network.bouncer = bouncer->logKey();
    // Those of the bouncer are for the bouncer
    network.commands.clear();
    return network;
}

void ClientController::syncBouncer(IrcSession *bouncer)
{
    if (!m_sessions.contains(bouncer) || !bouncer->isBouncer() || !bouncer->bouncerKey().isEmpty())
        return;
    const IrcConnection::Settings settings = bouncer->config().connection;
    // soju binds a connection to a network only once signed in to an account
    if (settings.saslUser.isEmpty() && settings.clientCertificate.isEmpty()) {
        if (!m_bouncersWithoutSasl.contains(bouncer->logKey())) {
            m_bouncersWithoutSasl.insert(bouncer->logKey());
            bouncer->serverLine(tr("This bouncer can show each of its networks on its own once adIRC signs in to it "
                                   "with SASL: its account and password in Edit this server…, rather than the "
                                   "server password."));
        }
        return;
    }

    const QVariantList networks = bouncer->bouncerNetworkList();
    QSet<QString> ids;
    for (const QVariant &network : networks)
        ids.insert(network.toMap().value(QStringLiteral("id")).toString());
    // Those it no longer has: their logs stay
    for (IrcSession *s : networksOf(bouncer)) {
        if (!ids.contains(s->bouncerNetwork()))
            dropSession(s);
    }

    // The others after the bouncer, in the order of their ids
    int position = int(m_sessions.indexOf(bouncer));
    const QList<IrcSession *> known = networksOf(bouncer);
    for (const QVariant &item : networks) {
        const QVariantMap network = item.toMap();
        const QString id = network.value(QStringLiteral("id")).toString();
        const QString name = network.value(QStringLiteral("label")).toString();
        const auto found = std::find_if(known.cbegin(), known.cend(),
                                        [&id](const IrcSession *s) { return s->bouncerNetwork() == id; });
        IrcSession *s = found != known.cend() ? *found : nullptr;
        if (!s) {
            ServerConfig config;
            config.name = name;
            config.connection.bouncerNetwork = id;
            config.logKey = bouncer->logKey() + u'/' + id;
            const QString key = config.logKey;
            for (int n = 2; sessionForLogKey(config.logKey); ++n)
                config.logKey = key + u'#' + QString::number(n);
            s = createSession(networkConfig(bouncer, config), false, position + 1);
            if (!s)
                continue;
            m_awaitingBouncer.insert(s->logKey());
        } else if (s->config().name != name) {
            ServerConfig config = s->config();
            config.name = name;
            s->applyConfig(config);
        }
        position = int(m_sessions.indexOf(s));
        s->setBouncerState(network.value(QStringLiteral("state")).toString(),
                           network.value(QStringLiteral("error")).toString());
        // Listed at last: connected with the bouncer's settings as they are now
        if (m_awaitingBouncer.remove(s->logKey()) && s->state() == IrcConnection::Disconnected) {
            s->applyConfig(networkConfig(bouncer, s->config()));
            s->connection()->open();
        }
    }
    if (!m_networkToShow.isEmpty()) {
        if (IrcSession *s = sessionForLogKey(m_networkToShow)) {
            m_networkToShow.clear();
            setCurrentBuffer(s->serverBuffer());
        }
    }
    scheduleSave();
}

void ClientController::showNetwork(IrcSession *bouncer, const QString &id)
{
    for (IrcSession *s : networksOf(bouncer)) {
        if (s->bouncerNetwork() == id) {
            setCurrentBuffer(s->serverBuffer());
            return;
        }
    }
    // Not listed yet
    m_networkToShow = bouncer->logKey() + u'/' + id;
}

bool ClientController::connectWhenRead(IrcSession *session)
{
    if (!m_secrets->isReading(session->logKey()))
        return false;
    m_connectWhenLoaded.insert(session->logKey());
    return true;
}

void ClientController::connectServer(IrcSession *session)
{
    if (!session)
        return;
    // A network of a bouncer: with the bouncer's settings as they are now
    if (IrcSession *bouncer = bouncerOf(session)) {
        session->applyConfig(networkConfig(bouncer, session->config()));
        session->connection()->open();
        return;
    }
    // A bouncer: its networks too, once it lists them
    for (IrcSession *network : networksOf(session)) {
        if (network->state() == IrcConnection::Disconnected)
            m_awaitingBouncer.insert(network->logKey());
    }
    if (!connectWhenRead(session))
        session->connection()->open();
    syncBouncer(session);
}

void ClientController::disconnectServer(IrcSession *session)
{
    if (!session)
        return;
    // A bouncer: its networks too
    for (IrcSession *network : networksOf(session)) {
        m_awaitingBouncer.remove(network->logKey());
        network->connection()->close();
    }
    session->connection()->close();
}

void ClientController::reconnectServer(IrcSession *session)
{
    if (!session)
        return;
    if (IrcSession *bouncer = bouncerOf(session)) {
        session->applyConfig(networkConfig(bouncer, session->config()));
        session->connection()->reconnect();
        return;
    }
    if (connectWhenRead(session))
        return;
    session->connection()->reconnect();
    // A bouncer: its networks connected again too, with its settings
    for (IrcSession *network : networksOf(session)) {
        if (network->state() != IrcConnection::Disconnected) {
            network->applyConfig(networkConfig(session, network->config()));
            network->connection()->reconnect();
        }
    }
}

void ClientController::setAllCollapsed(bool collapsed)
{
    for (IrcSession *s : std::as_const(m_sessions))
        s->setCollapsed(collapsed);
}

void ClientController::setTheme(const QString &scheme, const QVariantMap &colors)
{
    IrcFormatter::ThemeColors theme;
    const auto color = [&colors](const char *key, QString &value) {
        const QColor c = colors.value(QLatin1String(key)).value<QColor>();
        if (c.isValid())
            value = c.name();
    };
    color("link", theme.link);
    color("code", theme.code);
    color("codeBackground", theme.codeBackground);
    color("text", theme.text);
    color("background", theme.background);
    color("match", theme.match);
    color("matchBackground", theme.matchBackground);
    if (!(theme == IrcFormatter::themeColors())) {
        IrcFormatter::setThemeColors(theme);
        for (IrcSession *s : std::as_const(m_sessions)) {
            s->serverBuffer()->messages()->refreshHtml();
            for (Buffer *b : s->buffers())
                b->messages()->refreshHtml();
        }
        m_logSearch->results()->refreshHtml();
        m_logSearch->context()->refreshHtml();
        m_mentions->results()->refreshHtml();
        m_mentions->context()->refreshHtml();
        m_links->results()->refreshHtml();
        m_links->context()->refreshHtml();
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // The title bar in the same colors (Windows)
    QStyleHints *hints = QGuiApplication::styleHints();
    if (scheme == QLatin1String("dark"))
        hints->setColorScheme(Qt::ColorScheme::Dark);
    else if (scheme == QLatin1String("light"))
        hints->setColorScheme(Qt::ColorScheme::Light);
    else
        hints->unsetColorScheme();
#else
    Q_UNUSED(scheme)
#endif
}

void ClientController::sendInput(const QString &text, Buffer *buffer)
{
    // The formatting is written with markers in the input; the conversation
    // shown, unless it is one of a window of its own
    Buffer *b = buffer ? buffer : m_current.data();
    if (b && b->session())
        b->session()->sendInput(b, IrcFormatter::fromMarkers(text));
}

void ClientController::noteInput(const QString &text, Buffer *buffer)
{
    Buffer *b = buffer ? buffer : m_current.data();
    if (b && b->session())
        b->session()->noteInput(b, IrcFormatter::fromMarkers(text));
}

void ClientController::showApart(Buffer *buffer, bool shown)
{
    if (buffer)
        buffer->setShownApart(shown);
}

void ClientController::readApart(Buffer *buffer)
{
    if (buffer && buffer->isShownApart() && buffer->session())
        buffer->session()->markRead(buffer);
}

QVariantMap ClientController::outgoing(const QString &text, Buffer *buffer) const
{
    Buffer *b = buffer ? buffer : m_current.data();
    if (!b || !b->session())
        return {{QStringLiteral("lines"), 0}, {QStringLiteral("messages"), 0}};
    const IrcSession::Outgoing out = b->session()->outgoing(b, IrcFormatter::fromMarkers(text));
    return {{QStringLiteral("lines"), out.lines}, {QStringLiteral("messages"), out.messages}};
}

void ClientController::runCommand(Buffer *buffer, const QString &text)
{
    if (buffer)
        buffer->session()->sendInput(buffer, text);
}

QString ClientController::toMarkers(const QString &text) const
{
    return IrcFormatter::toMarkers(text);
}

QString ClientController::fromMarkers(const QString &text) const
{
    return IrcFormatter::fromMarkers(text);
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

void ClientController::openQueryOn(IrcSession *session, const QString &nick)
{
    if (!session || !m_sessions.contains(session) || nick.isEmpty())
        return;
    setCurrentBuffer(session->ensureBuffer(nick, Buffer::Query));
}

bool ClientController::isFriend(const QString &nick) const
{
    return m_friends.contains(nick.trimmed(), Qt::CaseInsensitive);
}

bool ClientController::addFriend(const QString &nick)
{
    const QString friendNick = nick.trimmed();
    if (!IrcConnection::isWatchable(friendNick) || isFriend(friendNick))
        return false;
    m_friends.append(friendNick);
    for (IrcSession *s : std::as_const(m_sessions))
        s->setFriends(m_friends);
    emit friendsChanged();
    scheduleSave();
    return true;
}

bool ClientController::removeFriend(const QString &nick)
{
    if (m_friends.removeIf([&](const QString &n) { return n.compare(nick.trimmed(), Qt::CaseInsensitive) == 0; }) == 0)
        return false;
    for (IrcSession *s : std::as_const(m_sessions))
        s->setFriends(m_friends);
    emit friendsChanged();
    scheduleSave();
    return true;
}

QVariantList ClientController::friendList() const
{
    QVariantList list;
    for (const QString &nick : m_friends) {
        QStringList online, offline;
        IrcSession *where = nullptr;
        for (IrcSession *s : m_sessions) {
            const int presence = s->presenceOf(nick);
            if (presence == IrcConnection::Online) {
                online << s->name();
                if (!where)
                    where = s;
            } else if (presence == IrcConnection::Offline) {
                offline << s->name();
            }
        }
        list.append(QVariantMap{
            {QStringLiteral("nick"), nick},
            {QStringLiteral("online"), online},
            {QStringLiteral("offline"), offline},
            {QStringLiteral("session"), QVariant::fromValue(where)},
        });
    }
    return list;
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

void ClientController::setNotifyLevel(Buffer *buffer, int level)
{
    if (!buffer || buffer->type() == Buffer::Server || level < Buffer::NotifyDefault || level > Buffer::NotifyNothing)
        return;
    auto chosen = Buffer::NotifyLevel(level);
    // Left to the settings, and to their changes
    if (chosen == Buffer::effectiveLevel(Buffer::NotifyDefault, buffer->type() == Buffer::Query,
                                         m_notifier->mentions(), m_notifier->privateMessages()))
        chosen = Buffer::NotifyDefault;
    buffer->session()->setNotifyLevel(buffer, chosen);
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
    // Before the sessions, which connect as they say
    m_sts.load(settings);
    if (!m_aliases) {
        m_aliases = new Aliases(this);
        connect(m_aliases, &Aliases::changed, this, &ClientController::scheduleSave);
        connect(m_aliases, &Aliases::changed, this, &ClientController::aliasesChanged);
    }
    {
        const QSignalBlocker quiet(m_aliases);
        m_aliases->load(settings);
    }
    emit aliasesChanged();
    // Before the sessions, which follow them. Written "alice,bob"; a list
    // edited by hand (alice, bob) reads as several values
    for (const QString &value : settings.value(QStringLiteral("friends/nicks")).toStringList()) {
        for (const QString &nick : value.split(u',', Qt::SkipEmptyParts)) {
            if (IrcConnection::isWatchable(nick.trimmed()) && !isFriend(nick))
                m_friends.append(nick.trimmed());
        }
    }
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

    for (const QVariantMap &c : configs) {
        const ServerConfig config = configFromMap(c);
        // A network of a bouncer, after it: its settings, and connected once
        // the bouncer lists its networks
        if (!config.bouncer.isEmpty()) {
            const IrcSession *bouncer = sessionForLogKey(config.bouncer);
            if (!bouncer || !bouncer->bouncerKey().isEmpty() || config.connection.bouncerNetwork.isEmpty())
                continue;
            if (createSession(networkConfig(bouncer, config), false) && config.autoConnect)
                m_awaitingBouncer.insert(config.logKey);
            continue;
        }
        // Secrets in the keychain: the server connects once they are read,
        // and not without them
        const bool ready = m_secrets->load(config.logKey, secretsOf(config), c.value(QStringLiteral("keychain")).toBool());
        const QString error = m_secrets->readError(config.logKey);
        IrcSession *s = createSession(config, ready && error.isEmpty());
        if (!s)
            continue;
        if (!ready && config.autoConnect)
            m_connectWhenLoaded.insert(config.logKey);
        if (!error.isEmpty())
            reportUnreadSecrets(s, error, config.autoConnect);
    }
}

QVariantList ClientController::languages() const
{
    QVariantList out;
    for (const QString &code : Language::available())
        out << QVariantMap{{QStringLiteral("code"), code}, {QStringLiteral("name"), Language::nativeName(code)}};
    return out;
}

QString ClientController::systemLanguageName() const
{
    return Language::nativeName(Language::systemLanguage());
}

void ClientController::setLanguage(const QString &setting)
{
    if (Language::resolve(setting) == Language::current())
        return;
    Language::apply(setting);
    // The bindings that use qsTr() are evaluated again
    if (QQmlEngine *engine = qmlEngine(this))
        engine->retranslate();
    emit languageChanged();
}

void ClientController::markCurrentRead(bool away)
{
    // Gone to the background: only what came before, not told yet
    if (away && !m_readTimer.isActive())
        return;
    m_readTimer.stop();
    if (!m_current || (!away && QGuiApplication::applicationState() != Qt::ApplicationActive))
        return;
    m_current->session()->markRead(m_current);
}

void ClientController::readElsewhere(Buffer *buffer, const QDateTime &time)
{
    scheduleMentionCount();
    // Shown while the window is in the background (Buffer::markReadUpTo
    // leaves it): the "new messages" line goes after what was read, and
    // what was meant for the user there no longer counts
    if (buffer != m_current || QGuiApplication::applicationState() == Qt::ApplicationActive)
        return;
    buffer->messages()->markReadUpTo(time);
    if (m_unseenInCurrent > 0) {
        const bool privateConversation = buffer->type() == Buffer::Query;
        const int unseen = buffer->messages()->countAfter(time, [this, buffer, privateConversation](const MessageLine &l) {
            return Buffer::isSpokenByOthers(l)
                   && Buffer::wants(buffer->notifyLevel(), privateConversation, l.highlight, m_notifier->mentions(),
                                    m_notifier->privateMessages());
        });
        m_unseenInCurrent = qMin(m_unseenInCurrent, unseen);
    }
}

void ClientController::applyAway()
{
    const bool away = m_away->isAway() && m_away->isEnabled();
    const QString message = m_away->awayMessage();
    for (IrcSession *s : std::as_const(m_sessions)) {
        s->setDefaultAwayMessage(message);
        s->setAutoAway(away, message);
    }
}

void ClientController::scheduleMentionCount()
{
    if (m_mentionCountScheduled)
        return;
    m_mentionCountScheduled = true;
    QMetaObject::invokeMethod(this, &ClientController::updateMentionCount, Qt::QueuedConnection);
}

void ClientController::updateMentionCount()
{
    m_mentionCountScheduled = false;
    QList<MentionBadge::Unread> conversations;
    for (const IrcSession *s : std::as_const(m_sessions)) {
        const Buffer *console = s->serverBuffer();
        conversations << MentionBadge::Unread{false, console->allUnreadCount(), console->highlightCount()};
        for (const Buffer *b : s->buffers()) {
            conversations << MentionBadge::Unread{b->type() == Buffer::Query, b->allUnreadCount(), b->highlightCount(),
                                                  b->notifyLevel()};
        }
    }
    const int count = MentionBadge::count(conversations, m_notifier->mentions(), m_notifier->privateMessages())
                      + m_unseenInCurrent;
    if (count != m_mentionCount) {
        m_mentionCount = count;
        emit mentionCountChanged();
    }
    const qint64 badge = m_notifier->badge() ? count : 0;
    if (badge != m_badge && !m_shutdown) {
        m_badge = badge;
        qGuiApp->setBadgeNumber(badge);
    }
}

QString ClientController::keychainName() const
{
    return m_secrets->keychainAvailable() ? SecretStore::keychainName() : QString();
}

void ClientController::forgetSecrets(IrcSession *session)
{
    if (!session || !m_sessions.contains(session))
        return;
    m_secrets->forget(session->logKey());
    session->setSecrets({}, {}, {}, {});
}

void ClientController::trustCertificate(IrcSession *session, const QString &fingerprint)
{
    if (!session || !m_sessions.contains(session) || fingerprint.isEmpty())
        return;
    // A network of a bouncer has the bouncer's certificate
    if (IrcSession *bouncer = bouncerOf(session))
        session = bouncer;
    session->trustCertificate(fingerprint);
    saveSettings();
    connectServer(session);
}

void ClientController::forgetCertificates(IrcSession *session)
{
    if (!session || !m_sessions.contains(session))
        return;
    session->forgetCertificates();
    saveSettings();
}

QVariantMap ClientController::clientCertificateInfo(const QString &path) const
{
    const ClientCertificate own = ClientCertificate::load(path.trimmed());
    QVariantMap info = own.certificate.isNull() ? QVariantMap() : CertificateInfo::describe(own.certificate);
    info.insert(QStringLiteral("error"), own.error);
    return info;
}

QString ClientController::localPath(const QUrl &url) const
{
    return QDir::toNativeSeparators(url.toLocalFile());
}

void ClientController::scheduleSave()
{
    if (!m_shutdown)
        m_saveTimer.start();
}

void ClientController::saveSettings() const
{
    QSettings settings(settingsFile(), QSettings::IniFormat);
    // Written anew: nothing is left of the servers removed, nor of the
    // secrets that went to the keychain
    m_sts.save(settings);
    if (m_aliases)
        m_aliases->save(settings);
    settings.remove(QStringLiteral("servers"));
    settings.beginWriteArray(QStringLiteral("servers"), int(m_sessions.size()));
    for (int i = 0; i < m_sessions.size(); ++i) {
        const ServerConfig config = m_sessions.at(i)->config();
        const IrcConnection::Settings &c = config.connection;
        settings.setArrayIndex(i);
        settings.setValue(QStringLiteral("name"), config.name);
        // A network of a bouncer: what is its own, the rest is the bouncer's
        if (!config.bouncer.isEmpty()) {
            settings.setValue(QStringLiteral("bouncer"), config.bouncer);
            settings.setValue(QStringLiteral("bouncerNetwork"), c.bouncerNetwork);
            settings.setValue(QStringLiteral("channels"), c.autojoin.join(u','));
            settings.setValue(QStringLiteral("ignores"), config.ignores.join(u'\n'));
            settings.setValue(QStringLiteral("logKey"), config.logKey);
            settings.setValue(QStringLiteral("autoConnect"), config.autoConnect);
            settings.setValue(QStringLiteral("collapsed"), config.collapsed);
            const QStringList levels = IrcSession::formatNotifyLevels(config.notifyLevels);
            if (!levels.isEmpty())
                settings.setValue(QStringLiteral("notifications"), levels.join(u','));
            continue;
        }
        settings.setValue(QStringLiteral("host"), c.host);
        settings.setValue(QStringLiteral("port"), c.port);
        settings.setValue(QStringLiteral("tls"), c.tls);
        settings.setValue(QStringLiteral("nick"), c.nick);
        settings.setValue(QStringLiteral("user"), c.user);
        settings.setValue(QStringLiteral("realName"), c.realName);
        settings.setValue(QStringLiteral("saslUser"), c.saslUser);
        if (m_secrets->inKeychain(config.logKey)) {
            settings.setValue(QStringLiteral("keychain"), true);
        } else {
            // No keychain, or it refused them: in plain text, as before
            if (!c.password.isEmpty())
                settings.setValue(QStringLiteral("password"), c.password);
            if (!c.saslPassword.isEmpty())
                settings.setValue(QStringLiteral("saslPassword"), c.saslPassword);
            if (!config.commands.isEmpty())
                settings.setValue(QStringLiteral("commands"), config.commands.join(u'\n'));
            if (!c.proxy.password.isEmpty())
                settings.setValue(QStringLiteral("proxyPassword"), c.proxy.password);
        }
        settings.setValue(QStringLiteral("channels"), c.autojoin.join(u','));
        if (!c.trustedCertificates.isEmpty())
            settings.setValue(QStringLiteral("trustedCertificates"), c.trustedCertificates.join(u','));
        if (!c.clientCertificate.isEmpty())
            settings.setValue(QStringLiteral("clientCertificate"), c.clientCertificate);
        if (c.proxy.type != IrcConnection::Settings::Proxy::None) {
            settings.setValue(QStringLiteral("proxyType"), IrcConnection::Settings::Proxy::nameOf(c.proxy.type));
            settings.setValue(QStringLiteral("proxyHost"), c.proxy.host);
            settings.setValue(QStringLiteral("proxyPort"), c.proxy.port);
            if (!c.proxy.user.isEmpty())
                settings.setValue(QStringLiteral("proxyUser"), c.proxy.user);
        }
        if (!c.encoding.isUtf8())
            settings.setValue(QStringLiteral("encoding"), c.encoding.name());
        settings.setValue(QStringLiteral("ignores"), config.ignores.join(u'\n'));
        settings.setValue(QStringLiteral("logKey"), config.logKey);
        settings.setValue(QStringLiteral("autoConnect"), config.autoConnect);
        settings.setValue(QStringLiteral("collapsed"), config.collapsed);
        const QStringList notifyLevels = IrcSession::formatNotifyLevels(config.notifyLevels);
        if (!notifyLevels.isEmpty())
            settings.setValue(QStringLiteral("notifications"), notifyLevels.join(u','));
    }
    settings.endArray();
    if (m_friends.isEmpty())
        settings.remove(QStringLiteral("friends"));
    else
        settings.setValue(QStringLiteral("friends/nicks"), m_friends.join(u','));
}

void ClientController::shutdown()
{
    if (m_shutdown)
        return;
    m_shutdown = true;
    m_saveTimer.stop();
    // What the keychain still has to do (a password just changed), for a
    // few seconds at most: it may be waiting for the user
    if (m_secretStore->pending() > 0) {
        QEventLoop loop;
        connect(m_secretStore, &SecretStore::idle, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    saveSettings();
    // Their "unload" handlers, while the networks are still there
    m_scripts->stop();
    // What came in sight of the user last, before the connections close
    markCurrentRead(true);
    for (IrcSession *s : std::as_const(m_sessions))
        s->connection()->close(QStringLiteral("adIRC"));
}
