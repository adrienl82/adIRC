// SPDX-License-Identifier: GPL-3.0-or-later
#include "hexchatconfig.h"

#include "ignorelist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace {

// The flags (F=) and login methods (L=) of a network, as HexChat's
// servlist.h has them
enum Flag { UseGlobal = 2, UseSsl = 4, AutoConnect = 8, Favorite = 64 };
enum LoginType {
    LoginDefault = 0,
    LoginMsgNickServ = 1,
    LoginNickServ = 2,
    LoginSasl = 6,
    LoginPass = 7,
    LoginChallengeAuth = 8,
    LoginCustom = 9,
    LoginSaslExternal = 10,
    LoginScramSha1 = 11,
    LoginScramSha256 = 12,
    LoginScramSha512 = 13,
};

// What an entry of ignore.conf ignores (type =), as in HexChat's ignore.h
enum IgnoreType { IgPrivate = 1, IgNotice = 2, IgChannel = 4, IgCtcp = 8, IgInvite = 16, IgUnignore = 32, IgDcc = 128 };

QStringList readLines(const QString &path)
{
    QStringList lines;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return lines;
    while (!file.atEnd())
        lines << QString::fromUtf8(file.readLine()).trimmed();
    return lines;
}

// "name = value" (hexchat.conf, ignore.conf)
bool splitSetting(const QString &line, QString &name, QString &value)
{
    const qsizetype equals = line.indexOf(u'=');
    if (equals <= 0)
        return false;
    name = line.left(equals).trimmed();
    value = line.mid(equals + 1).trimmed();
    return true;
}

// The lists of hexchat.conf: words separated by commas and spaces
QStringList words(const QString &text)
{
    static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
    QStringList out;
    for (const QString &word : text.split(separators, Qt::SkipEmptyParts)) {
        if (!out.contains(word, Qt::CaseInsensitive))
            out << word;
    }
    return out;
}

// HexChat names a network's log folder after it, with the characters file
// names cannot have replaced by "_"
QString folderName(const QString &network)
{
    QString out = network;
    for (QChar &c : out) {
        if (QStringView(u"\\/:*?\"<>|").contains(c))
            c = u'_';
    }
    return out.toLower();
}

// The networks with logs: logs/<network>/<channel>.log
QSet<QString> loggedNetworks(const QString &logs)
{
    QSet<QString> out;
    const QDir dir(logs);
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!QDir(dir.filePath(name)).entryList(QDir::Files).isEmpty())
            out.insert(name.toLower());
    }
    return out;
}

// A server of the list: "host", "host/port", or "host/+port" for TLS
void splitServer(const QString &server, QString *host, int *port, bool *tls)
{
    const qsizetype slash = server.lastIndexOf(u'/');
    *host = (slash < 0 ? server : server.left(slash)).trimmed();
    QString portText = slash < 0 ? QString() : server.mid(slash + 1).trimmed();
    *tls = portText.startsWith(u'+');
    if (*tls)
        portText.remove(0, 1);
    *port = portText.toInt();
}

struct RawNetwork
{
    HexChatConfig::Network network;
    QString ownNick;
    QString ownUser;
    QString ownRealName;
    QStringList servers;
    int flags = UseGlobal;
    int login = LoginDefault;
    int legacyLogin = LoginDefault; // from A= and B=
    bool hasPassword = false;
    int selected = 0;
};

