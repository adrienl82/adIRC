// SPDX-License-Identifier: GPL-3.0-or-later
#include "konversationconfig.h"

#include "highlighter.h"
#include "ignorelist.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <optional>
#include <utility>

namespace {

// A character written \xNN, as KConfig reads it (charFromHex): "x" when the
// two are not hexadecimal digits
char hexChar(const QByteArray &digits)
{
    unsigned char out = 0;
    for (const char c : digits) {
        out = static_cast<unsigned char>(out << 4);
        if (c >= '0' && c <= '9')
            out = static_cast<unsigned char>(out | (c - '0'));
        else if (c >= 'a' && c <= 'f')
            out = static_cast<unsigned char>(out | (c - 'a' + 10));
        else if (c >= 'A' && c <= 'F')
            out = static_cast<unsigned char>(out | (c - 'A' + 10));
        else
            return 'x';
    }
    return static_cast<char>(out);
}

// A group name, key or value as KConfig decodes it (printableToString): \s,
// \t, \n, \r, \\ and \xNN; "\;" and "\," kept as they are, for the lists;
// a backslash at the end dropped; from an escape KConfig does not know, the
// rest as it was, as KConfig leaves it
QByteArray unescaped(QByteArray text)
{
    if (!text.contains('\\'))
        return text;
    text = text.trimmed();
    QByteArray out;
    const qsizetype size = text.size();
    for (qsizetype i = 0; i < size; ++i) {
        if (text.at(i) != '\\') {
            out += text.at(i);
            continue;
        }
        if (++i >= size)
            break;
        switch (text.at(i)) {
        case 's':
            out += ' ';
            break;
        case 't':
            out += '\t';
            break;
        case 'n':
            out += '\n';
            break;
        case 'r':
            out += '\r';
            break;
        case '\\':
            out += '\\';
            break;
        case ';':
        case ',':
            out += '\\';
            out += text.at(i);
            break;
        case 'x':
            if (i + 2 < size) {
                out += hexChar(text.mid(i + 1, 2));
                i += 2;
            } else {
                out += 'x';
                i = size;
            }
            break;
        default:
            return out + '\\' + text.mid(out.size() + 1);
        }
    }
    return out;
}

// A KDE configuration file, read as KConfig reads it
// (KConfigIniBackend::parseConfig): "[group]", "[group][subgroup]";
// "key=value", both trimmed, their escapes decoded; "#" for a comment; the
// last value of a key taken; key[$d] for a key deleted. Not read: key[locale],
// a translation (Konversation writes none), and key[$e] when its value has
// variables or commands for KConfig to expand
class KConfigFile
{
public:
    explicit KConfigFile(const QString &path)
    {
        QFile file(path);
        if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
            return;
        m_found = true;
        QByteArray bytes = file.readAll();
        if (bytes.startsWith("\xEF\xBB\xBF"))
            bytes.remove(0, 3);
        QString group = QStringLiteral("<default>");
        for (const QByteArray &row : bytes.split('\n')) {
            const QByteArray line = row.trimmed();
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            if (line.startsWith('['))
                readGroup(line, group);
            else
                readEntry(line, group);
        }
    }

    bool found() const { return m_found; }

    std::optional<QString> value(const QString &group, const QString &key) const
    {
        const auto g = m_entries.constFind(group);
        if (g == m_entries.constEnd())
            return std::nullopt;
        const auto e = g->constFind(key);
        if (e == g->constEnd())
            return std::nullopt;
        return *e;
    }

    QString text(const QString &group, const QString &key, const QString &fallback = {}) const
    {
        return value(group, key).value_or(fallback);
    }

    // A list as KConfig reads it (deserializeList): items separated by ",",
    // "\" before a character for itself ("\," for a comma), "\0" for one
    // empty item
    QStringList list(const QString &group, const QString &key) const
    {
        const QString data = text(group, key);
        if (data.isEmpty())
            return {};
        if (data == QLatin1String("\\0"))
            return {QString()};
        QStringList out;
        QString item;
        bool escaped = false;
        for (const QChar c : data) {
            if (escaped) {
                item += c;
                escaped = false;
            } else if (c == u'\\') {
                escaped = true;
            } else if (c == u',') {
                out << item;
                item.clear();
            } else {
                item += c;
            }
        }
        out << item;
        return out;
    }

