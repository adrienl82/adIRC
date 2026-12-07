// SPDX-License-Identifier: GPL-3.0-or-later
// WeeChat's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "weechatconfig.h"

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

// As WeeChat 4 writes irc.conf (/save): every server with all its options,
// those it inherits without a value
const char ircConf[] = R"WEECHAT(#
# weechat -- irc.conf
#
# WARNING: It is NOT recommended to edit this file by hand,
# especially if WeeChat is running.
#

config_version = 5

[look]
buffer_switch_autojoin = on
highlight_channel = "$nick,irchl"
highlight_pv = "$nick"
highlight_server = "$nick,(?-i)CaseWord,$server-alert"

[ignore]
ignore = "*;*;^troll$"
ignore = "*;*;^.*!.*@spam\.example$"
ignore = "*;*;(?i)^bot.*$"
ignore = "*;*;^user@host\.example$"
ignore = "libera;*;^netonly$"
ignore = "*;#chan;^chanonly$"
ignore = "*;*;^b[o0]t$"
ignore = "*;*;troll2"
ignore = "*;*;^what\?$"

[server_default]
addresses = ""
anti_flood = 2000
autoconnect = off
autojoin = ""
command = ""
nicks = "defnick,defnick2"
notify = ""
password = ""
realname = "Default Real"
sasl_key = ""
sasl_mechanism = plain
sasl_password = ""
sasl_username = ""
tls = on
username = "defuser"
usermode = ""

[server]
libera.addresses = "irc.libera.chat/6697"
libera.proxy
libera.tls
libera.password
libera.sasl_mechanism
libera.sasl_username = "libuser"
libera.sasl_password = "${sec.data.libera}"
libera.autoconnect = on
libera.nicks = "alice,alice_"
libera.username
libera.realname
libera.usermode = "+iw"
libera.command = "/msg NickServ IDENTIFY ${sec.data.ns};/mode $nick +R;/wait 2 /join #late;/msg bob hello\;there;/buffer set localvar_set_x 1;/msg -server libera carol hi from $nick;/print connected;/msg bob ${info:version}"
libera.autojoin = "#weechat,#adirc"
libera.notify = "alice away,bob"
oftc.addresses = "irc.oftc.net/6697,irc6.oftc.net/6697"
oftc.tls = on
oftc.sasl_mechanism = external
oftc.realname = "OFTC Real"
oftc.autojoin = "#secret,#oftc,#open SECRET-key"
oftc.notify = "Alice,carol"
bnc.addresses = "bnc.example.org/7000"
bnc.password = "SECRET-bnc"
bnc.nicks = "bncnick"
bnc.command = "/quote PASS SECRET-cmd"
plain.addresses = "irc.plain.example"
plain.tls = off
plain.username = "${username}"
plain.autojoin = "chan1,&local,#chan1"
scram.addresses = "irc.scram.example/6697"
scram.sasl_mechanism = scram-sha-256
scram.sasl_username = "${sec.data.user}"
scram.sasl_password = "${sec.data.pass}"
ecdsa.addresses = "irc.ecdsa.example"
ecdsa.sasl_mechanism = ecdsa-nist256p-challenge
ecdsa.sasl_username = "ecuser"
ecdsa.sasl_key = "~/certs/ecdsa.pem"
test.addresses = "fake:irc.fake.example"
hidden.addresses = "${sec.data.host}/6697"
noaddr.nicks = "nobody"
irc.dotted.example.addresses = "irc.dotted.example/6667"
irc.dotted.example.tls = off
badbool.addresses = "irc.bad.example"
badbool.tls = maybe
badbool.autoconnect = On
badbool.sasl_mechanism = digest-md5
)WEECHAT";

const char weechatConf[] = R"WEECHAT(#
# weechat -- weechat.conf
#

config_version = 4

[debug]

[startup]
command_after_plugins = ""

[look]
align_end_of_lines = message
highlight = "adirc,release*,(?-i)CaseOnly,Adrien"
highlight_disable_regex = ""
highlight_regex = "flash(code|y)"
highlight_tags = "nick_boss,irc_notice+nick_toto*"
hotlist_add_conditions = "${away} || ${buffer.num_displayed} == 0"
)WEECHAT";

} // namespace

class TestWeechatConfig : public QObject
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
    void scripts_data();
    void scripts();
    void syntax();
    void oldConfig();
    void folders();
    void defaultFolder();
    void clients();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestWeechatConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    write(m_dir.filePath(QStringLiteral("irc.conf")), ircConf);
    write(m_dir.filePath(QStringLiteral("weechat.conf")), weechatConf);
    m_config = WeechatConfig::read(m_dir.path());
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("weechat"));
    QCOMPARE(m_config.folder, QDir::cleanPath(m_dir.path()));
}