// servlist.conf: "N=name" starts a network, then a line per setting
QList<HexChatConfig::Network> readNetworks(const QString &path, const HexChatConfig &config,
                                           const QSet<QString> &logged)
{
    QList<RawNetwork> raw;
    for (const QString &line : readLines(path)) {
        if (line.size() < 2 || line.at(1) != u'=')
            continue;
        const char16_t key = line.at(0).unicode();
        const QString value = line.mid(2).trimmed();
        if (key == u'N') {
            raw.append(RawNetwork());
            raw.last().network.name = value;
            continue;
        }
        if (raw.isEmpty())
            continue;
        RawNetwork &r = raw.last();
        switch (key) {
        case u'I':
            r.ownNick = value;
            break;
        case u'U':
            r.ownUser = value;
            break;
        case u'R':
            r.ownRealName = value;
            break;
        case u'P':
            // Only whether there is one
            r.hasPassword = r.hasPassword || !value.isEmpty();
            break;
        case u'A': // older HexChat: the SASL password
        case u'B': // the NickServ password
            if (!value.isEmpty()) {
                r.hasPassword = true;
                if (r.legacyLogin == LoginDefault)
                    r.legacyLogin = key == u'A' ? LoginSasl : LoginNickServ;
            }
            break;
        case u'L':
            r.login = value.toInt();
            break;
        case u'F':
            r.flags = value.toInt();
            break;
        case u'D':
            r.selected = value.toInt();
            break;
        case u'S':
            if (!value.isEmpty())
                r.servers << value;
            break;
        case u'C':
            if (value.isEmpty())
                break;
            if (HexChatConfig::holdsPassword(value))
                ++r.network.commandsLeftOut;
            else
                r.network.commands << value;
            break;
        case u'J': {
            // "#channel" or "#channel,key"
            const qsizetype comma = value.indexOf(u',');
            const QString name = (comma < 0 ? value : value.left(comma)).trimmed();
            const bool keyed = comma >= 0 && !value.mid(comma + 1).trimmed().isEmpty();
            QStringList &list = keyed ? r.network.keyedChannelsLeftOut : r.network.channels;
            if (!name.isEmpty() && !r.network.channels.contains(name, Qt::CaseInsensitive)
                && !r.network.keyedChannelsLeftOut.contains(name, Qt::CaseInsensitive))
                list << name;
            break;
        }
        default:
            break;
        }
    }

    QList<HexChatConfig::Network> networks;
    for (RawNetwork &r : raw) {
        HexChatConfig::Network &n = r.network;
        // The global nick and names, or the network's own
        const bool global = r.flags & UseGlobal;
        n.nick = !global && !r.ownNick.isEmpty() ? r.ownNick : config.nick;
        n.user = !global && !r.ownUser.isEmpty() ? r.ownUser : config.user;
        n.realName = !global && !r.ownRealName.isEmpty() ? r.ownRealName : config.realName;

        int port = 0;
        bool plus = false;
        splitServer(r.servers.value(r.selected, r.servers.value(0)), &n.host, &port, &plus);
        n.tls = plus || (r.flags & UseSsl);
        n.port = port > 0 && port <= 65535 ? quint16(port) : quint16(n.tls ? 6697 : 6667);
        for (const QString &server : std::as_const(r.servers)) {
            QString host;
            int unusedPort = 0;
            bool unusedTls = false;
            splitServer(server, &host, &unusedPort, &unusedTls);
            host = host.toLower();
            if (!host.isEmpty() && !n.hosts.contains(host))
                n.hosts << host;
        }
        n.autoConnect = r.flags & AutoConnect;

        // HexChat gives the networks of its list a login method (SASL for
        // many): it is the user's when they gave a password
        int login = r.login != LoginDefault ? r.login : r.legacyLogin;
        if (login == LoginDefault && r.hasPassword)
            login = LoginPass; // what HexChat does with a password and no method
        switch (login) {
        case LoginSasl:
        case LoginScramSha1:
        case LoginScramSha256:
        case LoginScramSha512:
            if (r.hasPassword) {
                n.login = HexChatConfig::Login::Sasl;
                n.saslUser = n.user.isEmpty() ? n.nick : n.user;
            }
            break;
        case LoginSaslExternal:
            n.login = HexChatConfig::Login::SaslExternal;
            break;
        case LoginPass:
            if (r.hasPassword)
                n.login = HexChatConfig::Login::ServerPassword;
            break;
        case LoginMsgNickServ:
        case LoginNickServ:
            if (r.hasPassword)
                n.login = HexChatConfig::Login::NickServ;
            break;
        default:
            if (r.hasPassword)
                n.login = HexChatConfig::Login::Other;
            break;
        }

        n.used = n.autoConnect || (r.flags & Favorite) || r.hasPassword || !n.commands.isEmpty()
                 || !n.channels.isEmpty() || !n.keyedChannelsLeftOut.isEmpty()
                 || n.login == HexChatConfig::Login::SaslExternal
                 || (!global && (!r.ownNick.isEmpty() || !r.ownUser.isEmpty() || !r.ownRealName.isEmpty()))
                 || logged.contains(folderName(n.name));
        if (!n.name.isEmpty() && !n.host.isEmpty())
            networks << n;
    }
    return networks;
}

// notify.conf: "nick" or "nick network,network"
QStringList readFriends(const QString &path)
{
    QStringList friends;
    for (const QString &line : readLines(path)) {
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        const QString nick = line.section(u' ', 0, 0).trimmed();
        if (!nick.isEmpty() && !friends.contains(nick, Qt::CaseInsensitive))
            friends << nick;
    }
    return friends;
}

