// SPDX-License-Identifier: GPL-3.0-or-later
#include "xchatconfig.h"

#include "highlighter.h"
#include "ignorelist.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace {

// The flags of a network (F=), as XChat's servlist.h has them; a network
// it adds has FLAG_CYCLE, FLAG_USE_GLOBAL and FLAG_USE_PROXY
enum Flag { UseGlobal = 2, UseSsl = 4, AutoConnect = 8, Favorite = 64, NewNetwork = 1 | 2 | 16 };

// What an entry of ignore.conf ignores (type =), as in XChat's ignore.h
enum IgnoreType { IgPrivate = 1, IgNotice = 2, IgChannel = 4, IgCtcp = 8, IgInvite = 16, IgUnignore = 32, IgDcc = 128 };

// A file's lines, split at "\n", without the "\r" of a file written on
// Windows; *found whether there is one
QStringList readLines(const QString &path, bool *found = nullptr)
{
    QFile file(path);
    const bool open = file.open(QIODevice::ReadOnly);
    if (found)
        *found = open;
    if (!open)
        return {};
    QStringList lines = ClientConfig::decode(file.readAll()).split(u'\n');
    for (QString &line : lines) {
        if (line.endsWith(u'\r'))
            line.chop(1);
    }
    return lines;
}

// How XChat reads its settings (cfg_get_str: xchat.conf, ignore.conf):
// from line `from` on, the first that starts with the name, in any case,
// then spaces, an "=" and spaces; the value runs to the end of the line.
// The line's index, -1 if there is none
qsizetype findSetting(const QStringList &lines, QStringView name, qsizetype from, QString *value)
{
    for (qsizetype i = from; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (!line.startsWith(name, Qt::CaseInsensitive))
            continue;
        qsizetype at = name.size();
        while (at < line.size() && line.at(at) == u' ')
            ++at;
        if (at < line.size() && line.at(at) == u'=')
            ++at;
        while (at < line.size() && line.at(at) == u' ')
            ++at;
        *value = line.mid(at);
        return i;
    }
    return -1;
}

QString setting(const QStringList &lines, QStringView name, const QString &fallback = {})
{
    QString value;
    return findSetting(lines, name, 0, &value) < 0 ? fallback : value;
}