void TestWeechatConfig::networks()
{
    // In irc.conf's order; WeeChat's test servers ("fake:"), an address
    // evaluated, a server without one skipped; a name with dots
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    QCOMPARE(names, QStringList({QStringLiteral("libera"), QStringLiteral("oftc"), QStringLiteral("bnc"),
                                 QStringLiteral("plain"), QStringLiteral("scram"), QStringLiteral("ecdsa"),
                                 QStringLiteral("irc.dotted.example"), QStringLiteral("badbool")}));
    // All of them the user's: WeeChat lists none of its own
    for (const ClientConfig::Network &n : m_config.networks)
        QVERIFY2(n.used, qPrintable(n.name));
}

void TestWeechatConfig::servers()
{
    // TLS inherited from [server_default], its port by default 6697
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QCOMPARE(libera->host, QStringLiteral("irc.libera.chat"));
    QCOMPARE(libera->port, quint16(6697));
    QVERIFY(libera->tls);
    QVERIFY(libera->autoConnect);
    // The first address; all of them to know the network again
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("oftc"));
    QVERIFY(oftc);
    QCOMPARE(oftc->host, QStringLiteral("irc.oftc.net"));
    QCOMPARE(oftc->hosts, QStringList({QStringLiteral("irc.oftc.net"), QStringLiteral("irc6.oftc.net")}));
    QVERIFY(!oftc->autoConnect);
    const ClientConfig::Network *bnc = network(m_config, QStringLiteral("bnc"));
    QVERIFY(bnc);
    QCOMPARE(bnc->port, quint16(7000));
    // Without TLS, 6667 by default
    const ClientConfig::Network *plain = network(m_config, QStringLiteral("plain"));
    QVERIFY(plain);
    QVERIFY(!plain->tls);
    QCOMPARE(plain->port, quint16(6667));
    const ClientConfig::Network *ecdsa = network(m_config, QStringLiteral("ecdsa"));
    QVERIFY(ecdsa);
    QVERIFY(ecdsa->tls);
    QCOMPARE(ecdsa->port, quint16(6697));
    const ClientConfig::Network *dotted = network(m_config, QStringLiteral("irc.dotted.example"));
    QVERIFY(dotted);
    QCOMPARE(dotted->host, QStringLiteral("irc.dotted.example"));
    QVERIFY(!dotted->tls);
    // A value that is not a boolean is not taken: the default
    const ClientConfig::Network *bad = network(m_config, QStringLiteral("badbool"));
    QVERIFY(bad);
    QVERIFY(bad->tls);
    QCOMPARE(bad->port, quint16(6697));
    QVERIFY(!bad->autoConnect);
}

void TestWeechatConfig::names()
{
    // The server's, else [server_default]'s; ${username} (the system's
    // user) unknown here
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QCOMPARE(libera->nick, QStringLiteral("alice"));
    QCOMPARE(libera->user, QStringLiteral("defuser"));
    QCOMPARE(libera->realName, QStringLiteral("Default Real"));
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("oftc"));
    QVERIFY(oftc);
    QCOMPARE(oftc->nick, QStringLiteral("defnick"));
    QCOMPARE(oftc->realName, QStringLiteral("OFTC Real"));
    const ClientConfig::Network *plain = network(m_config, QStringLiteral("plain"));
    QVERIFY(plain);
    QVERIFY(plain->user.isEmpty());
    QCOMPARE(m_config.nick, QStringLiteral("defnick"));
    QCOMPARE(m_config.user, QStringLiteral("defuser"));
    QCOMPARE(m_config.realName, QStringLiteral("Default Real"));
}

void TestWeechatConfig::commands()
{
    // The user mode first; $nick as $me, "\;", /wait and -server; those
    // with a password (${sec.data...}, PASS), WeeChat's expressions and
    // its own commands left out
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QCOMPARE(libera->commands,
             QStringList({QStringLiteral("mode $me +iw"), QStringLiteral("mode $me +R"), QStringLiteral("join #late"),
                          QStringLiteral("msg bob hello;there"), QStringLiteral("msg carol hi from $me")}));
    QCOMPARE(libera->commandsLeftOut, 1);
    QCOMPARE(libera->scriptedCommandsLeftOut, 3);
    const ClientConfig::Network *bnc = network(m_config, QStringLiteral("bnc"));
    QVERIFY(bnc);
    QVERIFY(bnc->commands.isEmpty());
    QCOMPARE(bnc->commandsLeftOut, 1);
}

