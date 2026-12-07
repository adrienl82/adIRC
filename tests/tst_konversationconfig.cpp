// SPDX-License-Identifier: GPL-3.0-or-later
// Konversation's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "konversationconfig.h"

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

// As Konversation writes konversationrc (KConfig): its groups in their
// order, the networks numbered as in its list, their servers and channels
// in groups of their own, the passwords in plain text
const QByteArray konversationrc = QByteArrayLiteral(R"konv([Aliases]
AliasList=bug /exec bug,cmd /exec cmd,hi /msg %0 hello

[Flags]
DisableExpansion=false

[General Options]
CommandChar=/

[Highlight List]
HighlightNick=true

[Highlight0]
AutoText=
ChatWindows=
Color=#ff0000
Notify=true
Pattern=release
RegExp=false
Sound=

[Highlight1]
ChatWindows=
Notify=true
Pattern=ad(i|o)rc\\s+\\d+
RegExp=true

[Highlight2]
ChatWindows=#kde, #other
Notify=true
Pattern=windowed
RegExp=false

[Highlight3]
ChatWindows=
Notify=false
Pattern=quiet word
RegExp=false

[Highlight4]
Pattern=\sspaced\s
RegExp=false

[Highlight5]
Pattern=what?
RegExp=false

[Highlight6]
Pattern=bad(regex
RegExp=true

[Highlight7]
Pattern=good morning
RegExp=0

[Highlight8]
Pattern=/slashed/
RegExp=false

[Highlight10]
Pattern=never read
RegExp=false

[Identity 0]
AuthType=nickserv
AwayMessage=/me is away: %s
Bot=NickServ
Codec=UTF-8
Ident=konvuser
Name=Default Identity
NickservCommand=identify
Nicknames=konvnick,konvnick_,konvnick__
Password=SECRET-konv-nickserv
Realname=Konversation User
SaslAccount=

[Identity 1]
AuthType=saslplain
Ident=work
Name=Work
Nicknames=worknick
Password=SECRET-konv-sasl
Realname=Work Name
SaslAccount=workaccount

[Identity 2]
AuthType=saslexternal
Name=Cert
Nicknames=certnick
PemClientCertFile=/home/u/cert.pem

[Identity 3]
AuthType=pemclientcert
Name=CertFP
Nicknames=fpnick

[Identity 10]
AuthType=serverpw
Name=Bouncer
Nicknames=,bncnick
Password=SECRET-konv-bnc-identity

[Ignore List]
Ignore0=troll!*,3
Ignore1=*!*@spam.example,63
Ignore2=dcc!*@*,16
Ignore3=inviter!*@*,32
Ignore4=friend!*@*,-2147483585
Ignore5=what?!*@*,1
Ignore6=nothing!*@*,0
Ignore7=noflags
Ignore9=gap!*@*,63

[ServerGroup 0]
AutoConnect=false
AutoJoinChannels=Channel 0
ChannelHistory=
ConnectCommands=
EnableNotifications=true
Expanded=false
Identity=Default Identity
Name=libera
NotifyList=
ServerList=Server 0

[Server 0]
BypassProxy=false
Password=
Port=6697
SSLEnabled=true
Server=irc.libera.chat

[Channel 0]
Name=#konversation
Password=

[ServerGroup 1]
AutoConnect=true
AutoJoinChannels=Channel 1,Channel 2,Channel 3
ChannelHistory=Channel 4
ConnectCommands=/msg NickServ identify SECRET-konv-cmd; /mode %nick +x;/umode +w;/m alice hello from %nick;/amsg hi all;/hi bob;%BBold%B;PRIVMSG bob :raw hello;/whois bob;AWAY :back soon;/join #keyed SECRET-konv-key;/unaway;/unvoice bob;/CTCP alice VERSION
EnableNotifications=true
Expanded=true
Identity=Default Identity
Name=OFTC
NotifyList=alice bob
ServerList=Server 1,Server 2

[Server 1]
BypassProxy=false
Password=
Port=6697
SSLEnabled=true
Server=irc.oftc.net

[Server 2]
Port=6667
SSLEnabled=false
Server=IRC6.oftc.net

[Channel 1]
Name=#oftc
Password=

[Channel 2]
Name=#secret
Password=SECRET-konv-chankey

[Channel 3]
Name=nochannel
Password=

[Channel 4]
EnableNotifications=true
Name=#history
Password=

[ServerGroup 2]
Identity=Default Identity
Name=bnc
ServerList=Server 3

[Server 3]
Password=SECRET-konv-bnc
Port=7000
SSLEnabled=false
Server=bnc.example.org

[ServerGroup 3]
Identity=Work
Name=work
NotifyList=Alice carol
ServerList=Server 4

[Server 4]
Port=abc
SSLEnabled=false
Server=irc.work.example

[ServerGroup 4]
Identity=Nobody
Name=fallback
ServerList=Server 5

[Server 5]
Server=irc.fallback.example

[ServerGroup 5]
Identity=Cert
Name=certnet
ServerList=Server 6

[Server 6]
SSLEnabled=false
Server=irc.cert.example

[ServerGroup 6]
Identity=Bouncer
Name=bnc2
ServerList=Server 7

[Server 7]
Port=6697
SSLEnabled=true
Server=bnc2.example.org

[ServerGroup 7]
Identity=CertFP
Name=fpnet
ServerList=Server 8

[Server 8]
Port=6697
SSLEnabled=true
Server=irc.fp.example

[ServerGroup 8]
Identity=Default Identity
Name=empty
ServerList=

[ServerGroup 9]
AutoJoinChannels=Channel 5
Identity=Default Identity
Name=freenode
ServerList=Server 10

[Server 10]
Port=8001
SSLEnabled=false
Server=chat.freenode.net

[Channel 5]
Name=#konversation
Password=

[ServerGroup 10]
Identity=Default Identity
Name=last
ServerList=Server 9

[Server 9]
Server=irc.last.example
)konv");

// One network, with these commands on connect, and more settings
QByteArray oneNetwork(const QByteArray &commands, const QByteArray &more = {})
{
    return QByteArrayLiteral("[ServerGroup 0]\nName=net\nServerList=Server 0\nConnectCommands=") + commands
           + QByteArrayLiteral("\n\n[Server 0]\nServer=irc.example.org\n\n") + more;
}

} // namespace

