// SPDX-License-Identifier: GPL-3.0-or-later
#include "weechatconfig.h"

#include "ignorelist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <optional>
#include <utility>
#include <vector>

namespace {

// An option of a WeeChat configuration file, in its section: without a
// value (null) when it takes its default
struct Option
{
    QString section;
    QString name;
    std::optional<QString> value;
};

// A WeeChat configuration file (irc.conf, weechat.conf)
struct ConfFile
{
    bool found = false;
    // config_version, before the sections: 1 when there is none
    int version = 1;
    std::vector<Option> options;

    // The value an option has last, if it has one
    std::optional<QString> value(const QString &section, const QString &name) const
    {
        std::optional<QString> out;
        for (const Option &o : options) {
            if (o.section == section && o.name == name)
                out = o.value;
        }
        return out;
    }
};

// A value as WeeChat keeps it: the spaces at its end and the quotes around
// it removed
QString unquoted(const QString &raw)
{
    if (raw.size() <= 1)
        return raw;
    qsizetype last = raw.size() - 1;
    while (last > 0 && raw.at(last) == u' ')
        --last;
    const QChar first = raw.at(0);
    if (last > 0 && (first == u'"' || first == u'\'') && raw.at(last) == first)
        return raw.mid(1, last - 1);
    return raw.left(last + 1);
}

// A configuration file read as WeeChat reads it (config_file_read_internal):
// "[section]"; "name = value", "name" alone for a null value; "#" for a
// comment; "\" before a name that starts with "#", "[" or "\";
// config_version before the first section
ConfFile readConf(const QString &path)
{
    ConfFile conf;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return conf;
    conf.found = true;
    QString section;
    bool inSection = false;
    const QStringList lines = ClientConfig::decode(file.readAll()).split(u'\n');
    for (QString line : lines) {
        // The spaces at its start skipped, the line ended at a CR
        qsizetype start = 0;
        while (start < line.size() && line.at(start) == u' ')
            ++start;
        line.remove(0, start);
        const qsizetype cr = line.indexOf(u'\r');
        if (cr >= 0)
            line.truncate(cr);
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        if (line.startsWith(u'[') && !line.contains(u'=')) {
            const qsizetype end = line.indexOf(u']');
            if (end > 0) {
                section = line.mid(1, end - 1);
                inSection = true;
            }
            continue;
        }
        if (line.startsWith(u'\\'))
            line.remove(0, 1);
        Option o;
        const qsizetype equal = line.indexOf(QLatin1String(" ="));
        if (equal < 0) {
            o.name = line;
        } else {
            qsizetype last = equal - 1;
            while (last > 0 && line.at(last) == u' ')
                --last;
            o.name = line.left(last + 1);
            qsizetype from = equal + 2;
            while (from < line.size() && line.at(from) == u' ')
                ++from;
            const QString raw = line.mid(from);
            if (raw != QLatin1String("null"))
                o.value = unquoted(raw);
        }
        if (!inSection) {
            if (o.name == QLatin1String("config_version") && o.value && o.value->toInt() > 0)
                conf.version = o.value->toInt();
            continue;
        }
        o.section = section;
        conf.options.push_back(std::move(o));
    }
    return conf;
}

// A boolean as WeeChat reads it (config_boolean_true, config_boolean_false),
// if the value is one
std::optional<bool> boolean(const std::optional<QString> &value)
{
    static const QStringList yes{QStringLiteral("on"),   QStringLiteral("yes"), QStringLiteral("y"),
                                 QStringLiteral("true"), QStringLiteral("t"),   QStringLiteral("1")};
    static const QStringList no{QStringLiteral("off"),   QStringLiteral("no"), QStringLiteral("n"),
                                QStringLiteral("false"), QStringLiteral("f"),  QStringLiteral("0")};
    if (value && yes.contains(*value))
        return true;
    if (value && no.contains(*value))
        return false;
    return std::nullopt;
}

// A value WeeChat evaluates (${username}, ${sec.data.name}...): unknown
// here
QString literal(const QString &value)
{
    return value.contains(QLatin1String("${")) ? QString() : value.trimmed();
}

// The servers of irc.conf ("name.option" in [server]) and their options,
// each taken as WeeChat takes it: the server's own value, else
// [server_default]'s, else WeeChat's default
class IrcServers
{
public:
    explicit IrcServers(const ConfFile &conf)
        : m_version(conf.version)
    {
        for (const Option &o : conf.options) {
            if (o.section == QLatin1String("server_default")) {
                // A default is never null
                if (o.value)
                    m_defaults.insert(renamed(o.name), *o.value);
            } else if (o.section == QLatin1String("server")) {
                const qsizetype dot = o.name.lastIndexOf(u'.');
                if (dot <= 0)
                    continue;
                const QString name = o.name.left(dot);
                if (!m_options.contains(name))
                    m_names << name;
                m_options[name].insert(renamed(o.name.mid(dot + 1)), o.value);
            }
        }
    }