    // A boolean as KConfig reads it: anything but "false", "no", "off" or
    // "0", in any case, is true
    bool flag(const QString &group, const QString &key, bool fallback) const
    {
        const std::optional<QString> v = value(group, key);
        if (!v)
            return fallback;
        for (const char *no : {"false", "no", "off", "0"}) {
            if (v->compare(QLatin1String(no), Qt::CaseInsensitive) == 0)
                return false;
        }
        return true;
    }

    int number(const QString &group, const QString &key, int fallback) const
    {
        bool ok = false;
        const int n = text(group, key).trimmed().toInt(&ok);
        return ok ? n : fallback;
    }

    // Whether a group has an entry, as KConfig's hasGroup
    bool hasGroup(const QString &group) const { return !m_entries.value(group).isEmpty(); }

    // The groups "<prefix> <number>" ("ServerGroup 0"), in the order of their
    // numbers
    QStringList numbered(const QString &prefix) const
    {
        const QRegularExpression name(QStringLiteral("^%1 ([0-9]+)$").arg(QRegularExpression::escape(prefix)));
        QList<std::pair<qlonglong, QString>> found;
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
            const QRegularExpressionMatch m = name.match(it.key());
            if (m.hasMatch() && !it->isEmpty())
                found.append({m.captured(1).toLongLong(), it.key()});
        }
        std::sort(found.begin(), found.end());
        QStringList out;
        for (const auto &f : std::as_const(found))
            out << f.second;
        return out;
    }

private:
    // "[name]", "[name][subgroup]" (KConfig joins them with \x1d), "[$i]" at
    // the end for a group that cannot be changed; without its "]", the line
    // is skipped and the group stays the one before
    static void readGroup(const QByteArray &line, QString &group)
    {
        QByteArray name;
        qsizetype start = 1;
        qsizetype end = 0;
        do {
            end = line.indexOf(']', start);
            if (end < 0)
                return;
            const QByteArray part = line.mid(start, end - start);
            if (end + 1 != line.size() || part != "$i") {
                if (!name.isEmpty())
                    name += '\x1d';
                name += unescaped(part);
            }
            start = end + 2;
        } while (start <= line.size() && line.at(end + 1) == '[');
        group = QString::fromUtf8(name);
    }

    void readEntry(const QByteArray &line, const QString &group)
    {
        const qsizetype equal = line.indexOf('=');
        QByteArray key = equal < 0 ? line : line.left(equal).trimmed();
        const QByteArray value = equal < 0 ? QByteArray() : line.mid(equal + 1).trimmed();
        if (key.isEmpty())
            return;
        // Its options ([$e], [$d]) and locale ([fr]), from the end
        bool expanded = false;
        bool localized = false;
        QByteArray locale;
        for (qsizetype open = key.lastIndexOf('['); open >= 0; open = key.lastIndexOf('[')) {
            const qsizetype close = key.indexOf(']', open);
            if (close < 0)
                return;
            if (close > open + 1 && key.at(open + 1) == '$') {
                const QByteArray options = key.mid(open + 2, close - open - 2);
                if (options.contains('d')) {
                    key.truncate(open);
                    m_entries[group].remove(QString::fromUtf8(unescaped(key)));
                    return;
                }
                expanded = expanded || options.contains('e');
            } else {
                if (localized)
                    return;
                localized = true;
                locale = key.mid(open + 1, close - open - 1);
            }
            key.truncate(open);
        }
        if (equal < 0 || !locale.isEmpty())
            return;
        const QString name = QString::fromUtf8(unescaped(key));
        const QByteArray text = unescaped(value);
        if (expanded && text.contains('$')) {
            m_entries[group].remove(name);
            return;
        }
        m_entries[group].insert(name, QString::fromUtf8(text));
    }

    bool m_found = false;
    QHash<QString, QHash<QString, QString>> m_entries;
};

// An identity of Konversation: the nick, user name and real name of the
// networks that use it, and how they sign in
struct Identity
{
    QString name;
    QString nick;
    QString user;
    QString realName;
    QString authType;
    bool password = false;
    QString bot;
    QString nickservCommand;
    QString saslAccount;
};