class TestKonversationConfig : public QObject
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
    void commandCharacter();
    void syntax();
    void used();
    void folders();
    void defaultFolder();
    void clients();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestKonversationConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    write(m_dir.filePath(QStringLiteral("konversationrc")), konversationrc);
    m_config = KonversationConfig::read(m_dir.path());
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("konversation"));
    QCOMPARE(m_config.folder, QDir::cleanPath(m_dir.path()));
}

void TestKonversationConfig::networks()
{
    // In the order of their numbers (10 after 9); a network without a
    // server skipped
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    QCOMPARE(names, QStringList({QStringLiteral("libera"), QStringLiteral("OFTC"), QStringLiteral("bnc"),
                                 QStringLiteral("work"), QStringLiteral("fallback"), QStringLiteral("certnet"),
                                 QStringLiteral("bnc2"), QStringLiteral("fpnet"), QStringLiteral("freenode"),
                                 QStringLiteral("last")}));
}

void TestKonversationConfig::servers()
{
    // The first server; all of them to know the network again
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc);
    QCOMPARE(oftc->host, QStringLiteral("irc.oftc.net"));
    QCOMPARE(oftc->port, quint16(6697));
    QVERIFY(oftc->tls);
    QCOMPARE(oftc->hosts, QStringList({QStringLiteral("irc.oftc.net"), QStringLiteral("irc6.oftc.net")}));
    QVERIFY(oftc->autoConnect);
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QVERIFY(libera->tls);
    QVERIFY(!libera->autoConnect);
    const ClientConfig::Network *bnc = network(m_config, QStringLiteral("bnc"));
    QVERIFY(bnc);
    QCOMPARE(bnc->host, QStringLiteral("bnc.example.org"));
    QCOMPARE(bnc->port, quint16(7000));
    QVERIFY(!bnc->tls);
    // A port that is not one, none: the default
    const ClientConfig::Network *work = network(m_config, QStringLiteral("work"));
    QVERIFY(work);
    QCOMPARE(work->port, quint16(6667));
    const ClientConfig::Network *last = network(m_config, QStringLiteral("last"));
    QVERIFY(last);
    QCOMPARE(last->port, quint16(6667));
    QVERIFY(!last->tls);
    // A client certificate goes with TLS, as in Konversation
    const ClientConfig::Network *cert = network(m_config, QStringLiteral("certnet"));
    QVERIFY(cert);
    QVERIFY(cert->tls);
    QCOMPARE(cert->port, quint16(6697));
    const ClientConfig::Network *freenode = network(m_config, QStringLiteral("freenode"));
    QVERIFY(freenode);
    QCOMPARE(freenode->host, QStringLiteral("chat.freenode.net"));
    QCOMPARE(freenode->port, quint16(8001));
}

