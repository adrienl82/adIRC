// SPDX-License-Identifier: GPL-3.0-or-later
#include "kvircconfig.h"

#include "ignorelist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>

namespace {

// A KVIrc configuration file (KviConfigurationFile): "[group]" then
// "key=value" lines, "#" for comments, in UTF-8. Group names, keys and
// values have some of their bytes written as %HH (a space in a value as
// %20). Keys before any group are in the group "KVIrc".
class KvcFile
{
public:
    explicit KvcFile(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return;
        m_found = true;
        QString group = QStringLiteral("KVIrc");
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (QByteArray line : lines) {
            while (!line.isEmpty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
                line.chop(1);
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            if (line.startsWith('[') && line.endsWith(']')) {
                group = decoded(line.mid(1, line.size() - 2));
                if (!m_groups.contains(group))
                    m_order << group;
                m_groups[group];
                continue;
            }
            const qsizetype equals = line.indexOf('=');
            if (equals <= 0)
                continue;
            qsizetype start = equals + 1;
            while (start < line.size() && (line.at(start) == ' ' || line.at(start) == '\t'))
                ++start;
            if (!m_groups.contains(group))
                m_order << group;
            m_groups[group].insert(decoded(line.left(equals)), decoded(line.mid(start)));
        }
    }

    bool found() const { return m_found; }
    // In the file's order
    QStringList groups() const { return m_order; }
    QHash<QString, QString> group(const QString &name) const { return m_groups.value(name); }
    QString value(const QString &group, const QString &key) const { return m_groups.value(group).value(key); }

    // Only "true" is true, whatever its case
    static bool isTrue(const QString &value) { return value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0; }

    // A string list: its items joined by ",\[ITEM],"
    static QStringList items(const QString &value)
    {
        QStringList out;
        for (const QString &item : value.split(QStringLiteral(",\\[ITEM],"), Qt::SkipEmptyParts)) {
            if (!item.trimmed().isEmpty())
                out << item.trimmed();
        }
        return out;
    }

private:
    static QString decoded(const QByteArray &bytes) { return QString::fromUtf8(QByteArray::fromPercentEncoding(bytes)); }

    bool m_found = false;
    QStringList m_order;
    QHash<QString, QHash<QString, QString>> m_groups;
};

// The commands of a KVIrc script (on connect, on login), as KVS reads them:
// one per line, or separated by ";" out of quotes ("\;" is one), a "\" at
// the end of a line going on with the next; the comments ("#" and "//" to
// the end of the line, "/* */") where a command would start
QStringList scriptCommands(const QString &script)
{
    QStringList out;
    QString command;
    bool quoted = false;
    auto finish = [&] {
        if (!command.trimmed().isEmpty())
            out << command.trimmed();
        command.clear();
        quoted = false;
    };
    const qsizetype size = script.size();
    for (qsizetype i = 0; i < size; ++i) {
        const QChar c = script.at(i);
        const QChar next = i + 1 < size ? script.at(i + 1) : QChar();
        if (command.trimmed().isEmpty() && (c == u'#' || (c == u'/' && next == u'/'))) {
            while (i + 1 < size && script.at(i + 1) != u'\n')
                ++i;
            command.clear();
            continue;
        }
        if (command.trimmed().isEmpty() && c == u'/' && next == u'*') {
            const qsizetype end = script.indexOf(QLatin1String("*/"), i + 2);
            i = end < 0 ? size : end + 1;
            command.clear();
            continue;
        }
        if (c == u'\\' && next == u';') {
            command += next;
            ++i;
            continue;
        }
        if (c == u'\\' && (next == u'\n' || next == u'\r')) {
            ++i;
            if (next == u'\r' && i + 1 < size && script.at(i + 1) == u'\n')
                ++i;
            continue;
        }
        if (c == u'\n' || c == u'\r' || (c == u';' && !quoted)) {
            finish();
            continue;
        }
        if (c == u'"')
            quoted = !quoted;
        command += c;
    }
    finish();
    return out;
}

// What only KVIrc's script runs: its functions and variables ($chan,
// %name; $me is adIRC's too), its blocks, if(...) and the like, its
// modules' commands (dcc.send)
bool kvsOnly(const QString &command)
{
    const QString name = command.section(u' ', 0, 0);
    return ClientConfig::usesScript(command) || command.contains(u'{') || command.contains(u'}')
           || name.contains(u'(') || name.contains(u'.');
}

// The commands of a script, those adIRC can run; how many there were
int addCommands(ClientConfig::Network &n, const QString &script)
{
    const QStringList commands = scriptCommands(script);
    for (const QString &command : commands) {
        if (ClientConfig::holdsPassword(command))
            ++n.commandsLeftOut;
        else if (kvsOnly(command))
            ++n.scriptedCommandsLeftOut;
        else
            n.commands << command;
    }
    return int(commands.size());
}

// The channels to join: "#channel" or "#channel:key", items of a string
// list (or of a list with commas, as older versions wrote it); "#" added
// when the name has no channel prefix, as KVIrc does
void addChannels(ClientConfig::Network &n, const QString &list)
{
    for (const QString &part : list.split(u',', Qt::SkipEmptyParts)) {
        const QString item = part.trimmed();
        if (item.isEmpty() || item == QLatin1String("\\[ITEM]"))
            continue;
        QString channel = item.section(u':', 0, 0).trimmed();
        const bool keyed = !item.section(u':', 1).trimmed().isEmpty();
        if (channel.isEmpty())
            continue;
        if (!QStringView(u"#&+!").contains(channel.front()))
            channel.prepend(u'#');
        if (n.channels.contains(channel, Qt::CaseInsensitive)
            || n.keyedChannelsLeftOut.contains(channel, Qt::CaseInsensitive))
            continue;
        (keyed ? n.keyedChannelsLeftOut : n.channels) << channel;
    }
}

QString firstOf(std::initializer_list<QString> values)
{
    for (const QString &v : values) {
        if (!v.trimmed().isEmpty())
            return v.trimmed();
    }
    return {};
}

// The identity whose commands KVIrc runs on connecting, whatever the
// server or the network names (KviIrcContext::connectToCurrentServer()):
// the default one, else the first; one needs a nick
QHash<QString, QString> defaultIdentity(const KvcFile &identities)
{
    const QString kvirc = QStringLiteral("KVIrc");
    auto valid = [&](const QString &id) {
        return !id.isEmpty() && id != kvirc && !identities.value(id, QStringLiteral("NickName")).isEmpty();
    };
    const QString chosen = identities.value(kvirc, QStringLiteral("DefaultIdentity"));
    if (valid(chosen))
        return identities.group(chosen);
    for (const QString &id : identities.groups()) {
        if (valid(id))
            return identities.group(id);
    }
    return {};
}

// The keys "prefix0", "prefix1"... of a group, in their order
QStringList numbered(const QHash<QString, QString> &group, const QString &prefix)
{
    QList<std::pair<int, QString>> keys;
    for (auto it = group.cbegin(); it != group.cend(); ++it) {
        bool number = false;
        const int i = it.key().mid(prefix.size()).toInt(&number);
        if (it.key().startsWith(prefix) && number)
            keys.append({i, it.key()});
    }
    std::sort(keys.begin(), keys.end());
    QStringList out;
    for (const auto &key : std::as_const(keys))
        out << key.second;
    return out;
}

// The config folder of a local directory, or the folder itself
QString configFolder(const QString &folder)
{
    const QDir dir(folder);
    for (const QString &name : {QStringLiteral("serverdb.kvc"), QStringLiteral("main.kvc")}) {
        if (QFileInfo(dir.filePath(QStringLiteral("config/") + name)).isFile())
            return dir.filePath(QStringLiteral("config"));
    }
    return dir.path();
}

bool hasSettings(const QString &folder)
{
    const QDir config(configFolder(folder));
    return QFileInfo(config.filePath(QStringLiteral("serverdb.kvc"))).isFile()
           || QFileInfo(config.filePath(QStringLiteral("main.kvc"))).isFile();
}

} // namespace

QString KvircConfig::defaultFolder()
{
    QStringList candidates;
    // The pointer file names the local directory
#ifdef Q_OS_WIN
    QString home = qEnvironmentVariable("USERPROFILE");
    if (home.isEmpty())
        home = QDir::homePath();
    const KvcFile pointer(home + QStringLiteral("/kvirc4.ini"));
#else
    const KvcFile pointer(QDir::homePath() + QStringLiteral("/.kvirc4.rc"));
#endif
    const QString local = pointer.value(QStringLiteral("Main"), QStringLiteral("LocalKvircDirectory"));
    if (!local.isEmpty())
        candidates << QDir::fromNativeSeparators(local);
    // What its setup proposes
#ifdef Q_OS_WIN
    const QString appData = qEnvironmentVariable("APPDATA");
    if (!appData.isEmpty())
        candidates << QDir::fromNativeSeparators(appData) + QStringLiteral("/KVIrc4");
#else
    candidates << QDir::homePath() + QStringLiteral("/.config/KVIrc");
#endif
    for (const QString &c : std::as_const(candidates)) {
        if (hasSettings(c))
            return QDir::cleanPath(c);
    }
    return {};
}

ClientConfig KvircConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("kvirc");
    if (folder.trimmed().isEmpty())
        return config;
    config.folder = QDir::cleanPath(QDir(folder).absolutePath());
    const QDir dir(configFolder(folder));
    const KvcFile servers(dir.filePath(QStringLiteral("serverdb.kvc")));
    const KvcFile options(dir.filePath(QStringLiteral("main.kvc")));
    config.found = servers.found() || options.found();
    if (!config.found)
        return config;
    const KvcFile identities(dir.filePath(QStringLiteral("identities.kvc")));
    const KvcFile users(dir.filePath(QStringLiteral("reguserdb.kvc")));

