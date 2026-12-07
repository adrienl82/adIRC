// SPDX-License-Identifier: GPL-3.0-or-later
// irssi's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "irssiconfig.h"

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

// As irssi writes its configuration (/SAVE), with networks of its default
// list and some of the user's
const char config[] = R"IRSSI(servers = (
  { address = "irc.dal.net"; chatnet = "DALnet"; port = "6667"; },
  {
    address = "irc.libera.chat";
    chatnet = "liberachat";
    port = "6697";
    use_tls = "yes";
    tls_verify = "yes";
    autoconnect = "yes";
  },
  {
    address = "irc.eu.libera.chat";
    chatnet = "LiberaChat";
    port = "6697";
    use_tls = "yes";
  },
  { address = "irc.oftc.net"; chatnet = "OFTC"; port = "6697"; use_ssl = "yes"; },
  {
    address = "bnc.example.org";
    chatnet = "bouncer";
    port = "7000";
    use_tls = "yes";
    password = "SECRET-bnc-1";
  },
  { address = "irc.cert.example"; chatnet = "CertNet"; port = "6697"; use_tls = "yes"; },
  { address = "irc.solo.example"; port = "6668"; },
  {
    address = "irc.rizon.net";
    chatnet = "Rizon";
    port = "6697";
    use_tls = "yes";
    autoconnect = "No";
  },
  { address = "irc.efnet.org"; chatnet = "EFnet"; port = "6667"; },
  { address = "irc.choopa.net"; chatnet = "EFnet"; port = "9999"; autoconnect = "Yes"; },
  { address = "xmpp.example.org"; chatnet = "Jabber"; port = "5222"; },
  { chatnet = "NoAddress"; port = "6667"; }
);

chatnets = {
  DALnet = {
    type = "IRC";
    max_kicks = "4";
    max_msgs = "20";
    max_whois = "30";
  };
  LiberaChat = {
    type = "IRC";
    nick = "adrienl";
    username = "al";
    realname = "Adrien L";
    usermode = "+iw";
    sasl_mechanism = "PLAIN";
    sasl_username = "adrien";
    sasl_password = "SECRET-sasl-2";
    autosendcmd = "/^msg NickServ IDENTIFY SECRET-ns-3; wait 2000; /mode $N +R; /msg alice hi\\; there; echo connected to $tag; /window goto 1; /^join #from-cmd";
  };
  OFTC = { type = "IRC"; max_kicks = "1"; };
  bouncer = { type = "IRC"; };
  CertNet = { type = "IRC"; sasl_mechanism = "EXTERNAL"; };
  Rizon = { type = "IRC"; };
  EFnet = { type = "IRC"; };
  Jabber = { type = "XMPP"; };
};

channels = (
  { name = "#irssi"; chatnet = "LiberaChat"; autojoin = "yes"; },
  {
    name = "#keyed";
    chatnet = "liberachat";
    autojoin = "yes";
    password = "SECRET-key-4";
  },
  {
    name = "adirc";
    chatnet = "LiberaChat";
    autojoin = "on";
    autosendcmd = "/msg chanserv op $C $N; /topic $C hello";
  },
  { name = "#lobby"; chatnet = "DALnet"; autojoin = "No"; },
  { name = "#irssi"; chatnet = "LiberaChat"; autojoin = "yes"; },
  { name = "#rizon"; chatnet = "Rizon"; autojoin = "1"; }
);

settings = {
  core = {
    real_name = "Global Name";
    user_name = "globaluser";
    nick = "globalnick";
  };
  "fe-text" = { actlist_sort = "refnum"; };
  "fe-common/core" = { theme = "default"; };
};

hilights = (
  { text = "adrien"; nick = "yes"; word = "yes"; },
  { text = "^release.*"; nick = "yes"; word = "yes"; regexp = "yes"; },
  { text = "boss!*@*"; nick = "yes"; word = "yes"; mask = "yes"; },
  { text = "Adrien"; nick = "no"; word = "yes"; fullword = "yes"; }
);

