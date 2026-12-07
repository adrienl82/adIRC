// SPDX-License-Identifier: GPL-3.0-or-later
// KVIrc's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "kvircconfig.h"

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

// A value as KVIrc writes it: its bytes up to the space, and "%", as %HH
QByteArray kvc(const QString &value)
{
    QByteArray out;
    for (const char c : value.toUtf8()) {
        const uchar b = uchar(c);
        if (b <= 32 || b == '%')
            out += '%' + QByteArray::number(b, 16).rightJustified(2, '0');
        else
            out += c;
    }
    return out;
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
    out << c.friends << c.ignores << c.highlightWords << c.highlightExceptions << c.highlightsLeftOut;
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

// The server database, as KVIrc writes it: its values with %HH for the
// spaces and line breaks, its string lists joined by ",\[ITEM],"
const char serverDb[] = R"KVC(# KVIrc configuration file
[Libera.Chat]
NServers=2
Current=true
NickName=libera-net
AutoJoinChannels=#kvirc,\[ITEM],#keyed:SECRET-key-1,\[ITEM],adirc,\[ITEM],#KVIrc
OnConnectCommand=quote%20PASS%20SECRET-pass-2
OnLoginCommand=mode%20$me%20+i;join%20#from-script%0a#%20join%20#commented;%20join%20#commented-too%0aecho%20connected%20to%20$server%0amsg%20alice%20hi\;%20there
NSEnabled=true
NSRules=1
NSRule0_RegisteredNick=adrien
NSRule0_NickServMask=NickServ!*@*
NSRule0_MessageRegexp=*identify*
NSRule0_IdentifyCommand=msg%20NickServ%20IDENTIFY%20SECRET-ns-3
0_Hostname=irc.libera.chat
0_Id=1a2b
0_Port=6697
0_SSL=true
1_Hostname=irc.eu.libera.chat
1_Id=3c4d
1_Port=6697
1_SSL=true
1_Current=true
1_EnabledSASL=true
1_SaslMethod=PLAIN
1_SaslNick=adrien
1_SaslPass=SECRET-sasl-4
1_Nick=adrienl
1_User=al
1_RealName=Adrien%20L
1_AutoJoinChannels=#eu-only
1_OnLoginCommand=join%20#server-side
[OFTC]
NServers=1
NSEnabled=true
NSRules=0
0_Hostname=irc.oftc.net
0_Id=5e6f
0_Description=Random%20server
[My%20Bouncer]
NServers=1
AutoConnect=true
Pass=SECRET-bnc-5
NickName=bncnick
UserName=bncuser
RealName=Bouncer%20Me
0_Hostname=bnc.example.org
0_Port=7000
0_SSL=true
[EFnet]
NServers=2
0_Hostname=irc.efnet.org
1_Hostname=irc.choopa.net
1_Port=9999
1_Favorite=true
[CertNet]
NServers=1
0_Hostname=irc.cert.example
0_Port=6697
0_SSL=true
0_EnabledSASL=true
0_SaslMethod=EXTERNAL
[WorkNet]
NServers=1
UserIdentityId=work
0_Ip=192.0.2.7
0_Port=6668
[Legacy]
NServers=1
AutoJoinChannels=#old,#older:SECRET-key-6
NSEnabled=true
NSRules=1
NSRule0_IdentifyCommand=msg%20NickServ%20IDENTIFY%20SECRET-ns-7
0_Hostname=irc.legacy.example
[Empty]
NServers=0
[NoHost]
NServers=1
0_Description=nothing
)KVC";

const char mainKvc[] = R"KVC(# KVIrc configuration file
[User]
stringNickname1=kvuser
stringNickname2=kvuser|2
stringUsername=kvident
stringRealname=KV%20User
[IrcView]
boolUseWordHighlighting=true
boolCaseSensitiveHighlighting=false
stringlistHighlightWords=adrien,\[ITEM],kvirc,\[ITEM],Adrien,\[ITEM],word%20with%20spaces
)KVC";