void TestWeechatConfig::channels()
{
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("libera"));
    QVERIFY(libera);
    QCOMPARE(libera->channels, QStringList({QStringLiteral("#weechat"), QStringLiteral("#adirc")}));
    // The keys go with the first channels
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("oftc"));
    QVERIFY(oftc);
    QCOMPARE(oftc->channels, QStringList({QStringLiteral("#oftc"), QStringLiteral("#open")}));
    QCOMPARE(oftc->keyedChannelsLeftOut, QStringList({QStringLiteral("#secret")}));
    // "#" added, once each
    const ClientConfig::Network *plain = network(m_config, QStringLiteral("plain"));
    QVERIFY(plain);
    QCOMPARE(plain->channels, QStringList({QStringLiteral("#chan1"), QStringLiteral("&local")}));
}

void TestWeechatConfig::login()
{
    const auto login = [this](const char *name) {
        const ClientConfig::Network *n = network(m_config, QString::fromLatin1(name));
        return n ? n->login : ClientConfig::Login::Other;
    };
    QCOMPARE(login("libera"), ClientConfig::Login::Sasl);
    QCOMPARE(network(m_config, QStringLiteral("libera"))->saslUser, QStringLiteral("libuser"));
    QCOMPARE(login("oftc"), ClientConfig::Login::SaslExternal);
    QCOMPARE(login("bnc"), ClientConfig::Login::ServerPassword);
    QCOMPARE(login("plain"), ClientConfig::Login::None);
    // An account kept in sec.conf: the nick's
    QCOMPARE(login("scram"), ClientConfig::Login::Sasl);
    QCOMPARE(network(m_config, QStringLiteral("scram"))->saslUser, QStringLiteral("defnick"));
    // ECDSA, with its key: SASL for adIRC, with the account's password
    QCOMPARE(login("ecdsa"), ClientConfig::Login::Sasl);
    QCOMPARE(network(m_config, QStringLiteral("ecdsa"))->saslUser, QStringLiteral("ecuser"));
    // A mechanism WeeChat does not know: PLAIN, without an account
    QCOMPARE(login("badbool"), ClientConfig::Login::None);
}

void TestWeechatConfig::friends()
{
    // The notify lists of the servers, once each
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob"), QStringLiteral("carol")}));
}

void TestWeechatConfig::ignores()
{
    // The masks of /ignore add, flags dropped; those of one server or
    // channel, the regular expressions, a ? and an unanchored one left out
    QCOMPARE(m_config.ignores, QStringList({QStringLiteral("troll!*@*"), QStringLiteral("*!*@spam.example"),
                                            QStringLiteral("bot*!*@*"), QStringLiteral("*!user@host.example")}));
    QCOMPARE(m_config.ignoresLeftOut, 5);
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 0);
}

void TestWeechatConfig::highlights()
{
    // weechat.conf's words and regular expression, irc.conf's words but
    // $nick; the case, $server and the tags left out; nick_ apart
    QCOMPARE(m_config.highlightWords,
             QStringList({QStringLiteral("adirc"), QStringLiteral("release*"), QStringLiteral("Adrien"),
                          QStringLiteral("/flash(code|y)/"), QStringLiteral("irchl")}));
    QCOMPARE(m_config.highlightsLeftOut,
             QStringList({QStringLiteral("(?-i)CaseOnly"), QStringLiteral("(?-i)CaseWord"),
                          QStringLiteral("$server-alert"), QStringLiteral("irc_notice+nick_toto*")}));
    QCOMPARE(m_config.alwaysHighlightLeftOut, QStringList({QStringLiteral("boss")}));
    QVERIFY(m_config.highlightExceptions.isEmpty());
}

void TestWeechatConfig::noPassword()
{
    const QString text = everything(m_config);
    QVERIFY(!text.contains(QLatin1String("SECRET")));
    QVERIFY(!text.contains(QLatin1String("sec.data")));
}