ignores = (
  { mask = "troll!*@*"; level = "MSGS PUBLICS"; },
  { mask = "spam!*@*.example"; level = "ALL"; },
  { mask = "bot!*@*"; level = "NOHILIGHT"; },
  { mask = "loud"; level = "ALL -PUBLICS NOHILIGHT"; },
  { mask = "joiner!*@*"; level = "JOINS PARTS QUITS"; },
  { mask = "chanonly!*@*"; level = "ALL"; channels = ( "#big" ); },
  { level = "PUBLICS"; pattern = "buy now"; },
  { mask = "friend!*@*"; level = "ALL"; exception = "yes"; },
  { mask = "brief!*@*"; level = "MSGS"; unignore_time = "1999999999"; },
  { mask = "netonly!*@*"; level = "ALL"; servertag = "liberachat"; },
  { mask = "quiet!*@*"; level = "NOHILIGHT"; servertag = "OFTC"; }
);

notifies = {
  alice = { };
  "bob!*@*.example.org" = { away_check = "yes"; ircnets = ( "LiberaChat" ); };
  "*wild*" = { };
};
)IRSSI";

} // namespace

class TestIrssiConfig : public QObject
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
    void used();
    void friends();
    void ignores();
    void highlights();
    void noPassword();
    void scripts_data();
    void scripts();
    void syntax();
    void folders();
    void defaultFolder();
    void clients();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestIrssiConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    write(m_dir.filePath(QStringLiteral("config")), config);
    m_config = IrssiConfig::read(m_dir.path());
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("irssi"));
    QCOMPARE(m_config.folder, QDir::cleanPath(m_dir.path()));
}

void TestIrssiConfig::networks()
{
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    // By chatnet, in the order of their servers, by the chatnet's name
    // whatever the servers' case; a server without one, by its address;
    // not another protocol's, nor a server without an address
    QCOMPARE(names, QStringList({QStringLiteral("DALnet"), QStringLiteral("LiberaChat"), QStringLiteral("OFTC"),
                                 QStringLiteral("bouncer"), QStringLiteral("CertNet"),
                                 QStringLiteral("irc.solo.example"), QStringLiteral("Rizon"),
                                 QStringLiteral("EFnet")}));
}

void TestIrssiConfig::servers()
{
    // The server irssi connects to at startup
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("LiberaChat"));
    QCOMPARE(libera->host, QStringLiteral("irc.libera.chat"));
    QCOMPARE(libera->port, quint16(6697));
    QVERIFY(libera->tls);
    QVERIFY(libera->autoConnect);
    QCOMPARE(libera->hosts, QStringList({QStringLiteral("irc.libera.chat"), QStringLiteral("irc.eu.libera.chat")}));
    // Even when it is not the first
    const ClientConfig::Network *efnet = network(m_config, QStringLiteral("EFnet"));
    QCOMPARE(efnet->host, QStringLiteral("irc.choopa.net"));
    QCOMPARE(efnet->port, quint16(9999));
    QVERIFY(efnet->autoConnect);
    // None: the first; "No" is false
    const ClientConfig::Network *rizon = network(m_config, QStringLiteral("Rizon"));
    QCOMPARE(rizon->host, QStringLiteral("irc.rizon.net"));
    QVERIFY(!rizon->autoConnect);
    // use_ssl, as older versions wrote it
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc->tls);
    QCOMPARE(oftc->port, quint16(6697));
    const ClientConfig::Network *dalnet = network(m_config, QStringLiteral("DALnet"));
    QCOMPARE(dalnet->port, quint16(6667));
    QVERIFY(!dalnet->tls);
    const ClientConfig::Network *solo = network(m_config, QStringLiteral("irc.solo.example"));
    QCOMPARE(solo->host, QStringLiteral("irc.solo.example"));
    QCOMPARE(solo->port, quint16(6668));

    // No port: irssi's, by TLS
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("config")),
          "servers = ( { address = \"a.example\"; use_tls = \"yes\"; }, { address = \"b.example\"; } );\n");
    const ClientConfig ports = IrssiConfig::read(dir.path());
    QCOMPARE(ports.networks.size(), 2);
    QCOMPARE(ports.networks.at(0).port, quint16(6697));
    QCOMPARE(ports.networks.at(1).port, quint16(6667));
}