// atoi: the number the text starts with, 0 if there is none
int leadingNumber(const QString &text)
{
    static const QRegularExpression number(QStringLiteral("^\\s*([+-]?[0-9]+)"));
    const QRegularExpressionMatch match = number.match(text);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

void addWord(QStringList &list, const QString &word)
{
    if (!word.isEmpty() && !list.contains(word, Qt::CaseInsensitive))
        list << word;
}

// The masks of a list of xchat.conf (irc_extra_hilight, irc_no_hilight,
// irc_nick_hilight): separated by spaces or commas (alert_match_word)
QStringList masks(const QString &text)
{
    static const QRegularExpression separators(QStringLiteral("[ ,]+"));
    QStringList out;
    for (const QString &mask : text.split(separators, Qt::SkipEmptyParts))
        addWord(out, mask);
    return out;
}

// A mask with "\*" or "\?": a star or a question mark for itself in XChat
// (match), one of adIRC's wildcards
bool escapesWildcard(const QString &mask)
{
    return mask.contains(QLatin1String("\\*")) || mask.contains(QLatin1String("\\?"));
}

struct UserCommand
{
    QString name;
    QString command;
};

// XChat's user commands (Settings › User Commands): those of commands.conf
// ("NAME" then "CMD" lines, list_load_from_data), or those XChat comes with
// when there is none (xchat.c's defaultconf_commands)
QList<UserCommand> userCommands(const QString &folder)
{
    bool found = false;
    QStringList lines = readLines(QDir(folder).filePath(QStringLiteral("commands.conf")), &found);
    if (!found) {
        return {
            {QStringLiteral("ACTION"), QStringLiteral("me &2")},
            {QStringLiteral("AME"), QStringLiteral("allchan me &2")},
            {QStringLiteral("ANICK"), QStringLiteral("allserv nick &2")},
            {QStringLiteral("AMSG"), QStringLiteral("allchan say &2")},
            {QStringLiteral("BANLIST"), QStringLiteral("quote MODE %c +b")},
            {QStringLiteral("CHAT"), QStringLiteral("dcc chat %2")},
            {QStringLiteral("DIALOG"), QStringLiteral("query %2")},
            {QStringLiteral("DMSG"), QStringLiteral("msg =%2 &3")},
            {QStringLiteral("EXIT"), QStringLiteral("quit")},
            {QStringLiteral("GREP"), QStringLiteral("lastlog -r &2")},
            {QStringLiteral("J"), QStringLiteral("join &2")},
            {QStringLiteral("KILL"), QStringLiteral("quote KILL %2 :&3")},
            {QStringLiteral("LEAVE"), QStringLiteral("part &2")},
            {QStringLiteral("M"), QStringLiteral("msg &2")},
            {QStringLiteral("ONOTICE"), QStringLiteral("notice @%c &2")},
            {QStringLiteral("RAW"), QStringLiteral("quote &2")},
            {QStringLiteral("SERVHELP"), QStringLiteral("quote HELP")},
            {QStringLiteral("SPING"), QStringLiteral("ping")},
            {QStringLiteral("SQUERY"), QStringLiteral("quote SQUERY %2 :&3")},
            {QStringLiteral("SSLSERVER"), QStringLiteral("server -ssl &2")},
            {QStringLiteral("SV"), QStringLiteral("echo xchat %v %m")},
            {QStringLiteral("UMODE"), QStringLiteral("mode %n &2")},
            {QStringLiteral("UPTIME"), QStringLiteral("quote STATS u")},
            {QStringLiteral("VER"), QStringLiteral("ctcp %2 VERSION")},
            {QStringLiteral("VERSION"), QStringLiteral("ctcp %2 VERSION")},
            {QStringLiteral("WALLOPS"), QStringLiteral("quote WALLOPS :&2")},
            {QStringLiteral("WII"), QStringLiteral("quote WHOIS %2 %2")},
        };
    }
    // XChat leaves out a last line without "\n" (buf_get_line)
    if (!lines.isEmpty())
        lines.removeLast();
    QList<UserCommand> commands;
    QString name;
    for (const QString &line : std::as_const(lines)) {
        if (line.startsWith(u'#'))
            continue;
        if (line.startsWith(QLatin1String("NAME "), Qt::CaseInsensitive)) {
            name = line.mid(5);
        } else if (line.startsWith(QLatin1String("CMD "), Qt::CaseInsensitive) && !name.isEmpty()) {
            const QString command = line.mid(4);
            // What XChat before 2.8 had (list_addentry)
            if (command != QLatin1String("away") || name != QLatin1String("BACK"))
                commands.append({name, command});
            name.clear();
        }
    }
    return commands;
}

// A command line's words, as XChat splits it (process_data_init): word 1
// the command, then at spaces, but in quotes, the quotes taken out (two
// make one); and the line from each word (word_eol)
struct Words
{
    QStringList words{QString(), QString()};
    QStringList lines;

    QString word(int i) const { return words.value(i); }
    QString from(int i) const { return lines.value(i); }
};

Words splitWords(const QString &line, bool quotes)
{
    Words w;
    w.lines = {QString(), line};
    bool space = false;
    bool quoted = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (c == u'"' && quotes) {
            if (i + 1 < line.size() && line.at(i + 1) == u'"') {
                ++i;
                w.words.last() += c;
                space = false;
                continue;
            }
            if (quoted)
                space = false;
            quoted = !quoted;
            continue;
        }
        if (c == u' ' && !quoted) {
            if (!space) {
                w.words.append(QString());
                w.lines.append(line.mid(i + 1));
                space = true;
            }
            continue;
        }
        space = false;
        w.words.last() += c;
    }
    return w;
}