    QStringList names() const { return m_names; }

    QString text(const QString &server, const QString &option) const
    {
        if (const std::optional<QString> own = m_options.value(server).value(option))
            return *own;
        return defaultText(option);
    }

    // The defaults alone, for the networks that use them
    QString defaultText(const QString &option) const
    {
        const auto it = m_defaults.constFind(option);
        return it != m_defaults.constEnd() ? *it : builtin(option);
    }

    // A boolean: a value that is not one is not taken, as in WeeChat
    bool flag(const QString &server, const QString &option) const
    {
        if (const std::optional<bool> own = boolean(m_options.value(server).value(option)))
            return *own;
        const auto it = m_defaults.constFind(option);
        if (it != m_defaults.constEnd()) {
            if (const std::optional<bool> value = boolean(*it))
                return *value;
        }
        return boolean(builtin(option)).value_or(false);
    }

    // sasl_mechanism, one of those WeeChat knows
    QString mechanism(const QString &server) const
    {
        static const QStringList known{QStringLiteral("plain"),         QStringLiteral("scram-sha-1"),
                                       QStringLiteral("scram-sha-256"), QStringLiteral("scram-sha-512"),
                                       QStringLiteral("ecdsa-nist256p-challenge"), QStringLiteral("external")};
        const QString option = QStringLiteral("sasl_mechanism");
        const std::optional<QString> own = m_options.value(server).value(option);
        if (own && known.contains(*own))
            return *own;
        const auto it = m_defaults.constFind(option);
        return it != m_defaults.constEnd() && known.contains(*it) ? *it : builtin(option);
    }

private:
    // The options "ssl..." are "tls..." since WeeChat 4.0 (irc.conf 2)
    QString renamed(const QString &option) const
    {
        if (m_version < 2 && option.startsWith(QLatin1String("ssl")))
            return QStringLiteral("tls") + option.mid(3);
        return option;
    }

    // WeeChat's defaults (irc_server_options): TLS since WeeChat 4.0
    QString builtin(const QString &option) const
    {
        if (option == QLatin1String("tls"))
            return m_version >= 2 ? QStringLiteral("on") : QStringLiteral("off");
        if (option == QLatin1String("sasl_mechanism"))
            return QStringLiteral("plain");
        if (option == QLatin1String("nicks"))
            return QStringLiteral("${username},${username}2,${username}3,${username}4,${username}5");
        if (option == QLatin1String("username"))
            return QStringLiteral("${username}");
        if (option == QLatin1String("autoconnect"))
            return QStringLiteral("off");
        return {};
    }

    int m_version;
    QStringList m_names;
    QHash<QString, QHash<QString, std::optional<QString>>> m_options;
    QHash<QString, QString> m_defaults;
};

// A list of commands split as WeeChat splits it (string_split_command): at
// ";", but "\;", which is ";"; the spaces at the start of each skipped,
// the empty ones dropped
QStringList splitCommands(const QString &text)
{
    QStringList out;
    QString current;
    const auto add = [&out, &current] {
        qsizetype start = 0;
        while (start < current.size() && current.at(start) == u' ')
            ++start;
        if (start < current.size())
            out << current.mid(start);
        current.clear();
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c != u';') {
            current += c;
        } else if (i > 0 && text.at(i - 1) == u'\\') {
            current.chop(1);
            current += c;
        } else {
            add();
        }
    }
    add();
    return out;
}

