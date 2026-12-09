// SPDX-License-Identifier: GPL-3.0-or-later
// XChat's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "xchatconfig.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

namespace {

void write(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(text);
}

const ClientConfig::Network *network(const ClientConfig &config, const QString &name)
{
    for (const ClientConfig::Network &n : config.networks) {
        if (n.name == name)
            return &n;
    }
    return nullptr;
}

// Everything read, in one text: no password may be in it
QString everything(const ClientConfig &c)
{
    QStringList out{c.folder, c.nick, c.user, c.realName};
    out << c.friends << c.ignores << c.highlightWords << c.highlightExceptions << c.highlightsLeftOut
        << c.alwaysHighlightLeftOut;
    for (const ClientConfig::Network &n : c.networks) {
        out << n.name << n.host << n.nick << n.user << n.realName << n.saslUser;
        out << n.hosts << n.channels << n.keyedChannelsLeftOut << n.commands;
    }
    return out.join(u'\n');
}

// An environment variable set for a test, as it was afterwards
class Env
{
public:
    Env(const char *name, const QString &value)
        : m_name(name)
        , m_had(qEnvironmentVariableIsSet(name))
        , m_old(qgetenv(name))
    {
        qputenv(name, value.toLocal8Bit());
    }
    ~Env()
    {
        if (m_had)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }

private:
    const char *m_name;
    bool m_had;
    QByteArray m_old;
};

// As XChat writes servlist_.conf (servlist_save): its version, then each
// network of its list, a line for each setting, the passwords in plain
// text, the commands on connect without their "/"
const QByteArray servlist = QByteArrayLiteral(R"xchat(v=2.8.9

N=2600net
E=IRC (Latin/Unicode Hybrid)
F=19
D=0
S=irc.2600.net

N=ChatJunkies
J=#xchat
E=IRC (Latin/Unicode Hybrid)
F=19
D=0
S=irc.chatjunkies.org
S=nl.chatjunkies.org

N=FreeNode
I=xnick
i=xnick_
U=xuser
R=XChat Own
J=#adirc,#xchat,#keyed,#ADIRC ,,SECRET-key
B=SECRET-ns
E=UTF-8
C=msg NickServ identify SECRET-cmd
C=umode +i
C=j #joined
F=25
D=1
S=irc.freenode.net/8001
S=chat.freenode.net/+7070
S=IRC.freenode.net

N=Rizon
E=IRC (Latin/Unicode Hybrid)
F=23
D=0
S=irc.rizon.net

N=bouncer
P=SECRET-pass
E=KOI8-R (Cyrillic)
F=19
D=5
S=bnc.example.org/+7000
S=bnc2.example.org

N=work
I=worknick
E=ISO-8859-15 (Western Europe)
F=83
D=0
S=irc.work.example/6697

N=empty
F=19
D=0

N=
F=19
D=0
S=irc.noname.example

N=logged
F=19
D=0
S=irc.logged.example

)xchat");

// xchat.conf (save_config): "name = value", in the order of its settings
const QByteArray xchatConf = QByteArrayLiteral(R"xchat(version = 2.8.9
auto_save = 1
input_perc_ascii = 0
input_perc_color = 0
irc_extra_hilight = adirc, release* c?t esc\*aped /regex/ ADIRC
irc_logging = 1
irc_logmask = %n-%c.log
irc_nick1 = globalnick
irc_nick2 = globalnick_
irc_nick3 = globalnick__
irc_nick_hilight = boss
irc_no_hilight = NickServ,ChanServ
irc_real_name = Global Name
irc_user_name = globaluser extra
)xchat");

// ignore.conf (ignore_save): IG_PRIV 1, IG_NOTI 2, IG_CHAN 4, IG_CTCP 8,
// IG_INVI 16, IG_UNIG 32, IG_NOSAVE 64, IG_DCC 128
const QByteArray ignoreConf = QByteArrayLiteral(R"xchat(mask = troll!*@*
type = 5

mask = *!*@spam.example
type = 223

mask = friend!*@*
type = 36

mask = esc\*ape!*@*
type = 4

mask = dcc!*@*
type = 128

mask = nosave!*@*
type = 64

mask = inviter
type = 16

)xchat");

// notify.conf: the last line without its "\n", which XChat does not read
const QByteArray notifyConf = QByteArrayLiteral("alice\nbob FreeNode,Rizon\n# a comment\n\nALICE\ncarol");

// One network with commands on connect
QByteArray oneNetwork(const QByteArrayList &commands, const QByteArray &more = {})
{
    QByteArray text = "v=2.8.9\n\nN=fakenet\n" + more;
    for (const QByteArray &command : commands)
        text += "C=" + command + "\n";
    return text + "F=19\nD=0\nS=irc.fake.example\n\n";
}

QStringList strings(std::initializer_list<const char *> list)
{
    QStringList out;
    for (const char *s : list)
        out << QString::fromUtf8(s);
    return out;
}

} // namespace