enum class Filled { Done, BadArguments, Scripted };

// A user command filled in as XChat does (auto_insert, user_command): %1
// to %9 the words of the line, &1 to &9 the line from them, %n the nick
// ($me), %e the network, %a %d %h %s nothing, %% a "%". Its other codes
// (the channel, the time, the date, its version, the system, a character
// by its number) are XChat's own; with a word missing, XChat sends nothing
Filled fill(const QString &command, const Words &words, const QString &network, QString *out)
{
    out->clear();
    const auto digit = [&command](qsizetype i) {
        return i < command.size() && command.at(i) >= u'0' && command.at(i) <= u'9';
    };
    for (qsizetype i = 0; i < command.size(); ++i) {
        const QChar c = command.at(i);
        if (c != u'%' && c != u'&') {
            *out += c;
            continue;
        }
        if (digit(i + 1)) {
            if (digit(i + 2) && digit(i + 3))
                return Filled::Scripted;
            const int n = command.at(i + 1).digitValue();
            if (words.word(n).isEmpty())
                return Filled::BadArguments;
            *out += c == u'%' ? words.word(n) : words.from(n);
            ++i;
            continue;
        }
        if (c == u'&') {
            *out += c;
            continue;
        }
        switch (i + 1 < command.size() ? command.at(i + 1).unicode() : char16_t(0)) {
        case u'%':
            *out += u'%';
            ++i;
            break;
        case u'a':
        case u'd':
        case u'h':
        case u's':
            ++i;
            break;
        case u'e':
            *out += network;
            ++i;
            break;
        case u'n':
            *out += QStringLiteral("$me");
            ++i;
            break;
        case u'c':
        case u'm':
        case u't':
        case u'v':
        case u'y':
            return Filled::Scripted;
        default:
            *out += c;
            break;
        }
    }
    return Filled::Done;
}

// The commands of the plugins XChat comes with (the timer, Python, Perl,
// Tcl): they come before all the others
bool pluginCommand(const QString &name)
{
    static const QStringList plugins{
        QStringLiteral("timer"),  QStringLiteral("py"),        QStringLiteral("tcl"),
        QStringLiteral("source"), QStringLiteral("reload"),    QStringLiteral("reloadall"),
        QStringLiteral("unloadall"), QStringLiteral("pl_reload"),
    };
    return plugins.contains(name);
}

// XChat's own commands (outbound.c's xc_cmds) that adIRC runs the same way
bool sameCommand(const QString &name)
{
    static const QStringList same{
        QStringLiteral("away"),   QStringLiteral("back"),  QStringLiteral("ctcp"),  QStringLiteral("deop"),
        QStringLiteral("devoice"), QStringLiteral("invite"), QStringLiteral("join"), QStringLiteral("kick"),
        QStringLiteral("list"),   QStringLiteral("me"),    QStringLiteral("mode"),  QStringLiteral("msg"),
        QStringLiteral("names"),  QStringLiteral("nick"),  QStringLiteral("notice"), QStringLiteral("op"),
        QStringLiteral("part"),   QStringLiteral("query"), QStringLiteral("quote"), QStringLiteral("topic"),
        QStringLiteral("voice"),
    };
    return same.contains(name);
}