// WeeChat's own commands: its core's, those of its IRC plugin that act in
// WeeChat, its plugins'. adIRC would send them to the server
bool weechatCommand(const QString &name)
{
    static const QStringList own{
        // Core
        QStringLiteral("allbuf"), QStringLiteral("bar"), QStringLiteral("buffer"), QStringLiteral("color"),
        QStringLiteral("cursor"), QStringLiteral("debug"), QStringLiteral("eval"), QStringLiteral("filter"),
        QStringLiteral("help"), QStringLiteral("history"), QStringLiteral("hotlist"), QStringLiteral("item"),
        QStringLiteral("key"), QStringLiteral("layout"), QStringLiteral("mouse"), QStringLiteral("mute"),
        QStringLiteral("pipe"), QStringLiteral("plugin"), QStringLiteral("print"), QStringLiteral("proxy"),
        QStringLiteral("quit"), QStringLiteral("reload"), QStringLiteral("repeat"), QStringLiteral("reset"),
        QStringLiteral("save"), QStringLiteral("secure"), QStringLiteral("set"), QStringLiteral("sys"),
        QStringLiteral("theme"), QStringLiteral("toggle"), QStringLiteral("unset"), QStringLiteral("upgrade"),
        QStringLiteral("uptime"), QStringLiteral("version"), QStringLiteral("window"),
        // IRC, in WeeChat
        QStringLiteral("allchan"), QStringLiteral("allpv"), QStringLiteral("allserv"), QStringLiteral("autojoin"),
        QStringLiteral("connect"), QStringLiteral("disconnect"), QStringLiteral("ignore"), QStringLiteral("notify"),
        QStringLiteral("reconnect"), QStringLiteral("server"),
        // Plugins
        QStringLiteral("alias"), QStringLiteral("buflist"), QStringLiteral("exec"), QStringLiteral("fifo"),
        QStringLiteral("fset"), QStringLiteral("guile"), QStringLiteral("javascript"), QStringLiteral("logger"),
        QStringLiteral("lua"), QStringLiteral("perl"), QStringLiteral("php"), QStringLiteral("python"),
        QStringLiteral("relay"), QStringLiteral("remote"), QStringLiteral("ruby"), QStringLiteral("script"),
        QStringLiteral("spell"), QStringLiteral("tcl"), QStringLiteral("trigger"), QStringLiteral("typing"),
        QStringLiteral("xfer"),
    };
    return own.contains(name, Qt::CaseInsensitive);
}

// The commands on connect of a server (its option command), as adIRC runs
// them: without "/", $nick (the nick) as $me, "/wait" without its delay,
// "-server name" (this one) dropped; those that hold a password, use
// WeeChat's expressions or are WeeChat's own left out, and counted
void addCommands(ClientConfig::Network &n, const QString &value)
{
    static const QRegularExpression spaces(QStringLiteral(" +"));
    static const QRegularExpression server(QStringLiteral(R"(^(\S+) +-server +\S+)"));
    for (QString command : splitCommands(value)) {
        if (command.startsWith(u'/'))
            command.remove(0, 1);
        // "/wait 10s /command": the command; without "/", text to show
        const QStringList wait = command.split(spaces, Qt::SkipEmptyParts);
        if (!wait.isEmpty() && wait.first().compare(QLatin1String("wait"), Qt::CaseInsensitive) == 0) {
            const QString inner = command.section(spaces, 2, -1, QString::SectionSkipEmpty);
            if (!inner.startsWith(u'/')) {
                ++n.scriptedCommandsLeftOut;
                continue;
            }
            command = inner.mid(1);
        }
        command.replace(server, QStringLiteral("\\1"));
        command.replace(QLatin1String("$nick"), QLatin1String("$me"));
        command = command.trimmed();
        if (command.isEmpty())
            continue;
        if (command.contains(QLatin1String("${sec.data.")) || ClientConfig::holdsPassword(command))
            ++n.commandsLeftOut;
        else if (command.contains(QLatin1String("${")) || command.contains(QLatin1String("$channel"))
                 || command.contains(QLatin1String("$server")) || weechatCommand(command.section(u' ', 0, 0)))
            ++n.scriptedCommandsLeftOut;
        else
            n.commands << command;
    }
}