const char identitiesKvc[] = R"KVC(# KVIrc configuration file
[KVIrc]
DefaultIdentity=home
[work]
NickName=worknick
UserName=workuser
Password=SECRET-id-8
OnLoginCommand=join%20#work
[home]
NickName=homenick
UserName=homeuser
OnLoginCommand=join%20#home
)KVC";

const char regUserDb[] = R"KVC(# KVIrc configuration file
[alice]
prop_notify=alice
mask_0=alice!*@*
IgnoreEnabled=false
IgnoreFlags=0
[troll]
IgnoreEnabled=true
IgnoreFlags=3
mask_1=troll2!*@*
mask_0=troll!*@bad.example
[bot]
IgnoreEnabled=true
IgnoreFlags=64
mask_0=bot!*@*
[bob]
prop_notify=bob,bobby%20bob_
mask_0=bob!*@*
[off]
IgnoreEnabled=false
IgnoreFlags=63
mask_0=off!*@*
[%23Group%20Friends]
[everything]
IgnoreEnabled=true
IgnoreFlags=127
mask_0=*!*@spam.example
)KVC";

} // namespace

class TestKvircConfig : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void networks();
    void current();
    void names();
    void channels();
    void commands();
    void login();
    void used();
    void registeredUsers();
    void highlights();
    void noPassword();
    void scripts_data();
    void scripts();
    void identity();
    void folders();
    void encodings();
    void defaultFolder();
    void clients();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestKvircConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    // The local directory, its files in its config folder
    write(m_dir.filePath(QStringLiteral("config/serverdb.kvc")), serverDb);
    write(m_dir.filePath(QStringLiteral("config/main.kvc")), mainKvc);
    write(m_dir.filePath(QStringLiteral("config/identities.kvc")), identitiesKvc);
    write(m_dir.filePath(QStringLiteral("config/reguserdb.kvc")), regUserDb);
    m_config = KvircConfig::read(m_dir.path());
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("kvirc"));
    QCOMPARE(m_config.folder, QDir::cleanPath(m_dir.path()));
}

void TestKvircConfig::networks()
{
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    // In the file's order; none without a server; the names decoded
    QCOMPARE(names, QStringList({QStringLiteral("Libera.Chat"), QStringLiteral("OFTC"), QStringLiteral("My Bouncer"),
                                 QStringLiteral("EFnet"), QStringLiteral("CertNet"), QStringLiteral("WorkNet"),
                                 QStringLiteral("Legacy")}));

    // No port: 6667, plain
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QCOMPARE(oftc->host, QStringLiteral("irc.oftc.net"));
    QCOMPARE(oftc->port, quint16(6667));
    QVERIFY(!oftc->tls);
    QCOMPARE(oftc->hosts, QStringList({QStringLiteral("irc.oftc.net")}));
    const ClientConfig::Network *bouncer = network(m_config, QStringLiteral("My Bouncer"));
    QCOMPARE(bouncer->host, QStringLiteral("bnc.example.org"));
    QCOMPARE(bouncer->port, quint16(7000));
    QVERIFY(bouncer->tls);
    QVERIFY(bouncer->autoConnect);
    // A server by its address only
    const ClientConfig::Network *work = network(m_config, QStringLiteral("WorkNet"));
    QCOMPARE(work->host, QStringLiteral("192.0.2.7"));
    QCOMPARE(work->port, quint16(6668));
    QVERIFY(!work->autoConnect);
}

void TestKvircConfig::current()
{
    // The network's current server, rather than its first
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->host, QStringLiteral("irc.eu.libera.chat"));
    QCOMPARE(libera->port, quint16(6697));
    QVERIFY(libera->tls);
    QCOMPARE(libera->hosts, QStringList({QStringLiteral("irc.libera.chat"), QStringLiteral("irc.eu.libera.chat")}));
    // None current: the first
    const ClientConfig::Network *efnet = network(m_config, QStringLiteral("EFnet"));
    QCOMPARE(efnet->host, QStringLiteral("irc.efnet.org"));
    QCOMPARE(efnet->port, quint16(6667));
    QCOMPARE(efnet->hosts, QStringList({QStringLiteral("irc.efnet.org"), QStringLiteral("irc.choopa.net")}));
}