class TestXChatConfig : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void networks();
    void servers();
    void names();
    void commands();
    void channels();
    void login();
    void friends();
    void ignores();
    void highlights();
    void noPassword();
    void connectCommands_data();
    void connectCommands();
    void userCommands();
    void formatting();
    void syntax();
    void used();
    void folders();
    void defaultFolder();
    void clients();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestXChatConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    write(m_dir.filePath(QStringLiteral("servlist_.conf")), servlist);
    write(m_dir.filePath(QStringLiteral("xchat.conf")), xchatConf);
    write(m_dir.filePath(QStringLiteral("ignore.conf")), ignoreConf);
    write(m_dir.filePath(QStringLiteral("notify.conf")), notifyConf);
    write(m_dir.filePath(QStringLiteral("xchatlogs/logged-#chan.log")), "**** BEGIN LOGGING AT Mon Jun  1 12:00:00 2009\n");
    m_config = XChatConfig::read(m_dir.path());
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("xchat"));
}

void TestXChatConfig::networks()
{
    // In the order of XChat's list; one without a server left out, one
    // without a name named after its server
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    QCOMPARE(names, strings({"2600net", "ChatJunkies", "FreeNode", "Rizon", "bouncer", "work", "irc.noname.example",
                             "logged"}));

    // E=: the hybrid ("IRC") and UTF-8 as UTF-8, the charset before the
    // space, or one adIRC does not have (said)
    QVERIFY(network(m_config, QStringLiteral("2600net"))->encoding.isEmpty());
    QVERIFY(network(m_config, QStringLiteral("2600net"))->encodingLeftOut.isEmpty());
    QVERIFY(network(m_config, QStringLiteral("FreeNode"))->encoding.isEmpty());
    QCOMPARE(network(m_config, QStringLiteral("work"))->encoding, QStringLiteral("ISO-8859-15"));
    QVERIFY(network(m_config, QStringLiteral("bouncer"))->encoding.isEmpty());
    QCOMPARE(network(m_config, QStringLiteral("bouncer"))->encodingLeftOut, QStringLiteral("KOI8-R (Cyrillic)"));
}

void TestXChatConfig::servers()
{
    // The server selected (D=1), "/+port" for SSL; all of them, once
    const ClientConfig::Network *freenode = network(m_config, QStringLiteral("FreeNode"));
    QCOMPARE(freenode->host, QStringLiteral("chat.freenode.net"));
    QCOMPARE(freenode->port, quint16(7070));
    QVERIFY(freenode->tls);
    QCOMPARE(freenode->hosts, strings({"irc.freenode.net", "chat.freenode.net"}));
    // SSL for the network, without a port: XChat's 9999
    const ClientConfig::Network *rizon = network(m_config, QStringLiteral("Rizon"));
    QCOMPARE(rizon->port, quint16(9999));
    QVERIFY(rizon->tls);
    const ClientConfig::Network *stock = network(m_config, QStringLiteral("2600net"));
    QCOMPARE(stock->host, QStringLiteral("irc.2600.net"));
    QCOMPARE(stock->port, quint16(6667));
    QVERIFY(!stock->tls);
    // A server selected that is not there: the first
    const ClientConfig::Network *bouncer = network(m_config, QStringLiteral("bouncer"));
    QCOMPARE(bouncer->host, QStringLiteral("bnc.example.org"));
    QCOMPARE(bouncer->port, quint16(7000));
    QVERIFY(bouncer->tls);
    QCOMPARE(bouncer->hosts, strings({"bnc.example.org", "bnc2.example.org"}));
    const ClientConfig::Network *work = network(m_config, QStringLiteral("work"));
    QCOMPARE(work->port, quint16(6697));
    QVERIFY(!work->tls);
}