// The identities ("Identity 0"...), in their order: the first is
// Konversation's default one
QList<Identity> readIdentities(const KConfigFile &rc)
{
    QList<Identity> out;
    for (const QString &group : rc.numbered(QStringLiteral("Identity"))) {
        Identity id;
        id.name = rc.text(group, QStringLiteral("Name"));
        // The nicks Konversation tries, the first one first
        for (const QString &nick : rc.list(group, QStringLiteral("Nicknames"))) {
            if (!nick.trimmed().isEmpty()) {
                id.nick = nick.trimmed();
                break;
            }
        }
        id.user = rc.text(group, QStringLiteral("Ident")).trimmed();
        id.realName = rc.text(group, QStringLiteral("Realname")).trimmed();
        id.authType = rc.text(group, QStringLiteral("AuthType"), QStringLiteral("nickserv"));
        id.password = !rc.text(group, QStringLiteral("Password")).isEmpty();
        id.bot = rc.text(group, QStringLiteral("Bot"));
        id.nickservCommand = rc.text(group, QStringLiteral("NickservCommand"), QStringLiteral("identify"));
        id.saslAccount = rc.text(group, QStringLiteral("SaslAccount")).trimmed();
        out << id;
    }
    return out;
}

// The identity of a network, by its name, else the default one, as
// Konversation finds it (Preferences::identityByName)
const Identity *identityByName(const QList<Identity> &identities, const QString &name)
{
    for (const Identity &id : identities) {
        if (id.name == name)
            return &id;
    }
    return identities.isEmpty() ? nullptr : &identities.first();
}

// How Konversation reads the commands on connect
struct Commands
{
    QString commandChar = QStringLiteral("/");
    // Whether it replaces its formatting codes (%B, %C...)
    bool expansion = true;
    // The names of the user's aliases, which come before the commands
    QStringList aliases;
};

// The names of the aliases ([Aliases] AliasList, "name replacement"), with
// those Konversation adds for the scripts it comes with (/media...)
QStringList aliasNames(const KConfigFile &rc)
{
    QStringList names{
        QStringLiteral("bug"),     QStringLiteral("cmd"),     QStringLiteral("fortune"), QStringLiteral("gauge"),
        QStringLiteral("media"),   QStringLiteral("sayclip"), QStringLiteral("sysinfo"), QStringLiteral("tinyurl"),
        QStringLiteral("uptime"),  QStringLiteral("audio"),   QStringLiteral("video"),
    };
    for (const QString &alias : rc.list(QStringLiteral("Aliases"), QStringLiteral("AliasList"))) {
        const QString name = alias.section(u' ', 0, 0);
        if (!name.isEmpty())
            names << name;
    }
    return names;
}

// Konversation's own commands (OutputFilter's) that adIRC does not run the
// same way, or not at all
bool konversationOnly(const QString &name)
{
    static const QStringList own{
        QStringLiteral("aaway"),    QStringLiteral("aback"),     QStringLiteral("ame"),
        QStringLiteral("amsg"),     QStringLiteral("aunaway"),   QStringLiteral("ban"),
        QStringLiteral("charset"),  QStringLiteral("clear"),     QStringLiteral("close"),
        QStringLiteral("cycle"),    QStringLiteral("dcc"),       QStringLiteral("dehop"),
        QStringLiteral("delkey"),   QStringLiteral("disconnect"), QStringLiteral("dns"),
        QStringLiteral("encoding"), QStringLiteral("exec"),      QStringLiteral("hop"),
        QStringLiteral("ignore"),   QStringLiteral("keyx"),      QStringLiteral("kickban"),
        QStringLiteral("kill"),     QStringLiteral("konsole"),   QStringLiteral("notify"),
        QStringLiteral("omsg"),     QStringLiteral("onotice"),   QStringLiteral("oper"),
        QStringLiteral("ping"),     QStringLiteral("queuetuner"), QStringLiteral("quit"),
        QStringLiteral("reconnect"), QStringLiteral("say"),      QStringLiteral("sayversion"),
        QStringLiteral("server"),   QStringLiteral("setkey"),    QStringLiteral("showkey"),
        QStringLiteral("smsg"),     QStringLiteral("unban"),     QStringLiteral("unignore"),
    };
    return own.contains(name);
}