void TestKonversationConfig::names()
{
    // Those of the network's identity; the first identity, Konversation's
    // default one, for the others
    QCOMPARE(m_config.nick, QStringLiteral("konvnick"));
    QCOMPARE(m_config.user, QStringLiteral("konvuser"));
    QCOMPARE(m_config.realName, QStringLiteral("Konversation User"));
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc);
    QCOMPARE(oftc->nick, QStringLiteral("konvnick"));
    QCOMPARE(oftc->user, QStringLiteral("konvuser"));
    QCOMPARE(oftc->realName, QStringLiteral("Konversation User"));
    const ClientConfig::Network *work = network(m_config, QStringLiteral("work"));
    QVERIFY(work);
    QCOMPARE(work->nick, QStringLiteral("worknick"));
    QCOMPARE(work->user, QStringLiteral("work"));
    QCOMPARE(work->realName, QStringLiteral("Work Name"));
    // An identity that is not there: the default one
    const ClientConfig::Network *fallback = network(m_config, QStringLiteral("fallback"));
    QVERIFY(fallback);
    QCOMPARE(fallback->nick, QStringLiteral("konvnick"));
    // The first nick that is one; no user name of its own
    const ClientConfig::Network *bnc2 = network(m_config, QStringLiteral("bnc2"));
    QVERIFY(bnc2);
    QCOMPARE(bnc2->nick, QStringLiteral("bncnick"));
    QVERIFY(bnc2->user.isEmpty());
}

void TestKonversationConfig::commands()
{
    // %nick as $me; /umode as /mode $me, /m as /msg, /unaway as /back,
    // /unvoice as /devoice; what Konversation sends as it is through /quote
    // when adIRC would read it as one of its commands; those with a
    // password, Konversation's own commands, aliases and formatting codes
    // left out
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc);
    QCOMPARE(oftc->commands,
             QStringList({QStringLiteral("mode $me +x"), QStringLiteral("mode $me +w"),
                          QStringLiteral("msg alice hello from $me"), QStringLiteral("quote PRIVMSG bob :raw hello"),
                          QStringLiteral("whois bob"), QStringLiteral("quote AWAY :back soon"),
                          QStringLiteral("back"), QStringLiteral("devoice bob"),
                          QStringLiteral("ctcp alice VERSION")}));
    QCOMPARE(oftc->commandsLeftOut, 2);
    QCOMPARE(oftc->scriptedCommandsLeftOut, 3);
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QVERIFY(libera->commands.isEmpty());
    QCOMPARE(libera->commandsLeftOut, 0);
}

void TestKonversationConfig::channels()
{
    // Those with a key left out; a name that is not a channel's skipped, as
    // Konversation skips it; the channels joined before not joined
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc);
    QCOMPARE(oftc->channels, QStringList({QStringLiteral("#oftc")}));
    QCOMPARE(oftc->keyedChannelsLeftOut, QStringList({QStringLiteral("#secret")}));
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QCOMPARE(libera->channels, QStringList({QStringLiteral("#konversation")}));
}

void TestKonversationConfig::login()
{
    using Login = ClientConfig::Login;
    const auto login = [this](const char *name) {
        const ClientConfig::Network *n = network(m_config, QString::fromLatin1(name));
        return n ? n->login : Login::Other;
    };
    // NickServ, with its bot, command and password
    QCOMPARE(login("OFTC"), Login::NickServ);
    QCOMPARE(login("fallback"), Login::NickServ);
    // The server's password first
    QCOMPARE(login("bnc"), Login::ServerPassword);
    // SASL PLAIN, its account
    QCOMPARE(login("work"), Login::Sasl);
    QCOMPARE(network(m_config, QStringLiteral("work"))->saslUser, QStringLiteral("workaccount"));
    // SASL EXTERNAL, or a client certificate alone
    QCOMPARE(login("certnet"), Login::SaslExternal);
    QCOMPARE(login("fpnet"), Login::SaslExternal);
    // The identity's server password
    QCOMPARE(login("bnc2"), Login::ServerPassword);
}

void TestKonversationConfig::friends()
{
    // The notify lists of all the networks, each nick once
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob"), QStringLiteral("carol")}));
}