void TestXChatConfig::names()
{
    // The global ones, the user name cut at its space, as XChat does
    QCOMPARE(m_config.nick, QStringLiteral("globalnick"));
    QCOMPARE(m_config.user, QStringLiteral("globaluser"));
    QCOMPARE(m_config.realName, QStringLiteral("Global Name"));
    // The network's own when it does not use the global ones
    const ClientConfig::Network *freenode = network(m_config, QStringLiteral("FreeNode"));
    QCOMPARE(freenode->nick, QStringLiteral("xnick"));
    QCOMPARE(freenode->user, QStringLiteral("xuser"));
    QCOMPARE(freenode->realName, QStringLiteral("XChat Own"));
    // Its own nick, but the global ones in use
    const ClientConfig::Network *work = network(m_config, QStringLiteral("work"));
    QCOMPARE(work->nick, QStringLiteral("globalnick"));
    QCOMPARE(work->user, QStringLiteral("globaluser"));
    QCOMPARE(work->realName, QStringLiteral("Global Name"));
}

void TestXChatConfig::commands()
{
    // /umode and /j, XChat's user commands, as they come out; the password
    // left out
    const ClientConfig::Network *freenode = network(m_config, QStringLiteral("FreeNode"));
    QCOMPARE(freenode->commands, strings({"mode $me +i", "join #joined"}));
    QCOMPARE(freenode->commandsLeftOut, 1);
    QCOMPARE(freenode->scriptedCommandsLeftOut, 0);
}

void TestXChatConfig::channels()
{
    // "#a,#b,#c ,,key": the keys after the space, in the same order
    const ClientConfig::Network *freenode = network(m_config, QStringLiteral("FreeNode"));
    QCOMPARE(freenode->channels, strings({"#adirc", "#xchat"}));
    QCOMPARE(freenode->keyedChannelsLeftOut, strings({"#keyed"}));
    QVERIFY(network(m_config, QStringLiteral("2600net"))->channels.isEmpty());
    QVERIFY(freenode->autoConnect);
    QVERIFY(!network(m_config, QStringLiteral("work"))->autoConnect);
}

void TestXChatConfig::login()
{
    QCOMPARE(network(m_config, QStringLiteral("FreeNode"))->login, ClientConfig::Login::NickServ);
    QCOMPARE(network(m_config, QStringLiteral("bouncer"))->login, ClientConfig::Login::ServerPassword);
    QCOMPARE(network(m_config, QStringLiteral("work"))->login, ClientConfig::Login::None);
}

void TestXChatConfig::friends()
{
    QCOMPARE(m_config.friends, strings({"alice", "bob"}));
}

void TestXChatConfig::ignores()
{
    // What each mask ignores; the exceptions (IG_UNIG) and a wildcard for
    // itself left out; a nick alone for all its addresses
    QCOMPARE(m_config.ignores,
             strings({"troll!*@* channel private", "*!*@spam.example", "dcc!*@* dcc", "inviter!*@* invite"}));
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 1);
    QCOMPARE(m_config.ignoresLeftOut, 1);
}

void TestXChatConfig::highlights()
{
    QCOMPARE(m_config.highlightWords, strings({"adirc", "release*", "c?t"}));
    QCOMPARE(m_config.highlightsLeftOut, strings({"esc\\*aped", "/regex/"}));
    QCOMPARE(m_config.highlightExceptions, strings({"NickServ", "ChanServ"}));
    QCOMPARE(m_config.alwaysHighlightLeftOut, strings({"boss"}));
}