// The name adIRC gives a command of Konversation's that it runs the same
// way: /m is /msg, /unaway /back, /unvoice /devoice
QString sameCommand(const QString &name)
{
    static const QHash<QString, QString> same{
        {QStringLiteral("join"), QStringLiteral("join")},       {QStringLiteral("j"), QStringLiteral("j")},
        {QStringLiteral("part"), QStringLiteral("part")},       {QStringLiteral("leave"), QStringLiteral("leave")},
        {QStringLiteral("msg"), QStringLiteral("msg")},         {QStringLiteral("m"), QStringLiteral("msg")},
        {QStringLiteral("query"), QStringLiteral("query")},     {QStringLiteral("me"), QStringLiteral("me")},
        {QStringLiteral("notice"), QStringLiteral("notice")},   {QStringLiteral("nick"), QStringLiteral("nick")},
        {QStringLiteral("topic"), QStringLiteral("topic")},     {QStringLiteral("kick"), QStringLiteral("kick")},
        {QStringLiteral("invite"), QStringLiteral("invite")},   {QStringLiteral("names"), QStringLiteral("names")},
        {QStringLiteral("ctcp"), QStringLiteral("ctcp")},       {QStringLiteral("list"), QStringLiteral("list")},
        {QStringLiteral("quote"), QStringLiteral("quote")},     {QStringLiteral("raw"), QStringLiteral("raw")},
        {QStringLiteral("op"), QStringLiteral("op")},           {QStringLiteral("deop"), QStringLiteral("deop")},
        {QStringLiteral("voice"), QStringLiteral("voice")},     {QStringLiteral("devoice"), QStringLiteral("devoice")},
        {QStringLiteral("unvoice"), QStringLiteral("devoice")}, {QStringLiteral("away"), QStringLiteral("away")},
        {QStringLiteral("back"), QStringLiteral("back")},       {QStringLiteral("unaway"), QStringLiteral("back")},
    };
    return same.value(name);
}

// A line Konversation sends to the server as it is: through /quote when
// adIRC would read it as one of its own commands (/msg, /away, /help...),
// but those it sends the same way (/mode, /whois...)
QString raw(const QString &text)
{
    static const QStringList asSent{
        QStringLiteral("join"),  QStringLiteral("mode"), QStringLiteral("whois"), QStringLiteral("nick"),
        QStringLiteral("names"), QStringLiteral("list"), QStringLiteral("invite"),
    };
    // adIRC's commands (IrcSession::processCommand, runConnectCommands)
    static const QStringList adirc{
        QStringLiteral("j"),          QStringLiteral("part"),    QStringLiteral("leave"),
        QStringLiteral("msg"),        QStringLiteral("privmsg"), QStringLiteral("query"),
        QStringLiteral("q"),          QStringLiteral("me"),      QStringLiteral("notice"),
        QStringLiteral("quit"),       QStringLiteral("disconnect"), QStringLiteral("connect"),
        QStringLiteral("reconnect"),  QStringLiteral("server"),  QStringLiteral("topic"),
        QStringLiteral("wi"),         QStringLiteral("away"),    QStringLiteral("back"),
        QStringLiteral("op"),         QStringLiteral("deop"),    QStringLiteral("voice"),
        QStringLiteral("devoice"),    QStringLiteral("kick"),    QStringLiteral("ctcp"),
        QStringLiteral("dcc"),        QStringLiteral("raw"),     QStringLiteral("quote"),
        QStringLiteral("close"),      QStringLiteral("clear"),   QStringLiteral("ignore"),
        QStringLiteral("unignore"),   QStringLiteral("notify"),  QStringLiteral("unnotify"),
        QStringLiteral("friends"),    QStringLiteral("channel"), QStringLiteral("help"),
    };
    QString name = text.section(u' ', 0, 0).toLower();
    if (name.startsWith(u'/'))
        name.remove(0, 1);
    return adirc.contains(name) && !asSent.contains(name) ? QStringLiteral("quote ") + text : text;
}

