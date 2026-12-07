// SPDX-License-Identifier: GPL-3.0-or-later
#include "mircconfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>

namespace {

using Entries = QList<std::pair<QString, QString>>;

// An .ini file of mIRC: "[section]" then "key=value" lines. Sections and
// keys without their case; the lines of a section in their order (n0=,
// n1=... for the lists)
class Ini
{
public:
    explicit Ini(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return;
        m_found = true;
        QString section;
        for (QString line : ClientConfig::decode(file.readAll()).split(u'\n')) {
            line = line.trimmed();
            if (line.isEmpty() || line.startsWith(u';'))
                continue;
            if (line.startsWith(u'[') && line.endsWith(u']')) {
                section = line.mid(1, line.size() - 2).trimmed().toLower();
                m_sections[section];
                continue;
            }
            const qsizetype equals = line.indexOf(u'=');
            if (equals > 0)
                m_sections[section].append({line.left(equals).trimmed().toLower(), line.mid(equals + 1).trimmed()});
        }
    }

    bool found() const { return m_found; }
    bool has(const QString &section) const { return m_sections.contains(section); }
    Entries section(const QString &name) const { return m_sections.value(name); }

    QString value(const QString &section, const QString &key) const
    {
        for (const auto &[k, v] : m_sections.value(section)) {
            if (k == key)
                return v;
        }
        return {};
    }

private:
    bool m_found = false;
    QHash<QString, Entries> m_sections;
};

// The fields of a list entry, separated by commas; those in double quotes
// may have commas ("#channel,"description, with a comma",key,network,1")
QStringList fields(const QString &value)
{
    QStringList out;
    QString field;
    bool quoted = false;
    for (const QChar c : value) {
        if (c == u'"')
            quoted = !quoted;
        else if (c == u',' && !quoted) {
            out << field.trimmed();
            field.clear();
        } else
            field += c;
    }
    out << field.trimmed();
    return out;
}

QStringList commaList(const QString &text)
{
    QStringList out;
    for (const QString &item : text.split(u',', Qt::SkipEmptyParts)) {
        if (!item.trimmed().isEmpty())
            out << item.trimmed();
    }
    return out;
}

struct Server
{
    QString description;
    QString host;
    quint16 port = 6667;
    bool tls = false;
    // Something after the ports: the server's password, which mIRC encodes
    // with the login method (SASL, NickServ...) and its password
    bool password = false;
    QString group;
};

// The ports of a server: "6667", "6660-6669,7000", "+6697" for TLS, "*6697"
// for STARTTLS (a plain connection mIRC secures). The first TLS port if
// there is one, else the first
void choosePort(const QString &ports, Server *server)
{
    int plain = 0;
    int secure = 0;
    for (QString item : ports.split(u',', Qt::SkipEmptyParts)) {
        item = item.trimmed();
        const bool tls = item.startsWith(u'+');
        if (tls || item.startsWith(u'*'))
            item.remove(0, 1);
        const int port = item.section(u'-', 0, 0).trimmed().toInt();
        if (port <= 0 || port > 65535)
            continue;
        if (tls && secure == 0)
            secure = port;
        else if (!tls && plain == 0)
            plain = port;
    }
    server->tls = secure > 0;
    server->port = quint16(secure > 0 ? secure : plain > 0 ? plain : 6667);
}

// A server of the list, as servers.ini and [mirc] host= have it:
// "DescriptionSERVER:host:ports[:password]GROUP:network"
bool parseServer(const QString &entry, Server *server)
{
    const qsizetype at = entry.indexOf(QLatin1String("SERVER:"));
    if (at < 0)
        return false;
    server->description = entry.left(at).trimmed();
    QString rest = entry.mid(at + 7);
    const qsizetype groupAt = rest.indexOf(QLatin1String("GROUP:"));
    if (groupAt >= 0) {
        // Without what newer versions may add after it
        server->group = rest.mid(groupAt + 6).section(u',', 0, 0).trimmed();
        rest.truncate(groupAt);
    }
    const qsizetype colon = rest.indexOf(u':');
    server->host = (colon < 0 ? rest : rest.left(colon)).trimmed();
    const QString after = colon < 0 ? QString() : rest.mid(colon + 1);
    const qsizetype second = after.indexOf(u':');
    choosePort(second < 0 ? after : after.left(second), server);
    // Only whether there is one
    server->password = second >= 0 && !after.mid(second + 1).trimmed().isEmpty();
    return !server->host.isEmpty();
}

// The nick of a notify list entry: "nick", "nickNOTE:note",
// "nickWAVE:sound" (a nick has no colon)
QString notifyNick(const QString &entry)
{
    const qsizetype colon = entry.indexOf(u':');
    if (colon < 0)
        return entry.trimmed();
    QString nick = entry.left(colon);
    if (nick.endsWith(QLatin1String("NOTE")) || nick.endsWith(QLatin1String("WAVE"))) {
        nick.chop(4);
    } else {
        // A field adIRC does not know: its name in capitals
        while (!nick.isEmpty() && nick.back().isUpper())
            nick.chop(1);
    }
    return nick.trimmed();
}

struct RawNetwork
{
    ClientConfig::Network network;
    bool current = false;     // where mIRC last connected
    bool password = false;    // one of its servers has one
    bool ownCommands = false; // Perform has some for it
    bool ownChannels = false; // favorites to join on it
};

class Networks
{
public:
    // The network of a server: its group, or the server alone
    RawNetwork &of(const Server &server)
    {
        const QString name = !server.group.isEmpty()         ? server.group
                             : !server.description.isEmpty() ? server.description
                                                             : server.host;
        RawNetwork *r = find(name);
        if (!r) {
            m_raw.append(RawNetwork());
            r = &m_raw.last();
            r->network.name = name;
            r->network.host = server.host;
            r->network.port = server.port;
            r->network.tls = server.tls;
            m_index.insert(name.toLower(), m_raw.size() - 1);
        }
        const QString host = server.host.toLower();
        if (!r->network.hosts.contains(host))
            r->network.hosts << host;
        r->password = r->password || server.password;
        return *r;
    }

