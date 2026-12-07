// SPDX-License-Identifier: GPL-3.0-or-later
#include "irssiconfig.h"

#include "ignorelist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <vector>

namespace {

// A node of irssi's configuration (lib-config): a value, a block of keys
// ("{ key = value; }") or a list ("( value, value )")
struct Node
{
    enum Kind { Value, Block, List };
    Kind kind = Value;
    QString value;
    // A block's keys, in their order, and its nodes; a list's nodes
    QStringList keys;
    std::vector<Node> children;

    const Node *child(const QString &key) const
    {
        for (qsizetype i = 0; i < keys.size(); ++i) {
            if (keys.at(i).compare(key, Qt::CaseInsensitive) == 0)
                return &children[size_t(i)];
        }
        return nullptr;
    }
    QString text(const QString &key) const
    {
        const Node *n = child(key);
        return n && n->kind == Value ? n->value : QString();
    }
    // As irssi reads a boolean (config_node_get_bool): what starts with
    // "t", "y" or "on", whatever its case
    bool flag(const QString &key) const
    {
        const QString v = text(key).toUpper();
        return v.startsWith(u'T') || v.startsWith(u'Y') || v.startsWith(QLatin1String("ON"));
    }
    bool has(const QString &key) const
    {
        const Node *n = child(key);
        return n && (n->kind == Value ? !n->value.trimmed().isEmpty() : !n->children.empty());
    }
};

// The configuration file as irssi reads it (GLib's scanner): strings in
// double quotes, with \\, \", \n, \t and octal escapes, or in single
// quotes, as they are; other words bare; "#" to the end of the line and
// "/* */" for comments. The parser is lenient, as irssi's is: a missing
// "=", ";" or "," does not stop it.
class Parser
{
public:
    explicit Parser(const QString &text)
    {
        tokenize(text);
    }

    Node parse()
    {
        Node root;
        root.kind = Node::Block;
        block(root, QChar());
        return root;
    }

private:
    struct Token
    {
        bool word = false; // a string or a bare word, else a sign
        QString text;
    };

    void tokenize(const QString &s)
    {
        static const QStringView signs(u"{}()=;,");
        const qsizetype n = s.size();
        qsizetype i = 0;
        while (i < n) {
            const QChar c = s.at(i);
            if (c.isSpace()) {
                ++i;
            } else if (c == u'#') {
                while (i < n && s.at(i) != u'\n')
                    ++i;
            } else if (c == u'/' && i + 1 < n && s.at(i + 1) == u'*') {
                const qsizetype end = s.indexOf(QLatin1String("*/"), i + 2);
                i = end < 0 ? n : end + 2;
            } else if (signs.contains(c)) {
                m_tokens.append({false, QString(c)});
                ++i;
            } else if (c == u'"') {
                QString value;
                for (++i; i < n && s.at(i) != u'"'; ++i) {
                    if (s.at(i) != u'\\' || i + 1 == n) {
                        value += s.at(i);
                        continue;
                    }
                    const QChar e = s.at(++i);
                    if (e == u'n') {
                        value += u'\n';
                    } else if (e == u't') {
                        value += u'\t';
                    } else if (e == u'r') {
                        value += u'\r';
                    } else if (e == u'b') {
                        value += u'\b';
                    } else if (e == u'f') {
                        value += u'\f';
                    } else if (e >= u'0' && e <= u'7') {
                        int code = e.unicode() - u'0';
                        for (int k = 0; k < 2 && i + 1 < n && s.at(i + 1) >= u'0' && s.at(i + 1) <= u'7'; ++k)
                            code = code * 8 + (s.at(++i).unicode() - u'0');
                        value += QChar(code);
                    } else {
                        value += e;
                    }
                }
                ++i;
                m_tokens.append({true, value});
            } else if (c == u'\'') {
                const qsizetype end = s.indexOf(u'\'', i + 1);
                m_tokens.append({true, s.mid(i + 1, (end < 0 ? n : end) - i - 1)});
                i = end < 0 ? n : end + 1;
            } else {
                const qsizetype start = i;
                while (i < n && !s.at(i).isSpace() && !signs.contains(s.at(i)) && s.at(i) != u'"'
                       && s.at(i) != u'\'' && s.at(i) != u'#' && !(s.at(i) == u'/' && i + 1 < n && s.at(i + 1) == u'*'))
                    ++i;
                m_tokens.append({true, s.mid(start, i - start)});
            }
        }
    }