// Its others, which adIRC does not run the same way, or not at all
bool xchatOnly(const QString &name)
{
    static const QStringList own{
        QStringLiteral("addbutton"), QStringLiteral("allchan"),  QStringLiteral("allchanl"),  QStringLiteral("allserv"),
        QStringLiteral("ban"),       QStringLiteral("chanopt"),  QStringLiteral("charset"),   QStringLiteral("clear"),
        QStringLiteral("close"),     QStringLiteral("country"),  QStringLiteral("cycle"),     QStringLiteral("dcc"),
        QStringLiteral("debug"),     QStringLiteral("dehop"),    QStringLiteral("delbutton"), QStringLiteral("discon"),
        QStringLiteral("dns"),       QStringLiteral("echo"),     QStringLiteral("exec"),      QStringLiteral("execcont"),
        QStringLiteral("execkill"),  QStringLiteral("execstop"), QStringLiteral("execwrite"), QStringLiteral("flushq"),
        QStringLiteral("gate"),      QStringLiteral("getfile"),  QStringLiteral("getint"),    QStringLiteral("getstr"),
        QStringLiteral("ghost"),     QStringLiteral("gui"),      QStringLiteral("help"),      QStringLiteral("hop"),
        QStringLiteral("id"),        QStringLiteral("ignore"),   QStringLiteral("kickban"),   QStringLiteral("killall"),
        QStringLiteral("lagcheck"),  QStringLiteral("lastlog"),  QStringLiteral("load"),      QStringLiteral("mdehop"),
        QStringLiteral("mdeop"),     QStringLiteral("menu"),     QStringLiteral("mkick"),     QStringLiteral("mop"),
        QStringLiteral("nctcp"),     QStringLiteral("newserver"), QStringLiteral("notify"),   QStringLiteral("ping"),
        QStringLiteral("quit"),      QStringLiteral("reconnect"), QStringLiteral("recv"),     QStringLiteral("say"),
        QStringLiteral("send"),      QStringLiteral("servchan"), QStringLiteral("server"),    QStringLiteral("set"),
        QStringLiteral("setcursor"), QStringLiteral("settab"),   QStringLiteral("settext"),   QStringLiteral("splay"),
        QStringLiteral("tray"),      QStringLiteral("unban"),    QStringLiteral("unignore"),  QStringLiteral("unload"),
        QStringLiteral("url"),       QStringLiteral("uselect"),  QStringLiteral("userlist"),  QStringLiteral("wallchan"),
        QStringLiteral("wallchop"),
    };
    return own.contains(name);
}

// How XChat runs the commands on connect
struct Commands
{
    QList<UserCommand> userCommands;
    // Whether it turns its % codes into formatting (input_perc_color):
    // %B, %C..., and %123 with input_perc_ascii
    bool formatting = false;
    QRegularExpression codes;
};

// What a command on connect comes to
struct Ran
{
    QStringList lines;
    bool scripted = false;
    int calls = 0;
};

// A line as XChat runs it (handle_command): a command of a plugin it comes
// with; else the user commands of that name, all of them, filled in; else
// one of its own commands; else the line goes to the server as it is
void run(const QString &line, const Commands &how, const QString &network, int depth, Ran &ran)
{
    // XChat stops 100 user commands deep; user commands that call each
    // other over and over stop here as well
    if (depth > 99 || ++ran.calls > 1000 || (how.formatting && line.contains(how.codes))) {
        ran.scripted = true;
        return;
    }
    Words words = splitWords(line, true);
    const QString name = words.word(1);
    const QString lower = name.toLower();
    if (pluginCommand(lower)) {
        ran.scripted = true;
        return;
    }
    // Its /join, /part and /uselect keep the quotes in their words
    if (lower == QLatin1String("join") || lower == QLatin1String("part") || lower == QLatin1String("uselect"))
        words = splitWords(line, false);
    bool user = false;
    for (const UserCommand &u : how.userCommands) {
        if (u.name.compare(name, Qt::CaseInsensitive) != 0)
            continue;
        user = true;
        QString filled;
        switch (fill(u.command, words, network, &filled)) {
        case Filled::Done:
            run(filled, how, network, depth + 1, ran);
            break;
        case Filled::Scripted:
            ran.scripted = true;
            break;
        case Filled::BadArguments:
            break;
        }
    }
    if (user)
        return;
    // One space after the command, as XChat finds the words after it
    const QString rest = line.section(u' ', 1).trimmed();
    if (sameCommand(lower))
        ran.lines << (rest.isEmpty() ? name : name + u' ' + rest);
    else if (xchatOnly(lower))
        ran.scripted = true;
    else if (!line.isEmpty())
        ran.lines << ClientConfig::sentAsIs(line);
}