void TestKonversationConfig::ignores()
{
    // For what their flags ignore: DCC (16) and invitations (32) the other
    // way round from adIRC's; up to the first number missing
    QCOMPARE(m_config.ignores,
             QStringList({QStringLiteral("troll!*@* channel private"), QStringLiteral("*!*@spam.example"),
                          QStringLiteral("dcc!*@* dcc"), QStringLiteral("inviter!*@* invite")}));
    // An exception; a "?", which adIRC reads as a wildcard
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 1);
    QCOMPARE(m_config.ignoresLeftOut, 1);
}

void TestKonversationConfig::highlights()
{
    // Found anywhere, as "*word*", or as a word where the pattern has
    // spaces; regular expressions, and the patterns with adIRC's wildcards
    // or slashes as one; up to the first number missing
    QCOMPARE(m_config.highlightWords,
             QStringList({QStringLiteral("*release*"), QStringLiteral("/ad(i|o)rc\\s+\\d+/"), QStringLiteral("spaced"),
                          QStringLiteral("/what\\?/"), QStringLiteral("*good morning*"),
                          QStringLiteral("/\\/slashed\\//")}));
    // Those of some chat windows, those without a notification, a regular
    // expression that is not valid
    QCOMPARE(m_config.highlightsLeftOut, QStringList({QStringLiteral("windowed"), QStringLiteral("quiet word"),
                                                      QStringLiteral("/bad(regex/")}));
    QVERIFY(m_config.highlightExceptions.isEmpty());
    QVERIFY(m_config.alwaysHighlightLeftOut.isEmpty());
}

void TestKonversationConfig::noPassword()
{
    QVERIFY(!everything(m_config).contains(QLatin1String("SECRET")));
}

void TestKonversationConfig::connectCommands_data()
{
    QTest::addColumn<QByteArray>("commands");
    QTest::addColumn<QStringList>("kept");
    QTest::addColumn<int>("passwords");
    QTest::addColumn<int>("scripted");

    QTest::newRow("nick") << QByteArray("/msg alice hi %nick;/mode %nick +x")
                          << QStringList{QStringLiteral("msg alice hi $me"), QStringLiteral("mode $me +x")} << 0 << 0;
    QTest::newRow("split") << QByteArray(" ; ;/nick other ;  ") << QStringList{QStringLiteral("nick other")} << 0 << 0;
    QTest::newRow("spaces") << QByteArray("/msg   alice    hello   there")
                            << QStringList{QStringLiteral("msg alice hello there")} << 0 << 0;
    QTest::newRow("case") << QByteArray("/JOIN #a;/M bob hi")
                          << QStringList{QStringLiteral("join #a"), QStringLiteral("msg bob hi")} << 0 << 0;
    QTest::newRow("umode") << QByteArray("/umode +x;/umode")
                           << QStringList{QStringLiteral("mode $me +x"), QStringLiteral("mode $me")} << 0 << 0;
    QTest::newRow("same") << QByteArray("/query alice;/notice bob hi;/topic #a new topic;/quote CAP LS")
                          << QStringList{QStringLiteral("query alice"), QStringLiteral("notice bob hi"),
                                         QStringLiteral("topic #a new topic"), QStringLiteral("quote CAP LS")}
                          << 0 << 0;
    QTest::newRow("konversation") << QByteArray("/amsg hi;/exec script;/cycle;/ping alice") << QStringList() << 0
                                  << 4;
    QTest::newRow("scripts") << QByteArray("/media;/uptime") << QStringList() << 0 << 2;
    // An alias is found by its exact name: /Media is sent to the server
    QTest::newRow("alias case") << QByteArray("/Media") << QStringList{QStringLiteral("Media")} << 0 << 0;
    QTest::newRow("formatting") << QByteArray("/msg #a %Bbold;/msg #a 100%% sure") << QStringList() << 0 << 2;
    QTest::newRow("percent") << QByteArray("/msg #a 100% sure") << QStringList{QStringLiteral("msg #a 100% sure")}
                             << 0 << 0;
    QTest::newRow("unknown") << QByteArray("/whois bob;/foo bar;MODE %nick +i")
                             << QStringList{QStringLiteral("whois bob"), QStringLiteral("foo bar"),
                                            QStringLiteral("MODE $me +i")}
                             << 0 << 0;
    QTest::newRow("quote") << QByteArray("/help;PRIVMSG bob :hi;back")
                           << QStringList{QStringLiteral("quote help"), QStringLiteral("quote PRIVMSG bob :hi"),
                                          QStringLiteral("quote back")}
                           << 0 << 0;
    QTest::newRow("passwords") << QByteArray("/msg NickServ IDENTIFY s3cret;/oper me pw;/join #k key;PASS s3cret;"
                                             "/ns ghost konvnick s3cret")
                               << QStringList() << 5 << 0;
}