void TestKvircConfig::names()
{
    // The global ones, from the options
    QCOMPARE(m_config.nick, QStringLiteral("kvuser"));
    QCOMPARE(m_config.user, QStringLiteral("kvident"));
    QCOMPARE(m_config.realName, QStringLiteral("KV User"));
    // The server's, before the network's
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->nick, QStringLiteral("adrienl"));
    QCOMPARE(libera->user, QStringLiteral("al"));
    QCOMPARE(libera->realName, QStringLiteral("Adrien L"));
    // The network's
    const ClientConfig::Network *bouncer = network(m_config, QStringLiteral("My Bouncer"));
    QCOMPARE(bouncer->nick, QStringLiteral("bncnick"));
    QCOMPARE(bouncer->user, QStringLiteral("bncuser"));
    QCOMPARE(bouncer->realName, QStringLiteral("Bouncer Me"));
    // The global ones: an identity's nick is not the connection's
    const ClientConfig::Network *work = network(m_config, QStringLiteral("WorkNet"));
    QCOMPARE(work->nick, QStringLiteral("kvuser"));
    QCOMPARE(work->user, QStringLiteral("kvident"));
    QCOMPARE(work->realName, QStringLiteral("KV User"));
}

void TestKvircConfig::channels()
{
    // The network's then its current server's; "#" added; once each; the
    // one with a key left out
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->channels,
             QStringList({QStringLiteral("#kvirc"), QStringLiteral("#adirc"), QStringLiteral("#eu-only")}));
    QCOMPARE(libera->keyedChannelsLeftOut, QStringList({QStringLiteral("#keyed")}));
    // A list with commas
    const ClientConfig::Network *legacy = network(m_config, QStringLiteral("Legacy"));
    QCOMPARE(legacy->channels, QStringList({QStringLiteral("#old")}));
    QCOMPARE(legacy->keyedChannelsLeftOut, QStringList({QStringLiteral("#older")}));
    QVERIFY(network(m_config, QStringLiteral("OFTC"))->channels.isEmpty());
}

void TestKvircConfig::commands()
{
    // On connect then on login: the network's, the server's, the default
    // identity's; the comments skipped, "\;" kept
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->commands,
             QStringList({QStringLiteral("mode $me +i"), QStringLiteral("join #from-script"),
                          QStringLiteral("msg alice hi; there"), QStringLiteral("join #server-side"),
                          QStringLiteral("join #home")}));
    // quote PASS, with its password
    QCOMPARE(libera->commandsLeftOut, 1);
    // $server, KVIrc's
    QCOMPARE(libera->scriptedCommandsLeftOut, 1);
    // The default identity's on every network, whatever identity it names
    for (const char *name : {"OFTC", "WorkNet", "EFnet"}) {
        const ClientConfig::Network *n = network(m_config, QLatin1String(name));
        QCOMPARE(n->commands, QStringList({QStringLiteral("join #home")}));
        QCOMPARE(n->commandsLeftOut, 0);
        QCOMPARE(n->scriptedCommandsLeftOut, 0);
    }
}

void TestKvircConfig::login()
{
    // SASL on the current server, with its account
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->login, ClientConfig::Login::Sasl);
    QCOMPARE(libera->saslUser, QStringLiteral("adrien"));
    // The network's password
    QCOMPARE(network(m_config, QStringLiteral("My Bouncer"))->login, ClientConfig::Login::ServerPassword);
    QVERIFY(network(m_config, QStringLiteral("My Bouncer"))->saslUser.isEmpty());
    // A client certificate
    const ClientConfig::Network *cert = network(m_config, QStringLiteral("CertNet"));
    QCOMPARE(cert->login, ClientConfig::Login::SaslExternal);
    QVERIFY(cert->saslUser.isEmpty());
    // NickServ's rules, when there are some
    QCOMPARE(network(m_config, QStringLiteral("Legacy"))->login, ClientConfig::Login::NickServ);
    QCOMPARE(network(m_config, QStringLiteral("OFTC"))->login, ClientConfig::Login::None);
    QCOMPARE(network(m_config, QStringLiteral("EFnet"))->login, ClientConfig::Login::None);
}