// A command on connect of the network (C=), run at the end of the MOTD
// without the "/" before it (inbound_exec_eom_cmd): left out when it holds
// a password, or when it uses what is XChat's own
void addCommand(ClientConfig::Network &n, const QString &value, const Commands &how, const QString &network)
{
    QString line = value.trimmed();
    if (line.startsWith(u'/'))
        line = line.mid(1).trimmed();
    if (line.isEmpty())
        return;
    Ran ran;
    run(line, how, network, 0, ran);
    if (ClientConfig::holdsPassword(line) || std::any_of(ran.lines.cbegin(), ran.lines.cend(), ClientConfig::holdsPassword))
        ++n.commandsLeftOut;
    else if (ran.scripted)
        ++n.scriptedCommandsLeftOut;
    else
        n.commands << ran.lines;
}

// The channels to join (J=), as XChat reads them (joinlist_split): up to
// the first space, separated by commas, up to an empty one; their keys
// after it, in the same order
QList<std::pair<QString, QString>> joinList(const QString &autojoin)
{
    QList<std::pair<QString, QString>> out;
    const qsizetype space = autojoin.indexOf(u' ');
    const QStringList names = (space < 0 ? autojoin : autojoin.left(space)).split(u',');
    const QStringList keys = space < 0 ? QStringList() : autojoin.mid(space + 1).section(u' ', 0, 0).split(u',');
    for (qsizetype i = 0; i < names.size(); ++i) {
        if (names.at(i).isEmpty())
            break;
        out.append({names.at(i), keys.value(i)});
    }
    return out;
}

// A server of the network: "host", "host/port", or "host/+port" for SSL
// (servlist_connect); -1 without a port
void splitServer(const QString &server, QString *host, int *port, bool *ssl)
{
    const qsizetype slash = server.lastIndexOf(u'/');
    *host = (slash < 0 ? server : server.left(slash)).trimmed();
    *port = -1;
    if (slash < 0)
        return;
    QString text = server.mid(slash + 1);
    if (text.startsWith(u'+')) {
        *ssl = true;
        text.remove(0, 1);
    }
    *port = leadingNumber(text);
}