void TestWeechatConfig::scripts_data()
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
    QTest::newRow("\\;") << QStringLiteral("/msg bob a\\;b") << QStringList{QStringLiteral("msg bob a;b")} << 0 << 0;
    QTest::newRow("$nick") << QStringLiteral("/mode $nick +x") << QStringList{QStringLiteral("mode $me +x")} << 0
                           << 0;
    QTest::newRow("a $ of text") << QStringLiteral("/msg bob costs $5")
                                 << QStringList{QStringLiteral("msg bob costs $5")} << 0 << 0;
    QTest::newRow("$channel") << QStringLiteral("/msg $channel hi") << QStringList{} << 1 << 0;
    QTest::newRow("$server") << QStringLiteral("/msg bob $server") << QStringList{} << 1 << 0;
    QTest::newRow("${...}") << QStringLiteral("/msg bob ${info:version}") << QStringList{} << 1 << 0;
    QTest::newRow("sec.data") << QStringLiteral("/quote CAP ${sec.data.x}") << QStringList{} << 0 << 1;
    QTest::newRow("wait") << QStringLiteral("/wait 5 /join #late") << QStringList{QStringLiteral("join #late")} << 0
                          << 0;
    QTest::newRow("wait ms") << QStringLiteral("/wait 500ms /mode $nick +i")
                             << QStringList{QStringLiteral("mode $me +i")} << 0 << 0;
    QTest::newRow("wait text") << QStringLiteral("/wait 5 hello") << QStringList{} << 1 << 0;
    QTest::newRow("-server") << QStringLiteral("/msg -server libera bob hi")
                             << QStringList{QStringLiteral("msg bob hi")} << 0 << 0;
    QTest::newRow("buffer") << QStringLiteral("/buffer 2") << QStringList{} << 1 << 0;
    QTest::newRow("set") << QStringLiteral("/set irc.look.x on") << QStringList{} << 1 << 0;
    QTest::newRow("allchan") << QStringLiteral("/allchan /names") << QStringList{} << 1 << 0;
    QTest::newRow("identify") << QStringLiteral("/msg NickServ IDENTIFY SECRET-a") << QStringList{} << 0 << 1;
    QTest::newRow("oper") << QStringLiteral("/oper me SECRET-b") << QStringList{} << 0 << 1;
    QTest::newRow("key") << QStringLiteral("/join #k SECRET-c") << QStringList{} << 0 << 1;
    QTest::newRow("empty") << QStringLiteral(";; ; ") << QStringList{} << 0 << 0;
}

void TestWeechatConfig::scripts()
{
    QFETCH(QString, script);
    QFETCH(QStringList, commands);
    QFETCH(int, scripted);
    QFETCH(int, leftOut);
    // WeeChat writes the value as it is, between quotes
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("irc.conf")),
          "[server]\nnet.addresses = \"irc.example.org\"\nnet.command = \"" + script.toUtf8() + "\"\n");
    const ClientConfig config = WeechatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.commands, commands);
    QCOMPARE(n.scriptedCommandsLeftOut, scripted);
    QCOMPARE(n.commandsLeftOut, leftOut);
    QVERIFY(!everything(config).contains(QLatin1String("SECRET")));
}

void TestWeechatConfig::syntax()
{
    // Spaces at the start and around "=", Windows line breaks, comments,
    // "\" before a name that starts with "#", null, single quotes, quotes
    // inside a value, UTF-8; "name=value" is not an option for WeeChat
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("irc.conf")),
          "# [server]\r\n"
          "[server_default]\r\n"
          "nicks = \"fallback\"\r\n"
          "   [server]\r\n"
          "  \\#hash.addresses   =   \"irc.hash.example/6697\"   \r\n"
          "\\#hash.nicks = null\r\n"
          "\\#hash.realname = 'R\xC3\xA9" "al \"Name\"'\r\n"
          "\\#hash.command = \"/msg bob \"hi\" there\"\r\n"
          "\\#hash.username=nospace\r\n"
          "# \\#hash.autojoin = \"#commented\"\r\n");
    const ClientConfig config = WeechatConfig::read(dir.path());
    QVERIFY(config.found);
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &n = config.networks.first();
    QCOMPARE(n.name, QStringLiteral("#hash"));
    QCOMPARE(n.host, QStringLiteral("irc.hash.example"));
    QCOMPARE(n.port, quint16(6697));
    QCOMPARE(n.nick, QStringLiteral("fallback"));
    QCOMPARE(n.realName, QStringLiteral("R\u00e9al \"Name\""));
    QCOMPARE(n.commands, QStringList({QStringLiteral("msg bob \"hi\" there")}));
    QVERIFY(n.user.isEmpty());
    QVERIFY(n.channels.isEmpty());
}