    bool sign(QChar c) const
    {
        return m_at < m_tokens.size() && !m_tokens.at(m_at).word && m_tokens.at(m_at).text.at(0) == c;
    }

    Node value()
    {
        Node node;
        if (sign(u'{')) {
            ++m_at;
            node.kind = Node::Block;
            block(node, u'}');
        } else if (sign(u'(')) {
            ++m_at;
            node.kind = Node::List;
            list(node);
        } else if (m_at < m_tokens.size() && m_tokens.at(m_at).word) {
            node.value = m_tokens.at(m_at++).text;
        }
        return node;
    }

    // "key = value;" up to `close`, or the end
    void block(Node &node, QChar close)
    {
        while (m_at < m_tokens.size()) {
            if (!close.isNull() && sign(close)) {
                ++m_at;
                return;
            }
            if (!m_tokens.at(m_at).word) {
                ++m_at;
                continue;
            }
            node.keys << m_tokens.at(m_at++).text;
            if (sign(u'='))
                ++m_at;
            node.children.push_back(value());
            if (sign(u';'))
                ++m_at;
        }
    }

    // "value, value" up to ")"
    void list(Node &node)
    {
        while (m_at < m_tokens.size()) {
            if (sign(u')')) {
                ++m_at;
                return;
            }
            if (m_tokens.at(m_at).word || sign(u'{') || sign(u'('))
                node.children.push_back(value());
            else
                ++m_at;
        }
    }

    QList<Token> m_tokens;
    qsizetype m_at = 0;
};

const Node *section(const Node &root, const char *name, Node::Kind kind)
{
    const Node *n = root.child(QLatin1String(name));
    return n && n->kind == kind ? n : nullptr;
}

// The commands of an autosendcmd, as irssi splits them
// (eval_special_string): at each ";" but "\;" and "$;"
QStringList splitCommands(const QString &script)
{
    QStringList out;
    QString command;
    for (qsizetype i = 0; i < script.size(); ++i) {
        const QChar c = script.at(i);
        if (c == u';' && (i == 0 || (script.at(i - 1) != u'\\' && script.at(i - 1) != u'$'))) {
            out << command;
            command.clear();
        } else {
            command += c;
        }
    }
    out << command;
    QStringList commands;
    for (const QString &c : std::as_const(out)) {
        if (!c.trimmed().isEmpty())
            commands << c.trimmed();
    }
    return commands;
}

// A command of irssi as adIRC runs it: without its command character
// ("//" skips irssi's aliases, "/^" hides what it prints), "\;" as ";",
// $N (the nick) as $me
QString adircCommand(QString command)
{
    if (command.startsWith(u'/'))
        command.remove(0, 1);
    if (command.startsWith(u'/'))
        command.remove(0, 1);
    if (command.startsWith(u'^'))
        command.remove(0, 1);
    command.replace(QLatin1String("\\;"), QLatin1String(";"));
    static const QRegularExpression nick(QStringLiteral(R"(\$(?:N|\{N\})(?![A-Za-z0-9_]))"));
    command.replace(nick, QStringLiteral("$me"));
    return command.trimmed();
}

// What only irssi runs: its expandos ($C, $0, ${...}; $me is adIRC's) and
// its own commands, which adIRC would send to the server
bool irssiOnly(const QString &command)
{
    static const QRegularExpression expando(QStringLiteral(R"(\$(?!me\b))"));
    static const QStringList own{
        QStringLiteral("alias"),  QStringLiteral("bind"),   QStringLiteral("echo"),      QStringLiteral("eval"),
        QStringLiteral("foreach"), QStringLiteral("layout"), QStringLiteral("load"),     QStringLiteral("reload"),
        QStringLiteral("run"),    QStringLiteral("save"),   QStringLiteral("script"),    QStringLiteral("set"),
        QStringLiteral("statusbar"), QStringLiteral("toggle"), QStringLiteral("unload"), QStringLiteral("upgrade"),
        QStringLiteral("window"),
    };
    return expando.match(command).hasMatch() || own.contains(command.section(u' ', 0, 0).toLower());
}

// The commands of an autosendcmd, those adIRC can run; how many there were
// ("wait", a delay only, is dropped)
int addCommands(ClientConfig::Network &n, const QString &script)
{
    int count = 0;
    for (const QString &raw : splitCommands(script)) {
        const QString command = adircCommand(raw);
        if (command.isEmpty() || command.section(u' ', 0, 0).compare(QLatin1String("wait"), Qt::CaseInsensitive) == 0)
            continue;
        ++count;
        if (ClientConfig::holdsPassword(command))
            ++n.commandsLeftOut;
        else if (irssiOnly(command))
            ++n.scriptedCommandsLeftOut;
        else
            n.commands << command;
    }
    return count;
}

QString firstOf(std::initializer_list<QString> values)
{
    for (const QString &v : values) {
        if (!v.trimmed().isEmpty())
            return v.trimmed();
    }
    return {};
}

// The configuration file in a folder: its own, or that of the .irssi it
// holds
QString configFile(const QString &folder)
{
    const QDir dir(folder);
    const QString own = dir.filePath(QStringLiteral("config"));
    const QString held = dir.filePath(QStringLiteral(".irssi/config"));
    return !QFileInfo(own).isFile() && QFileInfo(held).isFile() ? held : own;
}

// What irssi ignores (its levels) that adIRC ignores too
IgnoreList::Types ignoredTypes(const QString &level)
{
    static const QHash<QString, IgnoreList::Types> types{
        {QStringLiteral("PUBLICS"), IgnoreList::Channel}, {QStringLiteral("MSGS"), IgnoreList::Private},
        {QStringLiteral("NOTICES"), IgnoreList::Notice},  {QStringLiteral("PUBNOTICES"), IgnoreList::Notice},
        {QStringLiteral("CTCPS"), IgnoreList::Ctcp},      {QStringLiteral("INVITES"), IgnoreList::Invite},
        {QStringLiteral("DCC"), IgnoreList::Dcc},         {QStringLiteral("DCCMSGS"), IgnoreList::Dcc},
        {QStringLiteral("ALL"), IgnoreList::All},         {QStringLiteral("*"), IgnoreList::All},
    };
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    IgnoreList::Types out;
    for (const QString &word : level.split(spaces, Qt::SkipEmptyParts)) {
        const bool remove = word.startsWith(u'-');
        const QString name = (remove || word.startsWith(u'+') ? word.mid(1) : word).toUpper();
        const auto it = types.constFind(name);
        if (it == types.constEnd())
            continue;
        if (remove)
            out &= ~*it;
        else
            out |= *it;
    }
    return out;
}

bool levelHas(const QString &level, const QString &name)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    bool has = false;
    for (const QString &word : level.split(spaces, Qt::SkipEmptyParts)) {
        const bool remove = word.startsWith(u'-');
        if ((remove || word.startsWith(u'+') ? word.mid(1) : word).compare(name, Qt::CaseInsensitive) == 0)
            has = !remove;
    }
    return has;
}

} // namespace