// The channels to join (autojoin: "#a,#b,#c key1,key2", the keys going
// with the first channels), "#" added; those with a key left out
void addChannels(ClientConfig::Network &n, const QString &autojoin)
{
    const QStringList items = autojoin.split(u' ', Qt::SkipEmptyParts);
    if (items.isEmpty())
        return;
    const QStringList channels = items.first().split(u',', Qt::SkipEmptyParts);
    const qsizetype keys = items.size() > 1 ? items.at(1).split(u',', Qt::SkipEmptyParts).size() : 0;
    for (qsizetype i = 0; i < channels.size(); ++i) {
        QString channel = channels.at(i);
        if (channel.contains(QLatin1String("${")))
            continue;
        if (!QStringView(u"#&+!").contains(channel.front()))
            channel.prepend(u'#');
        QStringList &list = i < keys ? n.keyedChannelsLeftOut : n.channels;
        if (!list.contains(channel, Qt::CaseInsensitive))
            list << channel;
    }
}

// An ignore of WeeChat, a regular expression ("^nick$", "^.*!.*@host$" as
// /ignore add writes them), as an adIRC mask: only when it holds nothing
// but characters and ".*" between "^" and "$"; its flags ("(?i)") dropped,
// adIRC's masks ignoring case
QString maskOf(QString regex)
{
    static const QRegularExpression flags(QStringLiteral(R"(^\(\?[eins-]*\))"));
    static const QString special = QStringLiteral(".[]{}()?+|^$\\*");
    // Escaped, what WeeChat escapes in a mask, but * and ?, adIRC's
    // wildcards
    static const QString escaped = QStringLiteral(".[]{}()+|^$\\");
    regex.remove(flags);
    if (!regex.startsWith(u'^'))
        return {};
    QString mask;
    for (qsizetype i = 1; i < regex.size(); ++i) {
        const QChar c = regex.at(i);
        const QChar next = i + 1 < regex.size() ? regex.at(i + 1) : QChar();
        if (c == u'$' && i == regex.size() - 1)
            return mask;
        if (c == u'.' && next == u'*') {
            mask += u'*';
            ++i;
        } else if (c == u'\\' && !next.isNull() && escaped.contains(next)) {
            mask += next;
            ++i;
        } else if (special.contains(c)) {
            return {};
        } else {
            mask += c;
        }
    }
    return {};
}

// The ignore list of irc.conf ("ignore = server;channel;mask"): those of
// every server and channel, when their regular expression is a mask; the
// others left out, and counted
void addIgnores(ClientConfig &config, const ConfFile &irc)
{
    IgnoreList ignores;
    for (const Option &o : irc.options) {
        if (o.section != QLatin1String("ignore") || !o.value)
            continue;
        // Split as WeeChat splits it: at ";", those at the end dropped, the
        // mask being the rest
        QString value = *o.value;
        while (value.endsWith(u';'))
            value.chop(1);
        const QStringList parts = value.split(u';', Qt::SkipEmptyParts);
        if (parts.size() < 3)
            continue;
        qsizetype from = 0;
        for (int field = 0; field < 2; ++field) {
            while (value.at(from) == u';')
                ++from;
            from = value.indexOf(u';', from);
        }
        while (value.at(from) == u';')
            ++from;
        const QString regex = value.mid(from);
        const QString mask = maskOf(regex);
        if (parts.at(0) != QLatin1String("*") || parts.at(1) != QLatin1String("*") || mask.isEmpty()) {
            ++config.ignoresLeftOut;
            continue;
        }
        ignores.add({IgnoreList::normalizedMask(mask), IgnoreList::All});
    }
    config.ignores = ignores.toLines();
}

void addWord(QStringList &list, const QString &word)
{
    if (!word.isEmpty() && !list.contains(word, Qt::CaseInsensitive))
        list << word;
}