void TestWeechatConfig::oldConfig()
{
    // Before WeeChat 4.0 (no config_version): "ssl" options, and no TLS
    // by default
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("irc.conf")),
          "[server_default]\n"
          "ssl = off\n"
          "[server]\n"
          "old.addresses = \"irc.old.example/6697\"\n"
          "old.ssl = on\n"
          "older.addresses = \"irc.older.example\"\n"
          "older.ssl\n");
    ClientConfig config = WeechatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 2);
    QVERIFY(config.networks.at(0).tls);
    QVERIFY(!config.networks.at(1).tls);
    QCOMPARE(config.networks.at(1).port, quint16(6667));
    // Without [server_default] either
    write(dir.filePath(QStringLiteral("irc.conf")), "[server]\nolder.addresses = \"irc.older.example\"\n");
    config = WeechatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    QVERIFY(!config.networks.first().tls);
    // Since, TLS by default
    write(dir.filePath(QStringLiteral("irc.conf")),
          "config_version = 2\n[server]\nnewer.addresses = \"irc.newer.example\"\n");
    config = WeechatConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    QVERIFY(config.networks.first().tls);
    QCOMPARE(config.networks.first().port, quint16(6697));
}

void TestWeechatConfig::folders()
{
    // The home folder: its .config/weechat, else its .weechat
    QTemporaryDir home;
    write(home.filePath(QStringLiteral(".weechat/irc.conf")), "[server]\nold.addresses = \"irc.old.example\"\n");
    ClientConfig config = WeechatConfig::read(home.path());
    QVERIFY(config.found);
    QCOMPARE(config.networks.first().name, QStringLiteral("old"));
    write(home.filePath(QStringLiteral(".config/weechat/irc.conf")), ircConf);
    config = WeechatConfig::read(home.path());
    QCOMPARE(config.networks.size(), m_config.networks.size());
    // ~/.config
    config = WeechatConfig::read(home.filePath(QStringLiteral(".config")));
    QCOMPARE(config.networks.size(), m_config.networks.size());
    // weechat.conf alone: WeeChat's, without a server
    QTemporaryDir only;
    write(only.filePath(QStringLiteral("weechat.conf")), weechatConf);
    config = WeechatConfig::read(only.path());
    QVERIFY(config.found);
    QVERIFY(config.networks.isEmpty());
    QCOMPARE(config.highlightWords.size(), 4);
    // Nothing of WeeChat's
    QTemporaryDir empty;
    QVERIFY(!WeechatConfig::read(empty.path()).found);
    QVERIFY(!WeechatConfig::read(QString()).found);
}

void TestWeechatConfig::defaultFolder()
{
    // Never the user's own folder: those of the test only
    QTemporaryDir home;
    QTemporaryDir profile;
    QTemporaryDir xdg;
    const Env homeVar("HOME", home.path());
    const Env profileVar("USERPROFILE", profile.path());
    const Env xdgVar("XDG_CONFIG_HOME", QString());
    const Env forcedVar("WEECHAT_HOME", QString());
    QVERIFY(WeechatConfig::defaultFolder().isEmpty());
    // Before WeeChat 3.2
    write(home.filePath(QStringLiteral(".weechat/weechat.conf")), weechatConf);
    QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".weechat"))));
    // XDG's folder first
    write(home.filePath(QStringLiteral(".config/weechat/irc.conf")), ircConf);
    QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".config/weechat"))));
    {
        // XDG_CONFIG_HOME instead of ~/.config
        const Env xdgSet("XDG_CONFIG_HOME", xdg.path());
        QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(home.filePath(QStringLiteral(".weechat"))));
        write(xdg.filePath(QStringLiteral("weechat/weechat.conf")), weechatConf);
        QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(xdg.filePath(QStringLiteral("weechat"))));
    }
#ifdef Q_OS_WIN
    // The user's folder, without HOME's
    QVERIFY(QDir(home.filePath(QStringLiteral(".config"))).removeRecursively());
    QVERIFY(QDir(home.filePath(QStringLiteral(".weechat"))).removeRecursively());
    write(profile.filePath(QStringLiteral(".weechat/irc.conf")), ircConf);
    QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(profile.filePath(QStringLiteral(".weechat"))));
#else
    // WEECHAT_HOME, its first folder
    QTemporaryDir forced;
    write(forced.filePath(QStringLiteral("irc.conf")), ircConf);
    const Env forcedSet("WEECHAT_HOME", forced.path() + QStringLiteral(":/tmp/data:/tmp/state:/tmp/cache:/tmp/run"));
    QCOMPARE(WeechatConfig::defaultFolder(), QDir::cleanPath(forced.path()));
#endif
}

void TestWeechatConfig::clients()
{
    QCOMPARE(ClientConfig::clientName(QStringLiteral("weechat")), QStringLiteral("WeeChat"));
    const ClientConfig config = ClientConfig::read(QStringLiteral("weechat"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("weechat"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
}

QTEST_GUILESS_MAIN(TestWeechatConfig)
#include "tst_weechatconfig.moc"