// The commands on connect of a network (ConnectCommands), as Konversation
// runs them (Server::autoCommandsAndChannels, OutputFilter::parse): %nick
// as the nick ($me), split at ";", their spaces simplified. A line that
// starts with the command character ("/") is a command: an alias of the
// user's, or a command of Konversation's own, left out, but those adIRC
// runs the same way (/m as /msg, /umode as /mode $me); any other is sent
// to the server as it is, as a line without it. Left out as well, those
// that hold a password, and those with the formatting codes Konversation
// replaces (%B, %C...)
void addCommands(ClientConfig::Network &n, const QString &value, const Commands &how)
{
    static const QRegularExpression formatting(QStringLiteral("%[BCGIOSRUM%]"));
    QString all = value;
    all.replace(QLatin1String("%nick"), QLatin1String("$me"));
    for (const QString &item : all.split(u';', Qt::SkipEmptyParts)) {
        const QString line = item.simplified();
        if (line.isEmpty())
            continue;
        const bool command = line.startsWith(how.commandChar);
        const QString body = command ? line.mid(how.commandChar.size()) : line;
        if (ClientConfig::holdsPassword(body)) {
            ++n.commandsLeftOut;
            continue;
        }
        if (how.expansion && line.contains(formatting)) {
            ++n.scriptedCommandsLeftOut;
            continue;
        }
        if (!command) {
            n.commands << raw(body);
            continue;
        }
        const QString first = body.section(u' ', 0, 0);
        const QString rest = body.section(u' ', 1);
        const QString name = first.toLower();
        if (how.aliases.contains(first) || konversationOnly(name)) {
            ++n.scriptedCommandsLeftOut;
        } else if (name == QLatin1String("umode")) {
            n.commands << QStringLiteral("mode $me") + (rest.isEmpty() ? QString() : u' ' + rest);
        } else if (const QString same = sameCommand(name); !same.isEmpty()) {
            n.commands << (rest.isEmpty() ? same : same + u' ' + rest);
        } else if (!body.isEmpty()) {
            n.commands << raw(body);
        }
    }
}

// The ignore list ([Ignore List], "Ignore0=mask,flags"...), for what each
// mask ignores (Konversation's DCC and invitations the other way round
// from adIRC's); its exceptions left out, and the masks with a "?",
// Konversation's own character but one of adIRC's wildcards
void addIgnores(ClientConfig &config, const KConfigFile &rc)
{
    const QString group = QStringLiteral("Ignore List");
    IgnoreList ignores;
    for (int i = 0;; ++i) {
        const std::optional<QString> entry = rc.value(group, QStringLiteral("Ignore%1").arg(i));
        if (!entry)
            break;
        const QStringList parts = entry->split(u',');
        if (parts.size() < 2)
            continue;
        const QString mask = parts.at(0).trimmed();
        const quint32 flags = quint32(parts.at(1).toInt());
        if (mask.isEmpty())
            continue;
        if (flags & 0x80000000u) {
            ++config.ignoreExceptionsLeftOut;
            continue;
        }
        IgnoreList::Types types;
        const std::pair<quint32, IgnoreList::Type> kinds[] = {
            {0x01, IgnoreList::Channel}, {0x02, IgnoreList::Private}, {0x04, IgnoreList::Notice},
            {0x08, IgnoreList::Ctcp},    {0x10, IgnoreList::Dcc},     {0x20, IgnoreList::Invite},
        };
        for (const auto &[bit, type] : kinds) {
            if (flags & bit)
                types |= type;
        }
        if (!types)
            continue;
        if (mask.contains(u'?')) {
            ++config.ignoresLeftOut;
            continue;
        }
        ignores.add({IgnoreList::normalizedMask(mask), types});
    }
    config.ignores = ignores.toLines();
}

void addWord(QStringList &list, const QString &word)
{
    if (!word.isEmpty() && !list.contains(word, Qt::CaseInsensitive))
        list << word;
}