// The highlights: weechat.conf's words ("*" at their start or end, as
// adIRC reads them) and regular expression (as /.../), the words irc.conf
// adds in channels, private and server buffers but $nick (adIRC always
// highlights the nick); the nicks whose messages always highlight (tags
// nick_...) apart; left out, the words that tell the case ("(?-i)") or use
// $channel or $server, the other tags
void addHighlights(ClientConfig &config, const ConfFile &weechat, const ConfFile &irc)
{
    const QString look = QStringLiteral("look");
    const auto words = [&config](const QString &value, bool irc) {
        for (const QString &item : value.split(u',', Qt::SkipEmptyParts)) {
            const QString word = item.trimmed();
            if (irc && (word == QLatin1String("$nick") || word == QLatin1String("(?-i)$nick")))
                continue;
            if (word.startsWith(QLatin1String("(?-i)"))
                || (irc && (word.contains(QLatin1String("$channel")) || word.contains(QLatin1String("$server"))
                            || word.contains(QLatin1String("$nick")))))
                addWord(config.highlightsLeftOut, word);
            else
                addWord(config.highlightWords, word);
        }
    };
    words(weechat.value(look, QStringLiteral("highlight")).value_or(QString()), false);
    const QString regex = weechat.value(look, QStringLiteral("highlight_regex")).value_or(QString());
    if (!regex.isEmpty())
        addWord(config.highlightWords, u'/' + regex + u'/');
    for (const char *option : {"highlight_channel", "highlight_pv", "highlight_server"})
        words(irc.value(look, QString::fromLatin1(option)).value_or(QString()), true);
    const QString tags = weechat.value(look, QStringLiteral("highlight_tags")).value_or(QString());
    for (const QString &item : tags.split(u',', Qt::SkipEmptyParts)) {
        const QString tag = item.trimmed();
        if (tag.startsWith(QLatin1String("nick_"), Qt::CaseInsensitive) && !tag.contains(u'+') && tag.size() > 5)
            addWord(config.alwaysHighlightLeftOut, tag.mid(5));
        else
            addWord(config.highlightsLeftOut, tag);
    }
}

bool hasSettings(const QString &folder)
{
    return QFileInfo(folder + QStringLiteral("/irc.conf")).isFile()
           || QFileInfo(folder + QStringLiteral("/weechat.conf")).isFile();
}

// The configuration folder: `folder` itself, else the one it holds (the
// home folder's .config/weechat or .weechat, ~/.config's weechat)
QString configFolder(const QString &folder)
{
    const QDir dir(folder);
    if (hasSettings(dir.path()))
        return dir.path();
    for (const char *sub : {".config/weechat", ".weechat", "weechat"}) {
        const QString held = dir.filePath(QString::fromLatin1(sub));
        if (hasSettings(held))
            return held;
    }
    return dir.path();
}

} // namespace

QString WeechatConfig::defaultFolder()
{
    QStringList homes;
#ifdef Q_OS_WIN
    // As WeeChat's builds for Windows (Cygwin, MSYS2) may have it
    for (const char *name : {"HOME", "USERPROFILE"}) {
        const QString home = qEnvironmentVariable(name);
        if (!home.isEmpty())
            homes << QDir::fromNativeSeparators(home);
    }
#else
    // WEECHAT_HOME: a folder, or its folders separated by ":", the
    // configuration's first
    QString forced = qEnvironmentVariable("WEECHAT_HOME").section(u':', 0, 0);
    if (forced == QLatin1String("~") || forced.startsWith(QLatin1String("~/")))
        forced = QDir::homePath() + forced.mid(1);
    if (!forced.isEmpty() && hasSettings(forced))
        return QDir::cleanPath(forced);
    homes << QDir::homePath();
#endif
    // XDG's folder, else the one WeeChat had before 3.2
    const QString xdg = QDir::fromNativeSeparators(qEnvironmentVariable("XDG_CONFIG_HOME"));
    for (const QString &home : std::as_const(homes)) {
        const QString config = (xdg.isEmpty() ? home + QStringLiteral("/.config") : xdg) + QStringLiteral("/weechat");
        if (hasSettings(config))
            return QDir::cleanPath(config);
        const QString old = home + QStringLiteral("/.weechat");
        if (hasSettings(old))
            return QDir::cleanPath(old);
    }
    return {};
}