void TestXChatConfig::noPassword()
{
    QVERIFY(!everything(m_config).contains(QLatin1String("SECRET")));
}

void TestXChatConfig::connectCommands_data()
{
    QTest::addColumn<QByteArrayList>("commands");
    QTest::addColumn<QStringList>("kept");
    QTest::addColumn<int>("passwords");
    QTest::addColumn<int>("scripted");

    QTest::newRow("slash") << QByteArrayList{"/msg bob hi", "msg alice hi"} << strings({"msg bob hi", "msg alice hi"})
                           << 0 << 0;
    QTest::newRow("same") << QByteArrayList{"MSG bob hi",  "query alice", "notice bob hi", "topic #a new topic",
                                            "quote CAP LS", "away gone",  "back",          "nick other",
                                            "ctcp bob VERSION", "invite bob #a", "mode #a +s", "part #a bye"}
                          << strings({"MSG bob hi", "query alice", "notice bob hi", "topic #a new topic", "quote CAP LS",
                                      "away gone", "back", "nick other", "ctcp bob VERSION", "invite bob #a",
                                      "mode #a +s", "part #a bye"})
                          << 0 << 0;
    QTest::newRow("spaces") << QByteArrayList{"  msg   bob  hi  "} << strings({"msg bob  hi"}) << 0 << 0;
    // XChat's user commands, those it comes with
    QTest::newRow("user commands")
        << QByteArrayList{"umode +x",         "UMODE -w",         "j #a",           "m bob hi there",
                          "raw PRIVMSG bob :hi", "leave #a",      "action waves",   "wii bob",
                          "ver bob",          "dialog bob",       "servhelp",       "uptime",
                          "wallops hello all", "kill bob too much", "squery alis list", "wii \"x y\""}
        << strings({"mode $me +x", "mode $me -w", "join #a", "msg bob hi there", "quote PRIVMSG bob :hi", "part #a",
                    "me waves", "quote WHOIS bob bob", "ctcp bob VERSION", "query bob", "quote HELP", "quote STATS u",
                    "quote WALLOPS :hello all", "quote KILL bob :too much", "quote SQUERY alis :list",
                    "quote WHOIS x y x y"})
        << 0 << 0;
    // A word missing: XChat sends nothing
    QTest::newRow("bad arguments") << QByteArrayList{"j", "umode", "m"} << QStringList() << 0 << 0;
    QTest::newRow("xchat") << QByteArrayList{"allchan say hi", "exec ls", "timer 5 msg bob hi", "amsg hi", "banlist",
                                             "sv", "exit", "py load x.py", "help", "ping bob", "quit bye"}
                           << QStringList() << 0 << 11;
    // Sent as they are: through /quote when adIRC would read them otherwise
    QTest::newRow("raw") << QByteArrayList{"PRIVMSG bob :hi", "whois bob", "foo bar", "WHO #a", "privmsg bob :x"}
                         << strings({"quote PRIVMSG bob :hi", "whois bob", "foo bar", "WHO #a", "quote privmsg bob :x"})
                         << 0 << 0;
    QTest::newRow("passwords") << QByteArrayList{"msg NickServ IDENTIFY s3cret", "id s3cret", "ghost me s3cret",
                                                 "join #k key", "quote PASS s3cret", "ns identify s3cret",
                                                 "raw OPER me pw"}
                               << QStringList() << 7 << 0;
    // % codes only in user commands, formatting only when it is on
    QTest::newRow("percent") << QByteArrayList{"msg #a 100% sure %B kept", "mode %n +x"}
                             << strings({"msg #a 100% sure %B kept", "mode %n +x"}) << 0 << 0;
}

void TestXChatConfig::connectCommands()
{
    QFETCH(QByteArrayList, commands);
    QFETCH(QStringList, kept);
    QFETCH(int, passwords);
    QFETCH(int, scripted);
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("servlist_.conf")), oneNetwork(commands));
    const ClientConfig config = XChatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, kept);
    QCOMPARE(n.commandsLeftOut, passwords);
    QCOMPARE(n.scriptedCommandsLeftOut, scripted);
}