// The highlights (Highlight0, Highlight1...). Konversation finds a pattern
// anywhere in a message, in any case, as adIRC finds "*pattern*" (without
// the "*" at an end where the pattern has a space); a regular expression
// as /.../, and as one the patterns that hold adIRC's wildcards or are
// written /like this/. Left out, those of some chat windows only, those
// that only colour the line, without a notification, and the regular
// expressions that are not valid
void addHighlights(ClientConfig &config, const KConfigFile &rc)
{
    static const QRegularExpression separators(QStringLiteral("[,;]"));
    for (int i = 0; rc.hasGroup(QStringLiteral("Highlight%1").arg(i)); ++i) {
        const QString group = QStringLiteral("Highlight%1").arg(i);
        const QString pattern = rc.text(group, QStringLiteral("Pattern"));
        if (pattern.trimmed().isEmpty())
            continue;
        const bool regex = rc.flag(group, QStringLiteral("RegExp"), false);
        const bool windows = !rc.text(group, QStringLiteral("ChatWindows")).split(separators, Qt::SkipEmptyParts).isEmpty();
        if (windows || !rc.flag(group, QStringLiteral("Notify"), true)
            || (regex && !QRegularExpression(pattern).isValid())) {
            addWord(config.highlightsLeftOut, regex ? u'/' + pattern + u'/' : pattern.trimmed());
            continue;
        }
        if (regex)
            addWord(config.highlightWords, u'/' + pattern + u'/');
        else if (pattern.contains(u'*') || pattern.contains(u'?') || Highlighter::isPattern(pattern.trimmed()))
            addWord(config.highlightWords, u'/' + QRegularExpression::escape(pattern) + u'/');
        else
            addWord(config.highlightWords, (pattern.front().isSpace() ? QString() : QStringLiteral("*"))
                                               + pattern.trimmed()
                                               + (pattern.back().isSpace() ? QString() : QStringLiteral("*")));
    }
}

// konversationrc in the folder chosen, or in the one it holds: a home
// folder's .config, a user's folder's AppData\Local...
QString configFile(const QString &folder)
{
    const QFileInfo chosen(folder);
    if (chosen.isFile() && chosen.fileName() == QLatin1String("konversationrc"))
        return chosen.filePath();
    const QDir dir(folder);
    for (const char *sub : {"", ".config", "AppData/Local", "Local", "Library/Preferences",
                            ".var/app/org.kde.konversation/config"}) {
        const QString base = *sub ? dir.filePath(QString::fromLatin1(sub)) : dir.path();
        const QString path = base + QStringLiteral("/konversationrc");
        if (QFileInfo(path).isFile())
            return path;
    }
    return {};
}

} // namespace

QString KonversationConfig::defaultFolder()
{
    // KConfig's folder, Qt's GenericConfigLocation
    QStringList candidates;
#if defined(Q_OS_WIN)
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    if (!local.isEmpty())
        candidates << QDir::fromNativeSeparators(local);
#elif defined(Q_OS_MACOS)
    candidates << QDir::homePath() + QStringLiteral("/Library/Preferences");
#else
    const QString xdg = qEnvironmentVariable("XDG_CONFIG_HOME");
    candidates << (xdg.isEmpty() ? QDir::homePath() + QStringLiteral("/.config") : xdg);
    // Konversation's Flatpak
    candidates << QDir::homePath() + QStringLiteral("/.var/app/org.kde.konversation/config");
#endif
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c + QStringLiteral("/konversationrc")).isFile())
            return QDir::cleanPath(c);
    }
    return {};
}