void TestKvircConfig::used()
{
    QStringList used;
    for (const ClientConfig::Network &n : m_config.networks) {
        if (n.used)
            used << n.name;
    }
    // The current network, a password, connecting at startup, a favorite
    // server, SASL, an identity named, channels: not OFTC, of KVIrc's list
    QCOMPARE(used, QStringList({QStringLiteral("Libera.Chat"), QStringLiteral("My Bouncer"), QStringLiteral("EFnet"),
                                QStringLiteral("CertNet"), QStringLiteral("WorkNet"), QStringLiteral("Legacy")}));
}

void TestKvircConfig::registeredUsers()
{
    // Those to notify, by their nicks (spaces or commas between them)
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob"), QStringLiteral("bobby"),
                                            QStringLiteral("bob_")}));
    // Those ignored, for what their flags say, their masks in order; not
    // when the ignoring is off
    QCOMPARE(m_config.ignores, QStringList({QStringLiteral("troll!*@bad.example channel private"),
                                            QStringLiteral("troll2!*@* channel private"),
                                            QStringLiteral("*!*@spam.example")}));
    // Those whose messages never highlight
    QCOMPARE(m_config.highlightExceptions,
             QStringList({QStringLiteral("bot!*@*"), QStringLiteral("*!*@spam.example")}));
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 0);
}

void TestKvircConfig::highlights()
{
    QCOMPARE(m_config.highlightWords,
             QStringList({QStringLiteral("adrien"), QStringLiteral("kvirc"), QStringLiteral("word with spaces")}));
    QVERIFY(m_config.highlightsLeftOut.isEmpty());
    QVERIFY(m_config.alwaysHighlightLeftOut.isEmpty());
    // Not when KVIrc does not use them
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("config/main.kvc")),
          "[IrcView]\nboolUseWordHighlighting=false\nstringlistHighlightWords=adrien,\\[ITEM],kvirc\n");
    const ClientConfig off = KvircConfig::read(dir.path());
    QVERIFY(off.found);
    QVERIFY(off.highlightWords.isEmpty());
}

void TestKvircConfig::noPassword()
{
    QVERIFY(!everything(m_config).contains(QLatin1String("SECRET")));
}