void TestIrssiConfig::names()
{
    QCOMPARE(m_config.nick, QStringLiteral("globalnick"));
    QCOMPARE(m_config.user, QStringLiteral("globaluser"));
    QCOMPARE(m_config.realName, QStringLiteral("Global Name"));
    // The chatnet's, else the global ones
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("LiberaChat"));
    QCOMPARE(libera->nick, QStringLiteral("adrienl"));
    QCOMPARE(libera->user, QStringLiteral("al"));
    QCOMPARE(libera->realName, QStringLiteral("Adrien L"));
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QCOMPARE(oftc->nick, QStringLiteral("globalnick"));
    QCOMPARE(oftc->user, QStringLiteral("globaluser"));
    QCOMPARE(oftc->realName, QStringLiteral("Global Name"));
}

void TestIrssiConfig::commands()
{
    // The user mode first; "/^" dropped, $N as $me, "\;" kept;
    // "wait" dropped; the password, $tag and /window left out
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("LiberaChat"));
    QCOMPARE(libera->commands,
             QStringList({QStringLiteral("mode $me +iw"), QStringLiteral("mode $me +R"),
                          QStringLiteral("msg alice hi; there"), QStringLiteral("join #from-cmd")}));
    QCOMPARE(libera->commandsLeftOut, 1);
    QCOMPARE(libera->scriptedCommandsLeftOut, 2);
    QVERIFY(network(m_config, QStringLiteral("OFTC"))->commands.isEmpty());
}

void TestIrssiConfig::channels()
{
    // Those to join (yes, on), on their chatnet whatever its case, "#"
    // added, once each; the one with a key left out; the commands irssi
    // sent on joining one
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("LiberaChat"));
    QCOMPARE(libera->channels, QStringList({QStringLiteral("#irssi"), QStringLiteral("#adirc")}));
    QCOMPARE(libera->keyedChannelsLeftOut, QStringList({QStringLiteral("#keyed")}));
    QCOMPARE(libera->channelCommandsLeftOut, 2);
    // Not to join ("No", "1")
    QVERIFY(network(m_config, QStringLiteral("DALnet"))->channels.isEmpty());
    QVERIFY(network(m_config, QStringLiteral("Rizon"))->channels.isEmpty());
}

void TestIrssiConfig::login()
{
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("LiberaChat"));
    QCOMPARE(libera->login, ClientConfig::Login::Sasl);
    QCOMPARE(libera->saslUser, QStringLiteral("adrien"));
    QCOMPARE(network(m_config, QStringLiteral("bouncer"))->login, ClientConfig::Login::ServerPassword);
    QCOMPARE(network(m_config, QStringLiteral("CertNet"))->login, ClientConfig::Login::SaslExternal);
    QCOMPARE(network(m_config, QStringLiteral("DALnet"))->login, ClientConfig::Login::None);
}

void TestIrssiConfig::used()
{
    QStringList used;
    for (const ClientConfig::Network &n : m_config.networks) {
        if (n.used)
            used << n.name;
    }
    // Connecting at startup, SASL, a password, a server of the user's:
    // not those of irssi's list
    QCOMPARE(used, QStringList({QStringLiteral("LiberaChat"), QStringLiteral("bouncer"), QStringLiteral("CertNet"),
                                QStringLiteral("irc.solo.example"), QStringLiteral("EFnet")}));
}

void TestIrssiConfig::friends()
{
    // The nicks of the notify list, not a mask with wildcards
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob")}));
}