ClientConfig KonversationConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("konversation");
    if (folder.trimmed().isEmpty())
        return config;
    config.folder = QDir::cleanPath(QDir(folder).absolutePath());
    const KConfigFile rc(configFile(folder));
    config.found = rc.found();
    if (!config.found)
        return config;

    const QList<Identity> identities = readIdentities(rc);
    if (!identities.isEmpty()) {
        config.nick = identities.first().nick;
        config.user = identities.first().user;
        config.realName = identities.first().realName;
    }
    Commands how;
    how.commandChar = rc.text(QStringLiteral("General Options"), QStringLiteral("CommandChar"), how.commandChar);
    if (how.commandChar.isEmpty())
        how.commandChar = QStringLiteral("/");
    how.expansion = !rc.flag(QStringLiteral("Flags"), QStringLiteral("DisableExpansion"), false);
    how.aliases = aliasNames(rc);

    // The networks, in the order of Konversation's list
    for (const QString &group : rc.numbered(QStringLiteral("ServerGroup"))) {
        ClientConfig::Network n;
        // The first server, which Konversation connects to; all of them to
        // know the network again
        int port = 0;
        bool serverPassword = false;
        for (const QString &server : rc.list(group, QStringLiteral("ServerList"))) {
            const QString host = rc.text(server, QStringLiteral("Server")).trimmed();
            if (host.isEmpty())
                continue;
            if (n.host.isEmpty()) {
                n.host = host;
                n.tls = rc.flag(server, QStringLiteral("SSLEnabled"), false);
                port = rc.number(server, QStringLiteral("Port"), 0);
                serverPassword = !rc.text(server, QStringLiteral("Password")).isEmpty();
            }
            if (!n.hosts.contains(host.toLower()))
                n.hosts << host.toLower();
        }
        if (n.host.isEmpty())
            continue;
        const Identity *identity = identityByName(identities, rc.text(group, QStringLiteral("Identity")));
        const QString auth = identity ? identity->authType : QString();
        // A client certificate goes with TLS
        if (auth == QLatin1String("saslexternal") || auth == QLatin1String("pemclientcert"))
            n.tls = true;
        n.port = port > 0 && port <= 65535 ? quint16(port) : (n.tls ? 6697 : 6667);
        n.name = rc.text(group, QStringLiteral("Name")).trimmed();
        if (n.name.isEmpty())
            n.name = n.host;
        if (identity) {
            n.nick = identity->nick;
            n.user = identity->user;
            n.realName = identity->realName;
        }
        addCommands(n, rc.text(group, QStringLiteral("ConnectCommands")), how);

        // The channels to join: those Konversation joins (channel names),
        // those with a key left out
        bool onlyKonversations = true;
        for (const QString &channel : rc.list(group, QStringLiteral("AutoJoinChannels"))) {
            const QString name = rc.text(channel, QStringLiteral("Name")).trimmed();
            if (name.isEmpty())
                continue;
            if (name.compare(QLatin1String("#konversation"), Qt::CaseInsensitive) != 0)
                onlyKonversations = false;
            if (!QStringView(u"#&+!").contains(name.front()))
                continue;
            QStringList &list = rc.text(channel, QStringLiteral("Password")).isEmpty() ? n.channels
                                                                                         : n.keyedChannelsLeftOut;
            if (!list.contains(name, Qt::CaseInsensitive))
                list << name;
        }
        n.autoConnect = rc.flag(group, QStringLiteral("AutoConnect"), false);

        // Signing in, as Konversation does (Server::socketConnected,
        // registerWithServices): SASL EXTERNAL, or a client certificate; SASL
        // PLAIN with the account and its password; the identity's server
        // password, else the server's; else NickServ, with its bot, command
        // and password
        if (auth == QLatin1String("saslexternal") || auth == QLatin1String("pemclientcert")) {
            n.login = ClientConfig::Login::SaslExternal;
        } else if (auth == QLatin1String("saslplain") && !identity->saslAccount.isEmpty() && identity->password) {
            n.login = ClientConfig::Login::Sasl;
            n.saslUser = identity->saslAccount;
        } else if ((auth == QLatin1String("serverpw") && identity->password) || serverPassword) {
            n.login = ClientConfig::Login::ServerPassword;
        } else if (auth == QLatin1String("nickserv") && identity->password && !identity->bot.isEmpty()
                   && !identity->nickservCommand.isEmpty()) {
            n.login = ClientConfig::Login::NickServ;
        }

        // The notify list: the friends
        const QStringList notify = rc.text(group, QStringLiteral("NotifyList")).split(u' ', Qt::SkipEmptyParts);
        for (const QString &nick : notify) {
            if (!config.friends.contains(nick, Qt::CaseInsensitive))
                config.friends << nick;
        }

        // Used: any network but those Konversation lists for everybody
        // (libera, freenode before, with #konversation), unless the user
        // joined channels there, connects at startup, set commands, friends
        // or a server password
        bool history = false;
        for (const QString &channel : rc.list(group, QStringLiteral("ChannelHistory")))
            history = history || !rc.text(channel, QStringLiteral("Name")).isEmpty();
        const bool stock = (n.name.compare(QLatin1String("libera"), Qt::CaseInsensitive) == 0
                            || n.name.compare(QLatin1String("freenode"), Qt::CaseInsensitive) == 0)
                           && onlyKonversations;
        n.used = !stock || n.autoConnect || history || !n.commands.isEmpty() || n.commandsLeftOut > 0
                 || n.scriptedCommandsLeftOut > 0 || !notify.isEmpty() || serverPassword;
        config.networks << n;
    }
    addIgnores(config, rc);
    addHighlights(config, rc);
    return config;
}