void TestKvircConfig::scripts_data()
{
    QTest::addColumn<QString>("script");
    QTest::addColumn<QStringList>("commands");
    QTest::addColumn<int>("scripted");
    QTest::addColumn<int>("leftOut");

    QTest::newRow("one") << QStringLiteral("join #a") << QStringList{QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("lines and ;") << QStringLiteral("join #a;join #b\n  join #c  ")
                                 << QStringList{QStringLiteral("join #a"), QStringLiteral("join #b"),
                                                QStringLiteral("join #c")}
                                 << 0 << 0;
    QTest::newRow("windows lines") << QStringLiteral("join #a\r\njoin #b")
                                   << QStringList{QStringLiteral("join #a"), QStringLiteral("join #b")} << 0 << 0;
    QTest::newRow("escaped ;") << QStringLiteral("msg bob a\\;b")
                               << QStringList{QStringLiteral("msg bob a;b")} << 0 << 0;
    QTest::newRow("quoted ;") << QStringLiteral("msg bob \"a;b\";join #a")
                              << QStringList{QStringLiteral("msg bob \"a;b\""), QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("line going on") << QStringLiteral("join \\\n#a")
                                   << QStringList{QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("# comment") << QStringLiteral("# join #x; join #y\njoin #z")
                               << QStringList{QStringLiteral("join #z")} << 0 << 0;
    QTest::newRow("// comment") << QStringLiteral("// join #x\n  // join #y\njoin #z")
                                << QStringList{QStringLiteral("join #z")} << 0 << 0;
    QTest::newRow("/* comment */") << QStringLiteral("/* join #x\njoin #y */join #z;/* join #w */")
                                   << QStringList{QStringLiteral("join #z")} << 0 << 0;
    QTest::newRow("comment after ;") << QStringLiteral("join #a; # join #b")
                                     << QStringList{QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("# in a command") << QStringLiteral("join #a,#b")
                                    << QStringList{QStringLiteral("join #a,#b")} << 0 << 0;
    QTest::newRow("$me") << QStringLiteral("mode $me +i") << QStringList{QStringLiteral("mode $me +i")} << 0 << 0;
    QTest::newRow("function") << QStringLiteral("echo on $my.server") << QStringList{} << 1 << 0;
    QTest::newRow("variable") << QStringLiteral("join %chans") << QStringList{} << 1 << 0;
    QTest::newRow("if()") << QStringLiteral("if(1) away") << QStringList{} << 1 << 0;
    QTest::newRow("block") << QStringLiteral("{ join #x }") << QStringList{} << 1 << 0;
    QTest::newRow("module") << QStringLiteral("dcc.send bob file.txt") << QStringList{} << 1 << 0;
    QTest::newRow("identify") << QStringLiteral("msg NickServ IDENTIFY SECRET-a") << QStringList{} << 0 << 1;
    QTest::newRow("pass") << QStringLiteral("quote PASS SECRET-b") << QStringList{} << 0 << 1;
    QTest::newRow("key") << QStringLiteral("join #k SECRET-c") << QStringList{} << 0 << 1;
    QTest::newRow("empty") << QStringLiteral(";;\n\n  ;  ") << QStringList{} << 0 << 0;
}

void TestKvircConfig::scripts()
{
    QFETCH(QString, script);
    QFETCH(QStringList, commands);
    QFETCH(int, scripted);
    QFETCH(int, leftOut);
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("serverdb.kvc")),
          "[Net]\nNServers=1\nOnLoginCommand=" + kvc(script) + "\n0_Hostname=irc.example.org\n");
    const ClientConfig config = KvircConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, commands);
    QCOMPARE(n.scriptedCommandsLeftOut, scripted);
    QCOMPARE(n.commandsLeftOut, leftOut);
    // Its own commands, even left out, make the network used
    QCOMPARE(n.used, !commands.isEmpty() || scripted > 0 || leftOut > 0);
    QVERIFY(!everything(config).contains(QLatin1String("SECRET")));
}

void TestKvircConfig::identity()
{
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("serverdb.kvc")), "[Net]\nNServers=1\n0_Hostname=irc.example.org\n");
    // No default named: the first identity, one with a nick
    write(dir.filePath(QStringLiteral("identities.kvc")),
          "[nonick]\nUserName=x\nOnLoginCommand=join%20#nonick\n"
          "[first]\nNickName=f\nOnConnectCommand=join%20#first\n"
          "[second]\nNickName=s\nOnLoginCommand=join%20#second\n");
    ClientConfig config = KvircConfig::read(dir.path());
    QCOMPARE(config.networks.first().commands, QStringList({QStringLiteral("join #first")}));
    // Its commands are not the network's own
    QVERIFY(!config.networks.first().used);
    // The default named, before any group: that one
    write(dir.filePath(QStringLiteral("identities.kvc")),
          "DefaultIdentity=second\n[first]\nNickName=f\nOnLoginCommand=join%20#first\n"
          "[second]\nNickName=s\nOnLoginCommand=join%20#second\n");
    config = KvircConfig::read(dir.path());
    QCOMPARE(config.networks.first().commands, QStringList({QStringLiteral("join #second")}));
    // One that does not exist: the first
    write(dir.filePath(QStringLiteral("identities.kvc")),
          "[KVIrc]\nDefaultIdentity=gone\n[first]\nNickName=f\nOnLoginCommand=join%20#first\n");
    config = KvircConfig::read(dir.path());
    QCOMPARE(config.networks.first().commands, QStringList({QStringLiteral("join #first")}));
}

void TestKvircConfig::folders()
{
    // The config folder itself, the same
    const ClientConfig config = KvircConfig::read(m_dir.filePath(QStringLiteral("config")));
    QVERIFY(config.found);
    QCOMPARE(config.networks.size(), m_config.networks.size());
    QCOMPARE(config.friends, m_config.friends);
    // Nothing of KVIrc's
    QTemporaryDir empty;
    QVERIFY(!KvircConfig::read(empty.path()).found);
    QVERIFY(!KvircConfig::read(QString()).found);
    // The identities alone are not KVIrc's settings
    write(empty.filePath(QStringLiteral("config/identities.kvc")), "[home]\nNickName=x\n");
    QVERIFY(!KvircConfig::read(empty.path()).found);
    // The options alone are
    write(empty.filePath(QStringLiteral("config/main.kvc")), "[User]\nstringNickname1=solo\n");
    const ClientConfig solo = KvircConfig::read(empty.path());
    QVERIFY(solo.found);
    QCOMPARE(solo.nick, QStringLiteral("solo"));
    QVERIFY(solo.networks.isEmpty());
}