// ignore.conf: "mask = ..." then "type = ..." for each entry
void readIgnores(const QString &path, HexChatConfig &config)
{
    static const QList<std::pair<int, IgnoreList::Type>> types{
        {IgChannel, IgnoreList::Channel}, {IgPrivate, IgnoreList::Private}, {IgNotice, IgnoreList::Notice},
        {IgCtcp, IgnoreList::Ctcp},       {IgInvite, IgnoreList::Invite},   {IgDcc, IgnoreList::Dcc},
    };
    IgnoreList list;
    QString mask;
    for (const QString &line : readLines(path)) {
        QString name;
        QString value;
        if (!splitSetting(line, name, value))
            continue;
        if (name == QLatin1String("mask")) {
            mask = value;
        } else if (name == QLatin1String("type") && !mask.isEmpty()) {
            const uint type = value.toUInt();
            if (type & IgUnignore) {
                ++config.ignoreExceptionsLeftOut;
            } else {
                IgnoreList::Types ignored;
                for (const auto &[bit, adircType] : types) {
                    if (type & bit)
                        ignored |= adircType;
                }
                if (ignored)
                    list.add({IgnoreList::normalizedMask(mask), ignored});
            }
            mask.clear();
        }
    }
    config.ignores = list.toLines();
}

} // namespace

QString HexChatConfig::defaultFolder()
{
    QStringList candidates;
#ifdef Q_OS_WIN
    candidates << qEnvironmentVariable("APPDATA") + QStringLiteral("/HexChat");
#endif
    candidates << QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/hexchat")
               << QDir::homePath() + QStringLiteral("/.config/hexchat")
               << QDir::homePath() + QStringLiteral("/.var/app/io.github.Hexchat/config/hexchat") // Flatpak
               << QDir::homePath() + QStringLiteral("/Library/Application Support/HexChat");
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c + QStringLiteral("/servlist.conf")).isFile() || QFileInfo(c + QStringLiteral("/hexchat.conf")).isFile())
            return QDir::cleanPath(c);
    }
    return {};
}

HexChatConfig HexChatConfig::read(const QString &folder)
{
    HexChatConfig config;
    if (folder.trimmed().isEmpty())
        return config;
    const QDir dir(folder);
    config.folder = QDir::cleanPath(dir.absolutePath());
    const QString servlist = dir.filePath(QStringLiteral("servlist.conf"));
    const QString settings = dir.filePath(QStringLiteral("hexchat.conf"));
    config.found = QFileInfo(servlist).isFile() || QFileInfo(settings).isFile();
    if (!config.found)
        return config;

    QHash<QString, QString> values;
    for (const QString &line : readLines(settings)) {
        QString name;
        QString value;
        if (splitSetting(line, name, value))
            values.insert(name, value);
    }
    config.nick = values.value(QStringLiteral("irc_nick1"));
    config.user = values.value(QStringLiteral("irc_user_name"));
    config.realName = values.value(QStringLiteral("irc_real_name"));
    // HexChat's own default, not a name
    if (config.realName == QLatin1String("realname"))
        config.realName.clear();
    config.highlightWords = words(values.value(QStringLiteral("irc_extra_hilight")));
    config.highlightExceptions = words(values.value(QStringLiteral("irc_no_hilight")));
    config.alwaysHighlightLeftOut = words(values.value(QStringLiteral("irc_nick_hilight")));

    config.networks = readNetworks(servlist, config, loggedNetworks(dir.filePath(QStringLiteral("logs"))));
    config.friends = readFriends(dir.filePath(QStringLiteral("notify.conf")));
    readIgnores(dir.filePath(QStringLiteral("ignore.conf")), config);
    return config;
}

bool HexChatConfig::holdsPassword(const QString &command)
{
    // Signing in (NickServ, Q, X, a bouncer, an IRC operator), HexChat's %p
    // (the network's password), or a channel joined with its key
    static const QRegularExpression secret(
        QStringLiteral(R"(%p|\b(?:identify|ident|id|login|auth|authenticate|pass|passwd|password|ghost|recover|)"
                       R"(regain|release|register|oper)\b|^/?\s*j(?:oin)?\s+\S+\s+\S)"),
        QRegularExpression::CaseInsensitiveOption);
    return secret.match(command.trimmed()).hasMatch();
}