void TestIrssiConfig::ignores()
{
    QCOMPARE(m_config.ignores, QStringList({QStringLiteral("troll!*@* channel private"),
                                            QStringLiteral("spam!*@*.example"),
                                            QStringLiteral("loud!*@* private notice ctcp invite dcc")}));
    // NOHILIGHT: the nicks that never highlight
    QCOMPARE(m_config.highlightExceptions, QStringList({QStringLiteral("bot!*@*"), QStringLiteral("loud")}));
    // Joins only, a channel only, a text, a while, a network only (even
    // for NOHILIGHT: adIRC's list is for every network)
    QCOMPARE(m_config.ignoresLeftOut, 6);
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 1);
}

void TestIrssiConfig::highlights()
{
    // Words, regular expressions as adIRC writes them, once each
    QCOMPARE(m_config.highlightWords, QStringList({QStringLiteral("adrien"), QStringLiteral("/^release.*/")}));
    // The nick masks whose messages always highlight
    QCOMPARE(m_config.alwaysHighlightLeftOut, QStringList({QStringLiteral("boss!*@*")}));
    QVERIFY(m_config.highlightsLeftOut.isEmpty());
}

void TestIrssiConfig::noPassword()
{
    QVERIFY(!everything(m_config).contains(QLatin1String("SECRET")));
}

void TestIrssiConfig::scripts_data()
{
    QTest::addColumn<QString>("script");
    QTest::addColumn<QStringList>("commands");
    QTest::addColumn<int>("scripted");
    QTest::addColumn<int>("leftOut");

    QTest::newRow("one") << QStringLiteral("/join #a") << QStringList{QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("no slash") << QStringLiteral("join #a") << QStringList{QStringLiteral("join #a")} << 0 << 0;
    QTest::newRow("several") << QStringLiteral("/join #a;/join #b ; join #c")
                             << QStringList{QStringLiteral("join #a"), QStringLiteral("join #b"),
                                            QStringLiteral("join #c")}
                             << 0 << 0;
    QTest::newRow("^ and //") << QStringLiteral("/^join #a; //join #b")
                              << QStringList{QStringLiteral("join #a"), QStringLiteral("join #b")} << 0 << 0;
    QTest::newRow("\\;") << QStringLiteral("/msg bob a\\;b") << QStringList{QStringLiteral("msg bob a;b")} << 0 << 0;
    QTest::newRow("$N") << QStringLiteral("/mode $N +x") << QStringList{QStringLiteral("mode $me +x")} << 0 << 0;
    QTest::newRow("${N}") << QStringLiteral("/mode ${N} +x") << QStringList{QStringLiteral("mode $me +x")} << 0 << 0;
    QTest::newRow("$Nfoo") << QStringLiteral("/msg $Nfoo hi") << QStringList{} << 1 << 0;
    QTest::newRow("$C") << QStringLiteral("/topic $C hi") << QStringList{} << 1 << 0;
    QTest::newRow("$0") << QStringLiteral("/msg bob $0") << QStringList{} << 1 << 0;
    QTest::newRow("eval") << QStringLiteral("/eval echo hi") << QStringList{} << 1 << 0;
    QTest::newRow("window") << QStringLiteral("/window goto 2") << QStringList{} << 1 << 0;
    QTest::newRow("wait") << QStringLiteral("/wait 2000; wait -libera 500") << QStringList{} << 0 << 0;
    QTest::newRow("identify") << QStringLiteral("/msg NickServ IDENTIFY SECRET-a") << QStringList{} << 0 << 1;
    QTest::newRow("quote pass") << QStringLiteral("/quote PASS SECRET-b") << QStringList{} << 0 << 1;
    QTest::newRow("key") << QStringLiteral("/join #k SECRET-c") << QStringList{} << 0 << 1;
    QTest::newRow("empty") << QStringLiteral(";; ; ") << QStringList{} << 0 << 0;
}

void TestIrssiConfig::scripts()
{
    QFETCH(QString, script);
    QFETCH(QStringList, commands);
    QFETCH(int, scripted);
    QFETCH(int, leftOut);
    QString quoted = script;
    quoted.replace(QLatin1String("\\"), QLatin1String("\\\\")).replace(QLatin1String("\""), QLatin1String("\\\""));
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("config")),
          "servers = ( { address = \"irc.example.org\"; chatnet = \"Net\"; } );\nchatnets = { Net = { type = "
          "\"IRC\"; autosendcmd = \""
              + quoted.toUtf8() + "\"; }; };\n");
    const ClientConfig config = IrssiConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, commands);
    QCOMPARE(n.scriptedCommandsLeftOut, scripted);
    QCOMPARE(n.commandsLeftOut, leftOut);
    QVERIFY(!everything(config).contains(QLatin1String("SECRET")));
}