void TestKonversationConfig::connectCommands()
{
    QFETCH(QByteArray, commands);
    QFETCH(QStringList, kept);
    QFETCH(int, passwords);
    QFETCH(int, scripted);
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("konversationrc")), oneNetwork(commands));
    const ClientConfig config = KonversationConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, kept);
    QCOMPARE(n.commandsLeftOut, passwords);
    QCOMPARE(n.scriptedCommandsLeftOut, scripted);
}

void TestKonversationConfig::commandCharacter()
{
    // Another command character: "/" starts a line sent as it is; the
    // formatting codes kept when Konversation does not replace them
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("konversationrc")),
          oneNetwork(".msg alice 100%B;.join #a;/msg bob hi;.unaway",
                     "[General Options]\nCommandChar=.\n\n[Flags]\nDisableExpansion=true\n"));
    const ClientConfig config = KonversationConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    QCOMPARE(config.networks.first().commands,
             QStringList({QStringLiteral("msg alice 100%B"), QStringLiteral("join #a"), QStringLiteral("quote /msg bob hi"),
                          QStringLiteral("back")}));
}

void TestKonversationConfig::syntax()
{
    // As KConfig reads it: a byte order mark, comments, Windows line breaks,
    // spaces around "=", \s and \xNN; a list with an escaped comma; the last
    // value of a key; an empty boolean true; a key deleted; a translation
    // and a value to expand not read; a group header without its "]", the
    // group before kept; "[$i]"
    QTemporaryDir dir;
    QByteArray text = QByteArrayLiteral("\xEF\xBB\xBF# konversationrc\n"
                                        "[ServerGroup 0]\n"
                                        "Name =   Spaced\\sName  \n"
                                        "Name[fr]=Nom\n"
                                        "Identity[$e]=$HOME\n"
                                        "ServerList=Server 0,Server\\\\, odd\n"
                                        "AutoConnect=\n"
                                        "\n"
                                        "[Server 0]\n"
                                        "Server=irc.del\\x41.example\n"
                                        "SSLEnabled=yes\n"
                                        "SSLEnabled=Off\n"
                                        "Port=6697\n"
                                        "\n"
                                        "[Server, odd]\n"
                                        "Server=odd.example\n"
                                        "\n"
                                        "[ServerGroup 1][$i]\n"
                                        "Name=locked\n"
                                        "ServerList=Server 1\n"
                                        "AutoConnect=true\n"
                                        "AutoConnect[$d]\n"
                                        "[Broken header\n"
                                        "Name=still locked\n"
                                        "\n"
                                        "[Server 1]\n"
                                        "Server=irc.locked.example\n"
                                        "\n"
                                        "[Identity 0]\n"
                                        "Name=Default Identity\n"
                                        "Nicknames=\\sk\\xC3\\xA9vin\n"
                                        "Realname=a\\sb\\qc\n");
    text.replace("\n", "\r\n");
    write(dir.filePath(QStringLiteral("konversationrc")), text);
    const ClientConfig config = KonversationConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 2);
    const ClientConfig::Network &first = config.networks.at(0);
    QCOMPARE(first.name, QStringLiteral("Spaced Name"));
    QCOMPARE(first.host, QStringLiteral("irc.delA.example"));
    QCOMPARE(first.hosts, QStringList({QStringLiteral("irc.dela.example"), QStringLiteral("odd.example")}));
    QVERIFY(!first.tls);
    QCOMPARE(first.port, quint16(6697));
    QVERIFY(first.autoConnect);
    // UTF-8 written as bytes, the spaces of the value trimmed
    QCOMPARE(first.nick, QStringLiteral("kévin"));
    // After an escape KConfig does not know, the rest as KConfig leaves it
    QCOMPARE(config.realName, QStringLiteral("a b\\\\qc"));
    const ClientConfig::Network &second = config.networks.at(1);
    QCOMPARE(second.name, QStringLiteral("still locked"));
    QCOMPARE(second.host, QStringLiteral("irc.locked.example"));
    QVERIFY(!second.autoConnect);
}