void TestXChatConfig::userCommands()
{
    // The user's commands.conf, in place of those XChat comes with: all
    // those of a name, in any case, filled in, then run in turn; %e the
    // network, %a %d %h %s nothing; %c XChat's own, a loop stopped; a user
    // command before XChat's own (/msg); the "BACK" of XChat before 2.8
    // not read, nor a last line without "\n"
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("commands.conf")), "# my commands\n"
                                                        "NAME ID2\nCMD msg nickserv identify &2\n"
                                                        "NAME HIDE\nCMD mode %n +x\n"
                                                        "NAME TWICE\nCMD msg alice one\n"
                                                        "NAME twice\nCMD msg bob two\n"
                                                        "NAME NET\nCMD msg alice on %e%a%d%h%s 100%% &x %q\n"
                                                        "NAME LOOP\nCMD loop\n"
                                                        "NAME CHAR\nCMD msg alice %065\n"
                                                        "NAME CHAN\nCMD msg %c hi\n"
                                                        "NAME UMODE\nCMD mode %n -x\n"
                                                        "NAME msg\nCMD quote PRIVMSG %2 :&3\n"
                                                        "NAME QUOTED\nCMD quote WHOIS %2\n"
                                                        "NAME BACK\nCMD away\n"
                                                        "NAME ORPHAN\n"
                                                        "NAME LAST\nCMD msg alice last");
    write(dir.filePath(QStringLiteral("servlist_.conf")),
          oneNetwork({"id2 s3cret", "hide", "twice", "net", "loop", "char", "chan", "umode", "j #a", "quoted \"a b\"",
                      "back", "last"}));
    const ClientConfig config = XChatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, strings({"mode $me +x", "quote PRIVMSG alice :one", "quote PRIVMSG bob :two",
                                  "quote PRIVMSG alice :on fakenet 100% &x %q", "mode $me -x", "quote j #a",
                                  "quote WHOIS a b", "back", "last"}));
    QCOMPARE(n.commandsLeftOut, 1);
    QCOMPARE(n.scriptedCommandsLeftOut, 3);

    // As personal commands: the codes turned into adIRC's, those of a name
    // joined; one with a password, one with %e (the network) left out
    QStringList aliases;
    for (const ClientConfig::Alias &a : config.aliases)
        aliases << a.name + QStringLiteral(" = ") + a.expansion;
    QCOMPARE(aliases, strings({"hide = mode $me +x", "twice = msg alice one | msg bob two", "loop = loop",
                               "char = msg alice %065", "chan = msg $chan hi", "umode = mode $me -x",
                               "msg = quote PRIVMSG $1 :$2-", "quoted = quote WHOIS $1"}));
    QCOMPARE(config.aliasesLeftOut, 2);
}

void TestXChatConfig::formatting()
{
    // XChat turns its % codes into formatting when it is on (%B, %C...), a
    // character by its number with input_perc_ascii
    const auto read = [](const QByteArray &settings) {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("xchat.conf")), settings);
        write(dir.filePath(QStringLiteral("servlist_.conf")),
              oneNetwork({"msg #a %Bbold", "msg #a 50% off", "msg #a %065", "umode +x"}));
        return XChatConfig::read(dir.path()).networks.value(0);
    };
    ClientConfig::Network n = read("input_perc_color = 1\n");
    QCOMPARE(n.commands, strings({"msg #a 50% off", "msg #a %065", "mode $me +x"}));
    QCOMPARE(n.scriptedCommandsLeftOut, 1);
    n = read("input_perc_ascii = 1\ninput_perc_color = 1\n");
    QCOMPARE(n.commands, strings({"msg #a 50% off", "mode $me +x"}));
    QCOMPARE(n.scriptedCommandsLeftOut, 2);
}