void TestKvircConfig::encodings()
{
    QTemporaryDir dir;
    // %HH, UTF-8 bytes as they are, line breaks of Windows, spaces at the
    // end of a line and after "="
    write(dir.filePath(QStringLiteral("config/main.kvc")),
          "# KVIrc configuration file\r\n[User]\r\nstringNickname1=  andre  \r\nstringRealname=Andr%c3%a9%20L\r\n"
          "stringUsername=\xc3\xa9t\xc3\xa9\r\n");
    write(dir.filePath(QStringLiteral("config/serverdb.kvc")),
          "[Caf%c3%a9%20Net]\r\nNServers=1\r\n0_Hostname=irc.cafe.example \r\n0_Port=6697\r\n0_SSL=TRUE\r\n"
          "0_AutoConnect=1\r\n");
    const ClientConfig config = KvircConfig::read(dir.path());
    QCOMPARE(config.nick, QStringLiteral("andre"));
    QCOMPARE(config.realName, QString::fromUtf8("Andr\xc3\xa9 L"));
    QCOMPARE(config.user, QString::fromUtf8("\xc3\xa9t\xc3\xa9"));
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.name, QString::fromUtf8("Caf\xc3\xa9 Net"));
    QCOMPARE(n.host, QStringLiteral("irc.cafe.example"));
    // "true" whatever its case; nothing else
    QVERIFY(n.tls);
    QVERIFY(!n.autoConnect);
}

void TestKvircConfig::defaultFolder()
{
    // Never the user's own folders: those of the test only
    QTemporaryDir home;
    QTemporaryDir appData;
    QTemporaryDir local;
    const Env profile("USERPROFILE", home.path());
    const Env homeVar("HOME", home.path());
    const Env appDataVar("APPDATA", appData.path());
    QVERIFY(KvircConfig::defaultFolder().isEmpty());

    // Where its setup puts it
#ifdef Q_OS_WIN
    const QString proposed = QDir::cleanPath(appData.filePath(QStringLiteral("KVIrc4")));
    const QString pointer = home.filePath(QStringLiteral("kvirc4.ini"));
#else
    const QString proposed = QDir::cleanPath(home.filePath(QStringLiteral(".config/KVIrc")));
    const QString pointer = home.filePath(QStringLiteral(".kvirc4.rc"));
#endif
    write(proposed + QStringLiteral("/config/main.kvc"), "[User]\nstringNickname1=a\n");
    QCOMPARE(KvircConfig::defaultFolder(), proposed);

    // Where its pointer file says, first
    write(local.filePath(QStringLiteral("config/serverdb.kvc")), "[X]\nNServers=1\n0_Hostname=a\n");
    write(pointer, "# KVIrc configuration file\n[Main]\nLocalKvircDirectory="
                       + kvc(QDir::toNativeSeparators(local.path())) + "\nSourcesDate=20210101\n");
    QCOMPARE(KvircConfig::defaultFolder(), QDir::cleanPath(local.path()));
    // A folder without settings: the next
    QVERIFY(QFile::remove(local.filePath(QStringLiteral("config/serverdb.kvc"))));
    QCOMPARE(KvircConfig::defaultFolder(), proposed);
}

void TestKvircConfig::clients()
{
    QCOMPARE(ClientConfig::clientName(QStringLiteral("kvirc")), QStringLiteral("KVIrc"));
    // Read through the list of clients, the same
    const ClientConfig config = ClientConfig::read(QStringLiteral("kvirc"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("kvirc"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
}

QTEST_GUILESS_MAIN(TestKvircConfig)
#include "tst_kvircconfig.moc"