QString IrssiConfig::defaultFolder()
{
    QStringList homes;
#ifdef Q_OS_WIN
    // As irssi's builds for Windows (Cygwin, MSYS2) may have it
    for (const char *name : {"HOME", "USERPROFILE"}) {
        const QString home = qEnvironmentVariable(name);
        if (!home.isEmpty())
            homes << QDir::fromNativeSeparators(home);
    }
#else
    homes << QDir::homePath();
#endif
    for (const QString &home : std::as_const(homes)) {
        const QString folder = home + QStringLiteral("/.irssi");
        if (QFileInfo(folder + QStringLiteral("/config")).isFile())
            return QDir::cleanPath(folder);
    }
    return {};
}

ClientConfig IrssiConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("irssi");
    if (folder.trimmed().isEmpty())
        return config;
    config.folder = QDir::cleanPath(QDir(folder).absolutePath());
    QFile file(configFile(folder));
    if (!file.open(QIODevice::ReadOnly))
        return config;
    const Node root = Parser(ClientConfig::decode(file.readAll())).parse();
    const Node *servers = section(root, "servers", Node::List);
    const Node *chatnets = section(root, "chatnets", Node::Block);
    const Node *channels = section(root, "channels", Node::List);
    const Node *settings = section(root, "settings", Node::Block);
    // irssi's configuration, not another file named config
    config.found = servers || chatnets || channels || settings;
    if (!config.found)
        return config;

    // The nick, user name and real name of the networks that have none
    if (const Node *core = settings ? section(*settings, "core", Node::Block) : nullptr) {
        config.nick = core->text(QStringLiteral("nick")).trimmed();
        config.user = core->text(QStringLiteral("user_name")).trimmed();
        config.realName = core->text(QStringLiteral("real_name")).trimmed();
    }

    // The networks: the servers of each chatnet, in their order; a server
    // without one is a network of its own
    struct Group
    {
        QString name;
        bool ownServer = false;
        QList<const Node *> servers;
    };
    QList<Group> groups;
    if (servers) {
        for (const Node &s : servers->children) {
            if (s.kind != Node::Block || s.text(QStringLiteral("address")).trimmed().isEmpty())
                continue;
            const QString chatnet = s.text(QStringLiteral("chatnet")).trimmed();
            const QString name = chatnet.isEmpty() ? s.text(QStringLiteral("address")).trimmed() : chatnet;
            auto it = std::find_if(groups.begin(), groups.end(), [&](const Group &g) {
                return !g.ownServer && !chatnet.isEmpty() && g.name.compare(chatnet, Qt::CaseInsensitive) == 0;
            });
            if (it == groups.end() || chatnet.isEmpty()) {
                groups.append({name, chatnet.isEmpty(), {}});
                it = groups.end() - 1;
            }
            it->servers << &s;
        }
    }
    for (const Group &g : std::as_const(groups)) {
        // The chatnet, by its name as irssi finds it (whatever its case)
        const Node *chatnet = nullptr;
        QString name = g.name;
        if (chatnets && !g.ownServer) {
            for (qsizetype i = 0; i < chatnets->keys.size(); ++i) {
                if (chatnets->keys.at(i).compare(g.name, Qt::CaseInsensitive) == 0
                    && chatnets->children[size_t(i)].kind == Node::Block) {
                    chatnet = &chatnets->children[size_t(i)];
                    name = chatnets->keys.at(i);
                }
            }
        }
        // Another protocol than IRC
        if (chatnet && !chatnet->text(QStringLiteral("type")).isEmpty()
            && chatnet->text(QStringLiteral("type")).compare(QLatin1String("IRC"), Qt::CaseInsensitive) != 0)
            continue;
        ClientConfig::Network n;
        n.name = name;
        // The server irssi connects to at startup, else the first
        const Node *chosen = g.servers.first();
        for (const Node *s : g.servers) {
            const QString host = s->text(QStringLiteral("address")).trimmed().toLower();
            if (!n.hosts.contains(host))
                n.hosts << host;
            if (s->flag(QStringLiteral("autoconnect")) && !n.autoConnect) {
                n.autoConnect = true;
                chosen = s;
            }
        }
        n.host = chosen->text(QStringLiteral("address")).trimmed();
        n.tls = chosen->flag(QStringLiteral("use_tls")) || chosen->flag(QStringLiteral("use_ssl"));
        const int port = chosen->text(QStringLiteral("port")).trimmed().toInt();
        n.port = port > 0 && port <= 65535 ? quint16(port) : quint16(n.tls ? 6697 : 6667);

        auto chatnetText = [chatnet](const char *key) {
            return chatnet ? chatnet->text(QLatin1String(key)).trimmed() : QString();
        };
        const QString ownNick = chatnetText("nick");
        const QString ownUser = chatnetText("username");
        const QString ownRealName = chatnetText("realname");
        n.nick = ownNick.isEmpty() ? config.nick : ownNick;
        n.user = ownUser.isEmpty() ? config.user : ownUser;
        n.realName = ownRealName.isEmpty() ? config.realName : ownRealName;

        // The user mode, then the commands on connect, as irssi sends them
        int ownCommands = 0;
        if (!chatnetText("usermode").isEmpty()) {
            n.commands << QStringLiteral("mode $me ") + chatnetText("usermode");
            ++ownCommands;
        }
        ownCommands += addCommands(n, chatnetText("autosendcmd"));

        // The channels to join, those with a key left out; the commands
        // irssi sends on joining them, which adIRC does not have
        if (channels && !g.ownServer) {
            for (const Node &c : channels->children) {
                QString channel = c.text(QStringLiteral("name")).trimmed();
                if (c.kind != Node::Block || channel.isEmpty() || !c.flag(QStringLiteral("autojoin"))
                    || c.text(QStringLiteral("chatnet")).trimmed().compare(g.name, Qt::CaseInsensitive) != 0)
                    continue;
                if (!QStringView(u"#&+!").contains(channel.front()))
                    channel.prepend(u'#');
                if (n.channels.contains(channel, Qt::CaseInsensitive)
                    || n.keyedChannelsLeftOut.contains(channel, Qt::CaseInsensitive))
                    continue;
                (c.text(QStringLiteral("password")).isEmpty() ? n.channels : n.keyedChannelsLeftOut) << channel;
                n.channelCommandsLeftOut += int(splitCommands(c.text(QStringLiteral("autosendcmd"))).size());
            }
        }

        // How it signs in: SASL (its chatnet's), else the server's password
        const QString mechanism = chatnetText("sasl_mechanism");
        if (mechanism.compare(QLatin1String("external"), Qt::CaseInsensitive) == 0) {
            n.login = ClientConfig::Login::SaslExternal;
        } else if (mechanism.compare(QLatin1String("plain"), Qt::CaseInsensitive) == 0
                   || mechanism.startsWith(QLatin1String("scram-"), Qt::CaseInsensitive)) {
            n.login = ClientConfig::Login::Sasl;
            n.saslUser = firstOf({chatnetText("sasl_username"), n.nick});
        }
        if (n.login == ClientConfig::Login::None && !chosen->text(QStringLiteral("password")).isEmpty())
            n.login = ClientConfig::Login::ServerPassword;

        n.used = g.ownServer || n.autoConnect || n.login != ClientConfig::Login::None || ownCommands > 0
                 || !n.channels.isEmpty() || !n.keyedChannelsLeftOut.isEmpty() || n.channelCommandsLeftOut > 0
                 || !ownNick.isEmpty() || !ownUser.isEmpty() || !ownRealName.isEmpty();
        config.networks << n;
    }

    // The notify list: its nicks (a mask may follow them), as friends
    if (const Node *notifies = section(root, "notifies", Node::Block)) {
        for (const QString &mask : notifies->keys) {
            const QString nick = mask.section(u'!', 0, 0).trimmed();
            if (!nick.isEmpty() && !nick.contains(u'*') && !nick.contains(u'?')
                && !config.friends.contains(nick, Qt::CaseInsensitive))
                config.friends << nick;
        }
    }

    // The ignore list: by mask, for what adIRC ignores too; NOHILIGHT, the
    // nicks that never highlight. Not those for one network (servertag) or
    // some channels only, for a text or for a while, nor the exceptions
    if (const Node *list = section(root, "ignores", Node::List)) {
        IgnoreList ignores;
        for (const Node &e : list->children) {
            if (e.kind != Node::Block)
                continue;
            const QString mask = e.text(QStringLiteral("mask")).trimmed();
            const QString level = e.text(QStringLiteral("level"));
            if (e.flag(QStringLiteral("exception"))) {
                ++config.ignoreExceptionsLeftOut;
                continue;
            }
            if (mask.isEmpty() || e.has(QStringLiteral("pattern")) || e.has(QStringLiteral("channels"))
                || !e.text(QStringLiteral("servertag")).isEmpty()
                || e.text(QStringLiteral("unignore_time")).toLongLong() > 0) {
                ++config.ignoresLeftOut;
                continue;
            }
            const IgnoreList::Types types = ignoredTypes(level);
            const bool noHighlight = levelHas(level, QStringLiteral("NOHILIGHT"));
            if (types)
                ignores.add({IgnoreList::normalizedMask(mask), types});
            if (noHighlight && !config.highlightExceptions.contains(mask, Qt::CaseInsensitive))
                config.highlightExceptions << mask;
            if (!types && !noHighlight)
                ++config.ignoresLeftOut;
        }
        config.ignores = ignores.toLines();
    }

    // The highlights: words, regular expressions as adIRC writes them; the
    // nick masks whose messages always highlight left out
    if (const Node *hilights = section(root, "hilights", Node::List)) {
        for (const Node &h : hilights->children) {
            const QString text = h.text(QStringLiteral("text")).trimmed();
            if (h.kind != Node::Block || text.isEmpty())
                continue;
            if (h.flag(QStringLiteral("mask"))) {
                if (!config.alwaysHighlightLeftOut.contains(text, Qt::CaseInsensitive))
                    config.alwaysHighlightLeftOut << text;
                continue;
            }
            const QString word = h.flag(QStringLiteral("regexp")) ? u'/' + text + u'/' : text;
            if (!config.highlightWords.contains(word, Qt::CaseInsensitive))
                config.highlightWords << word;
        }
    }
    return config;
}