void TestIrssiConfig::syntax()
{
    // Comments; bare words; single quotes, as they are; escapes in double
    // quotes; a missing "=" or ";"
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("config")),
          "# servers = ( { address = \"commented.example\"; } );\n"
          "/* a comment\n   servers = ( { address = \"block.example\"; } ); */\n"
          "servers = (\n"
          "  { address = irc.bare.example; chatnet = Bare; port = 6697; use_tls = yes; autoconnect = yes }\n"
          ");\n"
          "chatnets = {\n"
          "  Bare { type = IRC; nick = 'back\\slash'; realname = \"Tab\\there \\\"quoted\\\" back\\\\slash \\101\"; }\n"
          "};\n"
          "channels = ( { name = \"#bare\"; chatnet = Bare; autojoin = Yes; } )\n");
    const ClientConfig config = IrssiConfig::read(dir.path());
    QVERIFY(config.found);
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.name, QStringLiteral("Bare"));
    QCOMPARE(n.host, QStringLiteral("irc.bare.example"));
    QCOMPARE(n.port, quint16(6697));
    QVERIFY(n.tls);
    QVERIFY(n.autoConnect);
    QCOMPARE(n.nick, QStringLiteral("back\\slash"));
    QCOMPARE(n.realName, QStringLiteral("Tab\there \"quoted\" back\\slash A"));
    QCOMPARE(n.channels, QStringList({QStringLiteral("#bare")}));
}

void TestIrssiConfig::folders()
{
    // The folder that holds .irssi, the same
    QTemporaryDir home;
    write(home.filePath(QStringLiteral(".irssi/config")), config);
    const ClientConfig held = IrssiConfig::read(home.path());
    QVERIFY(held.found);
    QCOMPARE(held.networks.size(), m_config.networks.size());
    // Nothing of irssi's
    QTemporaryDir empty;
    QVERIFY(!IrssiConfig::read(empty.path()).found);
    QVERIFY(!IrssiConfig::read(QString()).found);
    // Another program's file named config
    write(empty.filePath(QStringLiteral("config")), "[core]\n\trepositoryformatversion = 0\n\tbare = false\n");
    QVERIFY(!IrssiConfig::read(empty.path()).found);
}

void TestIrssiConfig::defaultFolder()
{
    // Never the user's own folder: those of the test only
    QTemporaryDir home;
    QTemporaryDir profile;
    const Env homeVar("HOME", home.path());
    const Env profileVar("USERPROFILE", profile.path());
    QVERIFY(IrssiConfig::defaultFolder().isEmpty());
    write(home.filePath(QStringLiteral(".irssi/config")), "settings = { core = { nick = \"me\"; }; };\n");
    QCOMPARE(IrssiConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".irssi"))));
#ifdef Q_OS_WIN
    // The user's folder, without HOME's
    QVERIFY(QFile::remove(home.filePath(QStringLiteral(".irssi/config"))));
    write(profile.filePath(QStringLiteral(".irssi/config")), "settings = { core = { nick = \"me\"; }; };\n");
    QCOMPARE(IrssiConfig::defaultFolder(), QDir::cleanPath(profile.filePath(QStringLiteral(".irssi"))));
#endif
}

void TestIrssiConfig::clients()
{
    QCOMPARE(ClientConfig::clientName(QStringLiteral("irssi")), QStringLiteral("irssi"));
    const ClientConfig config = ClientConfig::read(QStringLiteral("irssi"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("irssi"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
}

QTEST_GUILESS_MAIN(TestIrssiConfig)
#include "tst_irssiconfig.moc"