void TestXChatConfig::syntax()
{
    // servlist_.conf as XChat reads it: Windows line breaks; nothing before
    // the first network; any character after the letter; the last value of
    // a setting; letters it does not know; numbers as atoi reads them; the
    // channels up to an empty one; a port wrapped around
    QTemporaryDir dir;
    QByteArray text = QByteArrayLiteral("v=2.8.9\n"
                                        "I=orphan\n"
                                        "\n"
                                        "N= Spaced Name \n"
                                        "I:colon\n"
                                        "I=last\n"
                                        "R=K\xC3\xA9vin\n"
                                        "X=unknown\n"
                                        "F=17garbage\n"
                                        "D=x\n"
                                        "J=,#never\n"
                                        "S=irc.one.example/+\n"
                                        "\n"
                                        "N=second\n"
                                        "J=#a,#b,,#c k1\n"
                                        "F=19\n"
                                        "D=-1\n"
                                        "S=irc.two.example/70000\n"
                                        "S=irc.three.example\n");
    text.replace("\n", "\r\n");
    write(dir.filePath(QStringLiteral("servlist_.conf")), text);
    // xchat.conf: the name in any case, with or without "=" and spaces, the
    // first one; XChat's "realname", not a name
    write(dir.filePath(QStringLiteral("xchat.conf")), "IRC_NICK1=upper\n"
                                                     "irc_nick1 = second\n"
                                                     "irc_user_name   spaced user\n"
                                                     "irc_real_name = realname\n");
    // ignore.conf: each "mask", then the next "type" after it
    write(dir.filePath(QStringLiteral("ignore.conf")), "mask = a!*@*\n"
                                                      "mask = b!*@*\n"
                                                      "type = 4\n"
                                                      "\n"
                                                      "MASK=c!*@*\n"
                                                      "TYPE=1\n"
                                                      "mask = d!*@*\n");
    const ClientConfig config = XChatConfig::read(dir.path());
    QCOMPARE(config.nick, QStringLiteral("upper"));
    QCOMPARE(config.user, QStringLiteral("spaced"));
    QVERIFY(config.realName.isEmpty());
    QCOMPARE(config.ignores, strings({"a!*@* channel", "c!*@* private"}));
    QCOMPARE(config.networks.size(), 2);
    const ClientConfig::Network &first = config.networks.at(0);
    QCOMPARE(first.name, QStringLiteral("Spaced Name"));
    QCOMPARE(first.nick, QStringLiteral("last"));
    QCOMPARE(first.realName, QStringLiteral("Kévin"));
    QCOMPARE(first.host, QStringLiteral("irc.one.example"));
    QVERIFY(first.tls);
    QCOMPARE(first.port, quint16(9999));
    QVERIFY(first.channels.isEmpty());
    QVERIFY(first.autoConnect == false);
    const ClientConfig::Network &second = config.networks.at(1);
    QCOMPARE(second.nick, QStringLiteral("upper"));
    QCOMPARE(second.host, QStringLiteral("irc.two.example"));
    QCOMPARE(second.port, quint16(70000 & 0xffff));
    QCOMPARE(second.channels, strings({"#b"}));
    QCOMPARE(second.keyedChannelsLeftOut, strings({"#a"}));
}