    // The nick, user name and real name of the networks that have none
    const QString user = QStringLiteral("User");
    config.nick = options.value(user, QStringLiteral("stringNickname1")).trimmed();
    config.user = options.value(user, QStringLiteral("stringUsername")).trimmed();
    config.realName = options.value(user, QStringLiteral("stringRealname")).trimmed();
    const QHash<QString, QString> identity = defaultIdentity(identities);

    // The networks: a group each, its servers in keys "0_...", "1_..."
    for (const QString &group : servers.groups()) {
        const QHash<QString, QString> net = servers.group(group);
        const int count = net.value(QStringLiteral("NServers")).toInt();
        if (count <= 0)
            continue;
        auto server = [&net](int i, const char *key) { return net.value(QString::number(i) + u'_' + QLatin1String(key)); };
        ClientConfig::Network n;
        n.name = group;
        // The network's current server, else its first
        int chosen = -1;
        bool favorite = false;
        for (int i = 0; i < count; ++i) {
            const QString host = firstOf({server(i, "Hostname"), server(i, "Ip")});
            if (host.isEmpty())
                continue;
            if (!n.hosts.contains(host.toLower()))
                n.hosts << host.toLower();
            if (chosen < 0 || KvcFile::isTrue(server(i, "Current")))
                chosen = i;
            favorite = favorite || KvcFile::isTrue(server(i, "Favorite"));
        }
        if (chosen < 0)
            continue;
        n.host = firstOf({server(chosen, "Hostname"), server(chosen, "Ip")});
        const int port = server(chosen, "Port").toInt();
        n.port = port > 0 && port <= 65535 ? quint16(port) : quint16(6667);
        n.tls = KvcFile::isTrue(server(chosen, "SSL"));

        // The server's, else the network's, else the global ones
        // (KviIrcConnection::loginToIrcServer())
        const QString ownNick = firstOf({server(chosen, "Nick"), net.value(QStringLiteral("NickName"))});
        const QString ownUser = firstOf({server(chosen, "User"), net.value(QStringLiteral("UserName"))});
        const QString ownRealName = firstOf({server(chosen, "RealName"), net.value(QStringLiteral("RealName"))});
        n.nick = ownNick.isEmpty() ? config.nick : ownNick;
        n.user = ownUser.isEmpty() ? config.user : ownUser;
        n.realName = ownRealName.isEmpty() ? config.realName : ownRealName;

        addChannels(n, net.value(QStringLiteral("AutoJoinChannels")));
        addChannels(n, server(chosen, "AutoJoinChannels"));
        // On connect, then on login: the network's, the server's, the
        // identity's, as KVIrc runs them
        int ownCommands = 0;
        for (const char *key : {"OnConnectCommand", "OnLoginCommand"}) {
            ownCommands += addCommands(n, net.value(QLatin1String(key)));
            ownCommands += addCommands(n, server(chosen, key));
            addCommands(n, identity.value(QLatin1String(key)));
        }
        n.autoConnect = KvcFile::isTrue(net.value(QStringLiteral("AutoConnect")))
                        || KvcFile::isTrue(server(chosen, "AutoConnect"));

        // How it signs in: SASL (the server's), a password (the server's,
        // else the network's), NickServ's rules
        if (KvcFile::isTrue(server(chosen, "EnabledSASL"))) {
            if (server(chosen, "SaslMethod").compare(QLatin1String("EXTERNAL"), Qt::CaseInsensitive) == 0) {
                n.login = ClientConfig::Login::SaslExternal;
            } else {
                n.login = ClientConfig::Login::Sasl;
                n.saslUser = firstOf({server(chosen, "SaslNick"), n.nick});
            }
        }
        if (n.login == ClientConfig::Login::None
            && !firstOf({server(chosen, "Pass"), net.value(QStringLiteral("Pass"))}).isEmpty())
            n.login = ClientConfig::Login::ServerPassword;
        if (n.login == ClientConfig::Login::None && KvcFile::isTrue(net.value(QStringLiteral("NSEnabled")))
            && net.value(QStringLiteral("NSRules")).toInt() > 0)
            n.login = ClientConfig::Login::NickServ;

        n.used = KvcFile::isTrue(net.value(QStringLiteral("Current"))) || n.autoConnect || favorite
                 || n.login != ClientConfig::Login::None || !n.channels.isEmpty() || !n.keyedChannelsLeftOut.isEmpty()
                 || ownCommands > 0 || !ownNick.isEmpty() || !ownUser.isEmpty() || !ownRealName.isEmpty()
                 || !firstOf({server(chosen, "UserIdentityId"), net.value(QStringLiteral("UserIdentityId"))}).isEmpty();
        config.networks << n;
    }