// The files of xchatlogs, their paths from it
QStringList logFiles(const QString &folder)
{
    QStringList files;
    const QDir logs(QDir(folder).filePath(QStringLiteral("xchatlogs")));
    QDirIterator it(logs.path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << logs.relativeFilePath(it.next());
    return files;
}

// Whether XChat kept logs of the network: in xchatlogs, where its log mask
// puts them (irc_logmask, "%n-%c.log"): %n the network, as it is; %c the
// channel, %s the server and strftime's codes for the date
bool logged(const QStringList &files, const QString &mask, const QString &network)
{
#ifdef Q_OS_WIN
    const bool absolute = mask.startsWith(u'/') || (mask.size() > 1 && mask.at(1) == u':');
#else
    const bool absolute = mask.startsWith(u'/');
#endif
    if (files.isEmpty() || mask.isEmpty() || absolute)
        return false;
    QString pattern;
    for (qsizetype i = 0; i < mask.size(); ++i) {
        const QChar c = mask.at(i);
        if (c == u'%' && i + 1 < mask.size()) {
            const QChar code = mask.at(++i);
            if (code == u'n')
                pattern += QRegularExpression::escape(network);
            else if (code == u'%')
                pattern += u'%';
            else
                pattern += QStringLiteral(".*");
#ifdef Q_OS_WIN
        } else if (c == u'/' || c == u'\\') {
#else
        } else if (c == u'/') {
#endif
            pattern += u'/';
        } else {
            pattern += QRegularExpression::escape(QString(c));
        }
    }
    const QRegularExpression re(QRegularExpression::anchoredPattern(pattern), QRegularExpression::CaseInsensitiveOption);
    return std::any_of(files.cbegin(), files.cend(), [&re](const QString &file) { return re.match(file).hasMatch(); });
}

struct RawNetwork
{
    QString name;
    QString nick;
    QString user;
    QString realName;
    bool password = false; // P=, the server's
    bool nickServ = false; // B=, NickServ's
    QString autojoin;
    QStringList commands;
    int flags = NewNetwork;
    int selected = 0;
    QStringList servers;
    QString encoding; // E=
};

// servlist_.conf, as XChat reads it (servlist_load): "N=name" starts a
// network, then a line for each of its settings, the letter, a character
// ("=") and the value; the last of each, but the servers (S=) and the
// commands on connect (C=), one on each line
QList<RawNetwork> readServlist(const QString &path)
{
    QList<RawNetwork> networks;
    for (const QString &line : readLines(path)) {
        if (line.size() < 2)
            continue;
        const QString value = line.mid(2);
        if (!networks.isEmpty()) {
            RawNetwork &r = networks.last();
            switch (line.at(0).unicode()) {
            case u'I':
                r.nick = value.trimmed();
                break;
            case u'U':
                r.user = value.trimmed();
                break;
            case u'R':
                r.realName = value.trimmed();
                break;
            case u'P':
                // Only whether there is one
                r.password = !value.isEmpty();
                break;
            case u'B':
                r.nickServ = !value.isEmpty();
                break;
            case u'J':
                r.autojoin = value;
                break;
            case u'C':
                r.commands << value;
                break;
            case u'F':
                r.flags = leadingNumber(value);
                break;
            case u'D':
                r.selected = leadingNumber(value);
                break;
            case u'E':
                r.encoding = value;
                break;
            case u'S':
                r.servers << value;
                break;
            default:
                break;
            }
        }
        if (line.at(0) == u'N') {
            networks.append(RawNetwork());
            networks.last().name = value.trimmed();
        }
    }
    return networks;
}

// ignore.conf, as XChat reads it (ignore_load): for each entry, a "mask"
// line, then the next "type" line
void readIgnores(const QString &path, ClientConfig &config)
{
    static const std::pair<int, IgnoreList::Type> types[] = {
        {IgChannel, IgnoreList::Channel}, {IgPrivate, IgnoreList::Private}, {IgNotice, IgnoreList::Notice},
        {IgCtcp, IgnoreList::Ctcp},       {IgInvite, IgnoreList::Invite},   {IgDcc, IgnoreList::Dcc},
    };
    const QStringList lines = readLines(path);
    IgnoreList list;
    for (qsizetype from = 0;;) {
        QString mask;
        QString type;
        const qsizetype maskLine = findSetting(lines, u"mask", from, &mask);
        if (maskLine < 0)
            break;
        const qsizetype typeLine = findSetting(lines, u"type", maskLine + 1, &type);
        if (typeLine < 0)
            break;
        from = typeLine + 1;
        mask = mask.trimmed();
        const int flags = leadingNumber(type);
        if (mask.isEmpty())
            continue;
        if (flags & IgUnignore) {
            ++config.ignoreExceptionsLeftOut;
            continue;
        }
        IgnoreList::Types ignored;
        for (const auto &[bit, adircType] : types) {
            if (flags & bit)
                ignored |= adircType;
        }
        if (!ignored)
            continue;
        if (escapesWildcard(mask)) {
            ++config.ignoresLeftOut;
            continue;
        }
        list.add({IgnoreList::normalizedMask(mask), ignored});
    }
    config.ignores = list.toLines();
}

// notify.conf: "nick" or "nick networks" on each line (notify_load)
QStringList readFriends(const QString &path)
{
    QStringList lines = readLines(path);
    // XChat leaves out a last line without "\n" (waitline)
    if (!lines.isEmpty())
        lines.removeLast();
    QStringList friends;
    for (const QString &line : std::as_const(lines)) {
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        addWord(friends, line.section(u' ', 0, 0).trimmed());
    }
    return friends;
}

// XChat's folder: the one chosen, or the one it holds (a user's folder,
// its AppData, a home folder), or that of a file of XChat's chosen
QString settingsFolder(const QString &folder)
{
    const QFileInfo chosen(folder);
    const QDir dir = chosen.isFile() ? chosen.dir() : QDir(folder);
    for (const char *sub : {"", "X-Chat 2", "Roaming/X-Chat 2", "AppData/Roaming/X-Chat 2", ".xchat2"}) {
        const QString base = *sub ? dir.filePath(QString::fromLatin1(sub)) : dir.path();
        if (QFileInfo(base + QStringLiteral("/servlist_.conf")).isFile()
            || QFileInfo(base + QStringLiteral("/xchat.conf")).isFile())
            return base;
    }
    return {};
}

} // namespace