    RawNetwork *find(const QString &name)
    {
        const auto it = m_index.constFind(name.toLower());
        return it == m_index.cend() ? nullptr : &m_raw[*it];
    }

    RawNetwork *withHost(const QString &host)
    {
        for (RawNetwork &r : m_raw) {
            if (r.network.hosts.contains(host.toLower()))
                return &r;
        }
        return nullptr;
    }

    QList<RawNetwork> &all() { return m_raw; }

private:
    QList<RawNetwork> m_raw;
    QHash<QString, qsizetype> m_index;
};

// A file named in mirc.ini's [files] ("servers=script\servers.ini"), from
// mIRC's folder, or its default one
QString fileOf(const Ini &mirc, const QDir &dir, const QString &key, const QString &fallback)
{
    QString name = mirc.value(QStringLiteral("files"), key);
    name.replace(u'\\', u'/');
    return dir.filePath(name.isEmpty() ? fallback : name);
}

// A Perform command: left out if it holds a password or uses mIRC's
// identifiers; "//command" (mIRC evaluates it) as "/command"
void addCommand(ClientConfig::Network &n, QString command)
{
    command = command.trimmed();
    while (command.startsWith(QLatin1String("//")))
        command.remove(0, 1);
    if (command.isEmpty() || command == QLatin1String("/"))
        return;
    if (ClientConfig::holdsPassword(command))
        ++n.commandsLeftOut;
    else if (ClientConfig::usesScript(command))
        ++n.scriptedCommandsLeftOut;
    else
        n.commands << command;
}

void addChannel(ClientConfig::Network &n, const QString &channel, bool keyed)
{
    if (n.channels.contains(channel, Qt::CaseInsensitive) || n.keyedChannelsLeftOut.contains(channel, Qt::CaseInsensitive))
        return;
    (keyed ? n.keyedChannelsLeftOut : n.channels) << channel;
}

} // namespace

QString MircConfig::defaultFolder()
{
    QStringList candidates;
#ifdef Q_OS_WIN
    // A mirc.ini in mIRC's program folder is used first (a portable
    // install, older versions), then the one in the user's application data
    for (const char *variable : {"ProgramFiles(x86)", "ProgramFiles", "ProgramW6432"}) {
        const QString programs = qEnvironmentVariable(variable);
        if (!programs.isEmpty())
            candidates << programs + QStringLiteral("/mIRC");
    }
    const QString appData = qEnvironmentVariable("APPDATA");
    if (!appData.isEmpty())
        candidates << appData + QStringLiteral("/mIRC");
#endif
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c + QStringLiteral("/mirc.ini")).isFile())
            return QDir::cleanPath(c);
    }
    return {};
}