    // The registered users: those to notify (their nicks), those ignored
    // (their masks, for what their flags say, the same as adIRC's), those
    // whose messages never highlight
    IgnoreList ignores;
    static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
    for (const QString &name : users.groups()) {
        if (name.startsWith(QLatin1String("#Group ")))
            continue;
        const QHash<QString, QString> u = users.group(name);
        for (const QString &nick : u.value(QStringLiteral("prop_notify")).split(separators, Qt::SkipEmptyParts)) {
            if (!config.friends.contains(nick, Qt::CaseInsensitive))
                config.friends << nick;
        }
        if (!KvcFile::isTrue(u.value(QStringLiteral("IgnoreEnabled"))))
            continue;
        const uint flags = u.value(QStringLiteral("IgnoreFlags")).toUInt();
        const IgnoreList::Types types = IgnoreList::Types::fromInt(int(flags & 0x3f));
        const bool highlight = flags & 0x40;
        for (const QString &key : numbered(u, QStringLiteral("mask_"))) {
            const QString mask = u.value(key).trimmed();
            if (mask.isEmpty())
                continue;
            if (types)
                ignores.add({IgnoreList::normalizedMask(mask), types});
            if (highlight && !config.highlightExceptions.contains(mask, Qt::CaseInsensitive))
                config.highlightExceptions << mask;
        }
    }
    config.ignores = ignores.toLines();

    // The highlighted words, when KVIrc uses them
    const QString ircView = QStringLiteral("IrcView");
    if (options.value(ircView, QStringLiteral("boolUseWordHighlighting")).compare(QLatin1String("false"),
                                                                                  Qt::CaseInsensitive)
        != 0) {
        for (const QString &word : KvcFile::items(options.value(ircView, QStringLiteral("stringlistHighlightWords")))) {
            if (!config.highlightWords.contains(word, Qt::CaseInsensitive))
                config.highlightWords << word;
        }
    }
    return config;
}