void TestXChatConfig::used()
{
    // XChat's list is not the user's: its networks are used when the user
    // set them up, or when XChat kept logs of them
    for (const char *name : {"2600net", "ChatJunkies", "Rizon", "irc.noname.example"})
        QVERIFY2(!network(m_config, QString::fromLatin1(name))->used, name);
    for (const char *name : {"FreeNode", "bouncer", "work", "logged"})
        QVERIFY2(network(m_config, QString::fromLatin1(name))->used, name);

    const auto usedWith = [](const QByteArray &lines, const QByteArray &settings = {}, const QByteArray &log = {}) {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("servlist_.conf")),
              "v=2.8.9\n\nN=ChatJunkies\n" + lines + "S=irc.chatjunkies.org\n\n");
        if (!settings.isEmpty())
            write(dir.filePath(QStringLiteral("xchat.conf")), settings);
        if (!log.isEmpty())
            write(dir.filePath(QStringLiteral("xchatlogs/") + QString::fromUtf8(log)), "**** BEGIN LOGGING\n");
        const ClientConfig config = XChatConfig::read(dir.path());
        return !config.networks.isEmpty() && config.networks.first().used;
    };
    // #xchat on ChatJunkies, as XChat lists it
    QVERIFY(!usedWith("J=#xchat\nF=19\nD=0\n"));
    QVERIFY(usedWith("J=#xchat,#mine\nF=19\nD=0\n"));
    // Connecting at startup, a favorite
    QVERIFY(usedWith("F=27\nD=0\n"));
    QVERIFY(usedWith("F=83\nD=0\n"));
    // A nick of its own, but only when the global ones are not in use
    QVERIFY(!usedWith("I=mine\nF=19\nD=0\n"));
    QVERIFY(usedWith("I=mine\nF=17\nD=0\n"));
    QVERIFY(usedWith("C=umode +x\nF=19\nD=0\n"));
    QVERIFY(usedWith("B=SECRET\nF=19\nD=0\n"));
    // Logs, where XChat's log mask puts them
    QVERIFY(!usedWith("F=19\nD=0\n", {}, "Other-#chan.log"));
    QVERIFY(usedWith("F=19\nD=0\n", {}, "chatjunkies-#chan.log"));
    QVERIFY(usedWith("F=19\nD=0\n", "irc_logmask = %n/%Y/%c.log\n", "ChatJunkies/2009/#chan.log"));
    QVERIFY(!usedWith("F=19\nD=0\n", "irc_logmask = %n/%Y/%c.log\n", "ChatJunkies-#chan.log"));
}

void TestXChatConfig::folders()
{
    // A user's folder: AppData\Roaming\X-Chat 2; its AppData; a home
    // folder: .xchat2; a file of XChat's
    QTemporaryDir profile;
    write(profile.filePath(QStringLiteral("AppData/Roaming/X-Chat 2/servlist_.conf")), servlist);
    QCOMPARE(XChatConfig::read(profile.path()).networks.size(), m_config.networks.size());
    QCOMPARE(XChatConfig::read(profile.filePath(QStringLiteral("AppData/Roaming"))).networks.size(),
             m_config.networks.size());
    QTemporaryDir home;
    write(home.filePath(QStringLiteral(".xchat2/xchat.conf")), xchatConf);
    const ClientConfig settingsOnly = XChatConfig::read(home.path());
    QVERIFY(settingsOnly.found);
    QVERIFY(settingsOnly.networks.isEmpty());
    QCOMPARE(settingsOnly.nick, QStringLiteral("globalnick"));
    const ClientConfig file = XChatConfig::read(m_dir.filePath(QStringLiteral("servlist_.conf")));
    QVERIFY(file.found);
    QCOMPARE(file.networks.size(), m_config.networks.size());
    // Nothing there
    QTemporaryDir empty;
    QVERIFY(!XChatConfig::read(empty.path()).found);
    QVERIFY(!XChatConfig::read(QString()).found);
}

void TestXChatConfig::defaultFolder()
{
    // Never the user's own folder: those of the test only
#if defined(Q_OS_WIN)
    QTemporaryDir appData;
    const Env appDataVar("APPDATA", appData.path());
    QVERIFY(XChatConfig::defaultFolder().isEmpty());
    write(appData.filePath(QStringLiteral("X-Chat 2/servlist_.conf")), servlist);
    QCOMPARE(XChatConfig::defaultFolder(), QDir::cleanPath(appData.filePath(QStringLiteral("X-Chat 2"))));
#else
    QTemporaryDir home;
    const Env homeVar("HOME", home.path());
    QVERIFY(XChatConfig::defaultFolder().isEmpty());
    write(home.filePath(QStringLiteral(".xchat2/xchat.conf")), xchatConf);
    QCOMPARE(XChatConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".xchat2"))));
#endif
}

void TestXChatConfig::clients()
{
    QCOMPARE(ClientConfig::clientName(QStringLiteral("xchat")), QStringLiteral("XChat"));
    const ClientConfig config = ClientConfig::read(QStringLiteral("xchat"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("xchat"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
}

QTEST_GUILESS_MAIN(TestXChatConfig)
#include "tst_xchatconfig.moc"