ClientConfig MircConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("mirc");
    if (folder.trimmed().isEmpty())
        return config;
    const QDir dir(folder);
    config.folder = QDir::cleanPath(dir.absolutePath());
    const Ini mirc(dir.filePath(QStringLiteral("mirc.ini")));
    config.found = mirc.found();
    if (!config.found)
        return config;

    // The nick, the full name, and the user name: identd's when it is on,
    // else the email address's
    const QString section = QStringLiteral("mirc");
    config.nick = mirc.value(section, QStringLiteral("nick"));
    config.realName = mirc.value(section, QStringLiteral("user"));
    const QString identd = mirc.value(QStringLiteral("ident"), QStringLiteral("userid"));
    const bool identdOn = mirc.value(QStringLiteral("ident"), QStringLiteral("active")) == QLatin1String("yes");
    config.user = identdOn && !identd.isEmpty() ? identd : mirc.value(section, QStringLiteral("email")).section(u'@', 0, 0);
    config.user = config.user.trimmed().section(u' ', 0, 0);

    // The server list
    Networks networks;
    const Ini servers(fileOf(mirc, dir, QStringLiteral("servers"), QStringLiteral("servers.ini")));
    for (const auto &[key, value] : servers.section(QStringLiteral("servers"))) {
        Server server;
        if (parseServer(value, &server))
            networks.of(server);
    }
    // Where mIRC last connected: its server, even when not in the list
    Server current;
    if (parseServer(mirc.value(section, QStringLiteral("host")), &current)) {
        RawNetwork *r = !current.group.isEmpty() ? networks.find(current.group) : networks.withHost(current.host);
        if (!r)
            r = &networks.of(current);
        r->current = true;
        r->network.host = current.host;
        r->network.port = current.port;
        r->network.tls = current.tls;
        if (!r->network.hosts.contains(current.host.toLower()))
            r->network.hosts << current.host.toLower();
    }
    QList<RawNetwork> &all = networks.all();
    for (RawNetwork &r : all) {
        r.network.nick = config.nick;
        r.network.user = config.user;
        r.network.realName = config.realName;
    }

    // Perform: "All Networks,command" or "network,command"
    const Ini perform(dir.filePath(QStringLiteral("perform.ini")));
    const Entries performed = perform.has(QStringLiteral("perform")) ? perform.section(QStringLiteral("perform"))
                                                                      : mirc.section(QStringLiteral("perform"));
    for (const auto &[key, value] : performed) {
        const qsizetype comma = value.indexOf(u',');
        if (comma <= 0)
            continue;
        const QString network = value.left(comma).trimmed();
        const QString command = value.mid(comma + 1);
        if (network.compare(QLatin1String("All Networks"), Qt::CaseInsensitive) == 0) {
            for (RawNetwork &r : all)
                addCommand(r.network, command);
        } else if (RawNetwork *r = networks.find(network)) {
            addCommand(r->network, command);
            r->ownCommands = true;
        }
    }

    // The favorites to join on connect: "#channel,"description",key,
    // network(s),1" (every network when none is given)
    const Ini channels(fileOf(mirc, dir, QStringLiteral("channels"), QStringLiteral("channels.ini")));
    const Entries favorites = channels.has(QStringLiteral("channels")) ? channels.section(QStringLiteral("channels"))
                                                                        : mirc.section(QStringLiteral("chanfolder"));
    for (const auto &[key, value] : favorites) {
        const QStringList f = fields(value);
        if (f.value(4) != QLatin1String("1"))
            continue;
        const bool keyed = !f.value(2).isEmpty();
        const QStringList on = commaList(f.value(3));
        for (const QString &channel : commaList(f.value(0))) {
            if (!QStringView(u"#&+!").contains(channel.front()))
                continue;
            if (on.isEmpty()) {
                for (RawNetwork &r : all)
                    addChannel(r.network, channel, keyed);
            }
            for (const QString &network : on) {
                if (RawNetwork *r = networks.find(network)) {
                    addChannel(r->network, channel, keyed);
                    r->ownChannels = true;
                }
            }
        }
    }

    for (RawNetwork &r : all) {
        ClientConfig::Network &n = r.network;
        if (r.password)
            n.login = ClientConfig::Login::Password;
        n.used = r.current || r.password || r.ownCommands || r.ownChannels;
        config.networks << n;
    }

    // The notify list
    for (const auto &[key, value] : mirc.section(QStringLiteral("notify"))) {
        const QString nick = notifyNick(value);
        if (!nick.isEmpty() && !config.friends.contains(nick, Qt::CaseInsensitive))
            config.friends << nick;
    }

    // The highlights: their words are the seventh field, between quotes.
    // $me is the nick, which adIRC highlights anyway; regular expressions
    // ("~..." or "/.../") and identifiers are left out
    for (const auto &[key, value] : mirc.section(QStringLiteral("highlight"))) {
        const QString text = fields(value).value(6).trimmed();
        if (text.isEmpty())
            continue;
        if (text.startsWith(u'~') || text.startsWith(u'/')) {
            config.highlightsLeftOut << text;
            continue;
        }
        for (const QString &word : commaList(text)) {
            if (word.compare(QLatin1String("$me"), Qt::CaseInsensitive) == 0)
                continue;
            if (word.contains(u'$') || word.contains(u'%')) {
                if (!config.highlightsLeftOut.contains(word))
                    config.highlightsLeftOut << word;
            } else if (!config.highlightWords.contains(word, Qt::CaseInsensitive)) {
                config.highlightWords << word;
            }
        }
    }
    return config;
}