QString XChatConfig::defaultFolder()
{
    QStringList candidates;
#ifdef Q_OS_WIN
    // The AppData folder of the user's shell folders
    const QString appData = qEnvironmentVariable("APPDATA");
    if (!appData.isEmpty())
        candidates << QDir::fromNativeSeparators(appData) + QStringLiteral("/X-Chat 2");
#else
    candidates << QDir::homePath() + QStringLiteral("/.xchat2");
#endif
    for (const QString &c : std::as_const(candidates)) {
        if (QFileInfo(c + QStringLiteral("/servlist_.conf")).isFile() || QFileInfo(c + QStringLiteral("/xchat.conf")).isFile())
            return QDir::cleanPath(c);
    }
    return {};
}

ClientConfig XChatConfig::read(const QString &folder)
{
    ClientConfig config;
    config.client = QStringLiteral("xchat");
    if (folder.trimmed().isEmpty())
        return config;
    config.folder = QDir::cleanPath(QDir(folder).absolutePath());
    const QString base = settingsFolder(folder);
    config.found = !base.isEmpty();
    if (!config.found)
        return config;
    const QDir dir(base);

    const QStringList settings = readLines(dir.filePath(QStringLiteral("xchat.conf")));
    config.nick = setting(settings, u"irc_nick1").trimmed();
    // XChat keeps what comes before a space: one would break the login
    config.user = setting(settings, u"irc_user_name").section(u' ', 0, 0).trimmed();
    config.realName = setting(settings, u"irc_real_name").trimmed();
    // What XChat writes when it finds no name (GLib's "Unknown"), not one
    if (config.realName == QLatin1String("realname") || config.realName == QLatin1String("Unknown"))
        config.realName.clear();

    // The highlights: whole words, in any case, with * and ? (match), as
    // adIRC finds them; left out, those with a "\" before a wildcard and
    // those adIRC would read as regular expressions (/.../), which XChat
    // never found, a "/" ending a word
    for (const QString &mask : masks(setting(settings, u"irc_extra_hilight"))) {
        if (escapesWildcard(mask) || Highlighter::isPattern(mask))
            addWord(config.highlightsLeftOut, mask);
        else
            addWord(config.highlightWords, mask);
    }
    config.highlightExceptions = masks(setting(settings, u"irc_no_hilight"));
    config.alwaysHighlightLeftOut = masks(setting(settings, u"irc_nick_hilight"));

    Commands how;
    how.userCommands = userCommands(base);
    // Its user commands, when they were saved (not those it comes with)
    if (QFileInfo(QDir(base).filePath(QStringLiteral("commands.conf"))).isFile()) {
        for (const UserCommand &u : std::as_const(how.userCommands))
            ClientConfig::readUserCommands({QStringLiteral("NAME ") + u.name, QStringLiteral("CMD ") + u.command}, config);
    }
    if (leadingNumber(setting(settings, u"input_perc_color")) != 0) {
        how.formatting = true;
        how.codes = QRegularExpression(leadingNumber(setting(settings, u"input_perc_ascii")) != 0
                                           ? QStringLiteral("%(?:[RUBCOH%]|[0-9]{3})")
                                           : QStringLiteral("%[RUBCOH%]"));
    }
    const QStringList logs = logFiles(base);
    const QString logMask = setting(settings, u"irc_logmask", QStringLiteral("%n-%c.log")).trimmed();

    // The networks, in the order of XChat's list
    for (const RawNetwork &r : readServlist(dir.filePath(QStringLiteral("servlist_.conf")))) {
        ClientConfig::Network n;
        // The server selected (D=), else the first, which XChat connects to;
        // all of them to know the network again
        const QString server = r.servers.value(r.selected >= 0 && r.selected < r.servers.size() ? r.selected : 0);
        int port = -1;
        bool ssl = false;
        splitServer(server, &n.host, &port, &ssl);
        for (const QString &s : r.servers) {
            QString host;
            int unusedPort = 0;
            bool unusedSsl = false;
            splitServer(s, &host, &unusedPort, &unusedSsl);
            host = host.toLower();
            if (!host.isEmpty() && !n.hosts.contains(host))
                n.hosts << host;
        }
        if (n.host.isEmpty()) {
            // XChat would not connect: the first server that has a host
            if (n.hosts.isEmpty())
                continue;
            for (const QString &s : r.servers) {
                port = -1;
                ssl = false;
                splitServer(s, &n.host, &port, &ssl);
                if (!n.host.isEmpty())
                    break;
            }
        }
        n.tls = ssl || (r.flags & UseSsl);
        // Without a port, XChat's: 6667, 9999 with SSL
        const int wrapped = port & 0xffff;
        n.port = port >= 0 && wrapped > 0 ? quint16(wrapped) : quint16(n.tls ? 9999 : 6667);
        n.name = r.name.isEmpty() ? n.host : r.name;

        // The global nick and names, or the network's own
        const bool global = r.flags & UseGlobal;
        n.nick = !global && !r.nick.isEmpty() ? r.nick : config.nick;
        n.user = !global && !r.user.isEmpty() ? r.user : config.user;
        n.realName = !global && !r.realName.isEmpty() ? r.realName : config.realName;

        for (const QString &command : r.commands)
            addCommand(n, command, how, r.name);
        for (const auto &[channel, key] : joinList(r.autojoin)) {
            if (n.channels.contains(channel, Qt::CaseInsensitive)
                || n.keyedChannelsLeftOut.contains(channel, Qt::CaseInsensitive))
                continue;
            (key.isEmpty() ? n.channels : n.keyedChannelsLeftOut) << channel;
        }
        n.autoConnect = r.flags & AutoConnect;
        ClientConfig::takeEncoding(n, r.encoding);

        // Signing in, as XChat does: PASS with the server's password
        // (irc_login), else NickServ's IDENTIFY at the end of the MOTD
        if (r.password)
            n.login = ClientConfig::Login::ServerPassword;
        else if (r.nickServ)
            n.login = ClientConfig::Login::NickServ;

        // Used: what the user set up, not the network list XChat comes with
        // (ChatJunkies with #xchat to join)
        const bool stock = r.name.compare(QLatin1String("ChatJunkies"), Qt::CaseInsensitive) == 0
                           && r.autojoin == QLatin1String("#xchat");
        n.used = n.autoConnect || (r.flags & Favorite) || r.password || r.nickServ || !n.commands.isEmpty()
                 || n.commandsLeftOut > 0 || n.scriptedCommandsLeftOut > 0
                 || (!stock && (!n.channels.isEmpty() || !n.keyedChannelsLeftOut.isEmpty()))
                 || (!global && (!r.nick.isEmpty() || !r.user.isEmpty() || !r.realName.isEmpty()))
                 || (!r.name.isEmpty() && logged(logs, logMask, r.name));
        config.networks << n;
    }

    config.friends = readFriends(dir.filePath(QStringLiteral("notify.conf")));
    readIgnores(dir.filePath(QStringLiteral("ignore.conf")), config);
    return config;
}