void TestKonversationConfig::used()
{
    // The networks Konversation lists for everybody (libera, freenode
    // before) are not the user's, unless they joined channels there,
    // connect at startup or set commands, friends or a password
    for (const char *name : {"libera", "freenode"})
        QVERIFY2(!network(m_config, QString::fromLatin1(name))->used, name);
    for (const char *name : {"OFTC", "bnc", "work", "fallback", "certnet", "bnc2", "fpnet", "last"})
        QVERIFY2(network(m_config, QString::fromLatin1(name))->used, name);

    const QByteArray stock = QByteArrayLiteral("[ServerGroup 0]\nName=libera\nServerList=Server 0\n"
                                               "AutoJoinChannels=Channel 0\n");
    const QByteArray rest = QByteArrayLiteral("\n[Server 0]\nServer=irc.libera.chat\nPort=6697\nSSLEnabled=true\n"
                                              "\n[Channel 0]\nName=#konversation\n"
                                              "\n[Channel 1]\nName=#history\n"
                                              "\n[Channel 2]\nName=#mine\n");
    const auto usedWith = [&](const QByteArray &more) {
        QTemporaryDir dir;
        write(dir.filePath(QStringLiteral("konversationrc")), stock + more + rest);
        const ClientConfig config = KonversationConfig::read(dir.path());
        return !config.networks.isEmpty() && config.networks.first().used;
    };
    QVERIFY(!usedWith({}));
    QVERIFY(usedWith("ChannelHistory=Channel 1\n"));
    QVERIFY(usedWith("AutoConnect=true\n"));
    QVERIFY(usedWith("ConnectCommands=/mode %nick +x\n"));
    QVERIFY(usedWith("NotifyList=alice\n"));
    QVERIFY(usedWith("AutoJoinChannels=Channel 0,Channel 2\n"));
}

void TestKonversationConfig::folders()
{
    QTemporaryDir home;
    // A home folder: its .config; a user's folder on Windows: AppData\Local;
    // the file itself
    write(home.filePath(QStringLiteral(".config/konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::read(home.path()).networks.size(), m_config.networks.size());
    QTemporaryDir profile;
    write(profile.filePath(QStringLiteral("AppData/Local/konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::read(profile.path()).networks.size(), m_config.networks.size());
    const ClientConfig file = KonversationConfig::read(m_dir.filePath(QStringLiteral("konversationrc")));
    QVERIFY(file.found);
    QCOMPARE(file.networks.size(), m_config.networks.size());
    // Nothing there
    QTemporaryDir empty;
    QVERIFY(!KonversationConfig::read(empty.path()).found);
    QVERIFY(!KonversationConfig::read(QString()).found);
}

void TestKonversationConfig::defaultFolder()
{
    // Never the user's own folder: those of the test only
    QTemporaryDir home;
#if defined(Q_OS_WIN)
    QTemporaryDir local;
    const Env localVar("LOCALAPPDATA", local.path());
    QVERIFY(KonversationConfig::defaultFolder().isEmpty());
    write(local.filePath(QStringLiteral("konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(local.path()));
#elif defined(Q_OS_MACOS)
    const Env homeVar("HOME", home.path());
    QVERIFY(KonversationConfig::defaultFolder().isEmpty());
    write(home.filePath(QStringLiteral("Library/Preferences/konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral("Library/Preferences"))));
#else
    QTemporaryDir xdg;
    const Env homeVar("HOME", home.path());
    const Env xdgVar("XDG_CONFIG_HOME", QString());
    QVERIFY(KonversationConfig::defaultFolder().isEmpty());
    // Konversation's Flatpak
    const QString flatpak = home.filePath(QStringLiteral(".var/app/org.kde.konversation/config"));
    write(flatpak + QStringLiteral("/konversationrc"), konversationrc);
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(flatpak));
    // ~/.config first, else XDG_CONFIG_HOME's
    write(home.filePath(QStringLiteral(".config/konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".config"))));
    const Env xdgSet("XDG_CONFIG_HOME", xdg.path());
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(flatpak));
    write(xdg.filePath(QStringLiteral("konversationrc")), konversationrc);
    QCOMPARE(KonversationConfig::defaultFolder(), QDir::cleanPath(xdg.path()));
#endif
}

void TestKonversationConfig::clients()
{
    QCOMPARE(ClientConfig::clientName(QStringLiteral("konversation")), QStringLiteral("Konversation"));
    const ClientConfig config = ClientConfig::read(QStringLiteral("konversation"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("konversation"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
}

QTEST_GUILESS_MAIN(TestKonversationConfig)
#include "tst_konversationconfig.moc"