ClientConfig WeechatConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("weechat");
    if (folder.trimmed().isEmpty())
        return config;
    config.folder = QDir::cleanPath(QDir(folder).absolutePath());
    const QDir dir(configFolder(folder));
    const ConfFile irc = readConf(dir.filePath(QStringLiteral("irc.conf")));
    const ConfFile weechat = readConf(dir.filePath(QStringLiteral("weechat.conf")));
    config.found = irc.found || weechat.found;
    if (!config.found)
        return config;

    const IrcServers servers(irc);
    // The names of the networks that use the defaults
    config.nick = literal(servers.defaultText(QStringLiteral("nicks")).section(u',', 0, 0));
    config.user = literal(servers.defaultText(QStringLiteral("username")));
    config.realName = literal(servers.defaultText(QStringLiteral("realname")));
    for (const QString &name : servers.names()) {
        // "fake:", a server for WeeChat's tests; an address evaluated
        const QString addresses = servers.text(name, QStringLiteral("addresses")).trimmed();
        if (addresses.startsWith(QLatin1String("fake:")) || addresses.contains(QLatin1String("${")))
            continue;
        ClientConfig::Network n;
        n.name = name;
        n.tls = servers.flag(name, QStringLiteral("tls"));
        // "host/port,host/port": the first, its port or WeeChat's default
        for (const QString &item : addresses.split(u',', Qt::SkipEmptyParts)) {
            const QString address = item.trimmed();
            const QString host = address.section(u'/', 0, 0).trimmed();
            if (host.isEmpty())
                continue;
            if (n.host.isEmpty()) {
                n.host = host;
                bool ok = false;
                const int port = address.section(u'/', 1).trimmed().toInt(&ok);
                n.port = ok && port > 0 && port <= 65535 ? quint16(port) : (n.tls ? 6697 : 6667);
            }
            if (!n.hosts.contains(host.toLower()))
                n.hosts << host.toLower();
        }
        if (n.host.isEmpty())
            continue;
        n.nick = literal(servers.text(name, QStringLiteral("nicks")).section(u',', 0, 0));
        n.user = literal(servers.text(name, QStringLiteral("username")));
        n.realName = literal(servers.text(name, QStringLiteral("realname")));

        // The user mode, sent first, then the commands on connect
        const QString usermode = servers.text(name, QStringLiteral("usermode")).trimmed();
        if (usermode.contains(QLatin1String("${")))
            ++n.scriptedCommandsLeftOut;
        else if (!usermode.isEmpty())
            n.commands << QStringLiteral("mode $me ") + usermode;
        addCommands(n, servers.text(name, QStringLiteral("command")));
        addChannels(n, servers.text(name, QStringLiteral("autojoin")));
        n.autoConnect = servers.flag(name, QStringLiteral("autoconnect"));

        // Signing in, as WeeChat chooses (irc_server_sasl_enabled): SASL
        // EXTERNAL; another mechanism with its account and password (or key,
        // ECDSA's); else the server's password
        const QString mechanism = servers.mechanism(name);
        const QString saslUser = servers.text(name, QStringLiteral("sasl_username")).trimmed();
        const bool saslPassword = !servers.text(name, QStringLiteral("sasl_password")).isEmpty();
        const bool saslKey = !servers.text(name, QStringLiteral("sasl_key")).isEmpty();
        if (mechanism == QLatin1String("external")) {
            n.login = ClientConfig::Login::SaslExternal;
        } else if (!saslUser.isEmpty()
                   && (saslPassword || (mechanism == QLatin1String("ecdsa-nist256p-challenge") && saslKey))) {
            n.login = ClientConfig::Login::Sasl;
            n.saslUser = literal(saslUser).isEmpty() ? n.nick : saslUser;
        } else if (!servers.text(name, QStringLiteral("password")).isEmpty()) {
            n.login = ClientConfig::Login::ServerPassword;
        }
        // Every server of irc.conf is the user's: WeeChat lists none of its
        // own since 1.2
        n.used = true;

        // The notify list ("nick away,nick")
        for (const QString &item : servers.text(name, QStringLiteral("notify")).split(u',', Qt::SkipEmptyParts)) {
            const QString nick = literal(item.trimmed().section(u' ', 0, 0));
            if (!nick.isEmpty() && !config.friends.contains(nick, Qt::CaseInsensitive))
                config.friends << nick;
        }
        config.networks << n;
    }
    addIgnores(config, irc);
    addHighlights(config, weechat, irc);
    return config;
}
