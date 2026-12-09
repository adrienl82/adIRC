// SPDX-License-Identifier: GPL-3.0-or-later
// HexChat's settings as adIRC takes them over, never with a password
#include "hexchatconfig.h"
#include "ignorelist.h"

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
    out << c.friends << c.ignores << c.highlightWords << c.highlightExceptions << c.alwaysHighlightLeftOut;
    for (const ClientConfig::Network &n : c.networks) {
        out << n.name << n.host << n.nick << n.user << n.realName << n.saslUser;
        out << n.hosts << n.channels << n.keyedChannelsLeftOut << n.commands;
    }
    return out.join(u'\n');
}

} // namespace

class TestHexChatConfig : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void networks();
    void login();
    void used();
    void global();
    void friendsIgnoresHighlights();
    void noPassword();
    void commands_data();
    void commands();
    void missing();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestHexChatConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    const QString folder = m_dir.path();
    write(folder + QStringLiteral("/servlist.conf"),
          "v=2.16.2\n\n"
          // Set up by the user: their own nick, SASL, commands, channels
          "N=Libera.Chat\nI=adrien\ni=adrien_\nU=adrien_account\nR=Adrien L\nP=SECRET-sasl-1\nL=6\nE=UTF-8 (Unicode)\n"
          "F=12\nD=1\nS=irc.eu.libera.chat\nS=irc.libera.chat/+6697\n"
          "C=msg NickServ IDENTIFY SECRET-ns-2\nC=/mode adrien +i\nC=quote PASS SECRET-pass-3\n"
          "J=#adirc\nJ=#keyed,SECRET-key-4\nJ=#ADIRC\nJ=#qt\n\n"
          // HexChat's list, untouched: SASL by default, no password
          "N=OFTC\nE=UTF-8 (Unicode)\nF=23\nD=0\nS=irc.oftc.net\nL=6\n\n"
          // A favorite, with the global nick, on a plain port
          "N=EFnet\nE=CP1252 (Windows-1252)\nF=66\nD=0\nS=irc.efnet.org/6667\nS=efnet.port80.se\n\n"
          // NickServ, from the global names
          "N=Rizon\nP=SECRET-rizon-5\nL=1\nE=KOI8-R (Cyrillic)\nF=2\nD=0\nS=irc.rizon.net/+6697\n\n"
          // A bouncer: a server password without a method
          "N=Bouncer\nP=SECRET-bnc-6\nE=ISO-8859-15 (Western Europe)\nF=4\nD=0\nS=bnc.example.org/7000\n\n"
          // A client certificate
          "N=CertNet\nL=10\nF=6\nD=0\nS=cert.example.org\n\n"
          // Older HexChat: the NickServ password in B=
          "N=OldNet\nB=SECRET-old-7\nF=2\nD=0\nS=old.example.org\n\n"
          // Logs only
          "N=Logged:Net\nF=2\nD=0\nS=logged.example.org\n\n"
          // UnderNet's login, as HexChat writes it: a command with %p
          "N=UnderNet\nL=9\nF=2\nD=0\nS=us.undernet.org\nC=MSG x@channels.undernet.org login %u %p\n\n"
          // Not a network
          "N=Broken\nF=2\n\n");
    write(folder + QStringLiteral("/hexchat.conf"),
          "version = 2.16.2\nirc_nick1 = globalnick\nirc_nick2 = globalnick_\nirc_user_name = globaluser\n"
          "irc_real_name = Global Name\nirc_extra_hilight = adirc, release* urgent,adIRC\n"
          "irc_no_hilight = NickServ,ChanServ,InfoServ,N,Q\nirc_nick_hilight = boss\n"
          "text_font = Monospace 9\n");
    write(folder + QStringLiteral("/notify.conf"), "alice\nbob Libera.Chat,OFTC\n\n# not a nick\nALICE\n");
    write(folder + QStringLiteral("/commands.conf"),
          "NAME SLAP\nCMD me slaps %2 with a trout\nNAME SV\nCMD echo HexChat %v %m\nNAME WB\nCMD say welcome back, %2!\n");
    write(folder + QStringLiteral("/ignore.conf"),
          "mask = *!*@spam.example\ntype = 159\n\nmask = troll\ntype = 1\n\n"
          "mask = friend!*@*\ntype = 32\n\nmask = nothing!*@*\ntype = 64\n\n");
    write(folder + QStringLiteral("/logs/Logged_Net/#channel.log"), "**** BEGIN LOGGING AT Mon Jan  1 10:00:00 2024\n");
    write(folder + QStringLiteral("/logs/EmptyNet/.keep-dir/x"), "");
    m_config = HexChatConfig::read(folder);
    QVERIFY(m_config.found);
}

void TestHexChatConfig::networks()
{
    // Broken has no server
    QCOMPARE(m_config.networks.size(), 9);
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QVERIFY(libera);
    // D=1: the second server, TLS from its "+", with its port
    QCOMPARE(libera->host, QStringLiteral("irc.libera.chat"));
    QCOMPARE(libera->port, quint16(6697));
    QVERIFY(libera->tls);
    QCOMPARE(libera->hosts, QStringList({QStringLiteral("irc.eu.libera.chat"), QStringLiteral("irc.libera.chat")}));
    QCOMPARE(libera->nick, QStringLiteral("adrien"));
    QCOMPARE(libera->user, QStringLiteral("adrien_account"));
    QCOMPARE(libera->realName, QStringLiteral("Adrien L"));
    QVERIFY(libera->autoConnect);
    // Once each; the one with a key left out
    QCOMPARE(libera->channels, QStringList({QStringLiteral("#adirc"), QStringLiteral("#qt")}));
    QCOMPARE(libera->keyedChannelsLeftOut, QStringList{QStringLiteral("#keyed")});
    QCOMPARE(libera->commands, QStringList{QStringLiteral("/mode adrien +i")});
    QCOMPARE(libera->commandsLeftOut, 2);

    // TLS for all the servers of the network (F=4), on its default port
    const ClientConfig::Network *oftc = network(m_config, QStringLiteral("OFTC"));
    QVERIFY(oftc);
    QCOMPARE(oftc->host, QStringLiteral("irc.oftc.net"));
    QVERIFY(oftc->tls);
    QCOMPARE(oftc->port, quint16(6697));
    QVERIFY(!oftc->autoConnect);

    const ClientConfig::Network *efnet = network(m_config, QStringLiteral("EFnet"));
    QVERIFY(efnet);
    QVERIFY(!efnet->tls);
    QCOMPARE(efnet->port, quint16(6667));
    QCOMPARE(efnet->hosts.size(), 2);

    // "host/7000": that port, without TLS unless the network says so
    const ClientConfig::Network *bouncer = network(m_config, QStringLiteral("Bouncer"));
    QVERIFY(bouncer);
    QCOMPARE(bouncer->port, quint16(7000));
    QVERIFY(bouncer->tls);

    // E=: the charset before the space; UTF-8 when it is, or one adIRC
    // does not have (said)
    QVERIFY(libera->encoding.isEmpty());
    QVERIFY(libera->encodingLeftOut.isEmpty());
    QCOMPARE(efnet->encoding, QStringLiteral("Windows-1252"));
    QCOMPARE(bouncer->encoding, QStringLiteral("ISO-8859-15"));
    const ClientConfig::Network *rizon = network(m_config, QStringLiteral("Rizon"));
    QVERIFY(rizon);
    QVERIFY(rizon->encoding.isEmpty());
    QCOMPARE(rizon->encodingLeftOut, QStringLiteral("KOI8-R (Cyrillic)"));
    // The user commands, as personal commands; %v (the version) left out
    QCOMPARE(m_config.aliases.size(), 2);
    QCOMPARE(m_config.aliases.at(0).name, QStringLiteral("slap"));
    QCOMPARE(m_config.aliases.at(0).expansion, QStringLiteral("me slaps $1 with a trout"));
    QCOMPARE(m_config.aliases.at(1).expansion, QStringLiteral("say welcome back, $1!"));
    QCOMPARE(m_config.aliasesLeftOut, 1);
}

void TestHexChatConfig::login()
{
    using Login = ClientConfig::Login;
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->login, Login::Sasl);
    // The account is the user name, as HexChat signs in with it
    QCOMPARE(libera->saslUser, QStringLiteral("adrien_account"));
    // HexChat's SASL by default, without a password: nothing to sign in with
    QCOMPARE(network(m_config, QStringLiteral("OFTC"))->login, Login::None);
    QVERIFY(network(m_config, QStringLiteral("OFTC"))->saslUser.isEmpty());
    QCOMPARE(network(m_config, QStringLiteral("Rizon"))->login, Login::NickServ);
    QVERIFY(network(m_config, QStringLiteral("Rizon"))->saslUser.isEmpty());
    QCOMPARE(network(m_config, QStringLiteral("Bouncer"))->login, Login::ServerPassword);
    QCOMPARE(network(m_config, QStringLiteral("CertNet"))->login, Login::SaslExternal);
    QCOMPARE(network(m_config, QStringLiteral("OldNet"))->login, Login::NickServ);
    QCOMPARE(network(m_config, QStringLiteral("EFnet"))->login, Login::None);
    QCOMPARE(network(m_config, QStringLiteral("UnderNet"))->login, Login::None);
}

void TestHexChatConfig::used()
{
    QStringList used;
    for (const ClientConfig::Network &n : m_config.networks) {
        if (n.used)
            used << n.name;
    }
    // Not OFTC, as HexChat lists it, nor UnderNet with its login command
    // left out
    QCOMPARE(used, QStringList({QStringLiteral("Libera.Chat"), QStringLiteral("EFnet"), QStringLiteral("Rizon"),
                                QStringLiteral("Bouncer"), QStringLiteral("CertNet"), QStringLiteral("OldNet"),
                                QStringLiteral("Logged:Net")}));
}

void TestHexChatConfig::global()
{
    QCOMPARE(m_config.nick, QStringLiteral("globalnick"));
    QCOMPARE(m_config.user, QStringLiteral("globaluser"));
    QCOMPARE(m_config.realName, QStringLiteral("Global Name"));
    // F=2: the global ones
    const ClientConfig::Network *rizon = network(m_config, QStringLiteral("Rizon"));
    QCOMPARE(rizon->nick, QStringLiteral("globalnick"));
    QCOMPARE(rizon->user, QStringLiteral("globaluser"));
    QCOMPARE(rizon->realName, QStringLiteral("Global Name"));
    // Its own, and the global ones where it has none
    const ClientConfig::Network *efnet = network(m_config, QStringLiteral("EFnet"));
    QCOMPARE(efnet->nick, QStringLiteral("globalnick"));

    // HexChat's default real name is not one
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("hexchat.conf")), "irc_nick1 = someone\nirc_real_name = realname\n");
    const ClientConfig config = HexChatConfig::read(dir.path());
    QVERIFY(config.found);
    QCOMPARE(config.nick, QStringLiteral("someone"));
    QVERIFY(config.realName.isEmpty());
    QVERIFY(config.networks.isEmpty());
}

void TestHexChatConfig::friendsIgnoresHighlights()
{
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob")}));

    // All but the exception; IG_NOSAVE alone ignores nothing
    QCOMPARE(m_config.ignores, QStringList({QStringLiteral("*!*@spam.example"), QStringLiteral("troll!*@* private")}));
    QCOMPARE(m_config.ignoreExceptionsLeftOut, 1);
    for (const QString &line : m_config.ignores) {
        IgnoreList::Entry entry;
        QStringList unknown;
        QVERIFY(IgnoreList::parse(line, &entry, &unknown));
        QVERIFY(unknown.isEmpty());
    }

    QCOMPARE(m_config.highlightWords,
             QStringList({QStringLiteral("adirc"), QStringLiteral("release*"), QStringLiteral("urgent")}));
    QCOMPARE(m_config.highlightExceptions,
             QStringList({QStringLiteral("NickServ"), QStringLiteral("ChanServ"), QStringLiteral("InfoServ"),
                          QStringLiteral("N"), QStringLiteral("Q")}));
    QCOMPARE(m_config.alwaysHighlightLeftOut, QStringList{QStringLiteral("boss")});
}

void TestHexChatConfig::noPassword()
{
    const QString all = everything(m_config);
    QVERIFY(!all.isEmpty());
    QVERIFY2(!all.contains(QLatin1String("SECRET"), Qt::CaseInsensitive), qPrintable(all));
    QVERIFY(!all.contains(QLatin1String("%p")));
}

void TestHexChatConfig::commands_data()
{
    QTest::addColumn<QString>("command");
    QTest::addColumn<bool>("holdsPassword");
    QTest::newRow("identify") << "msg NickServ IDENTIFY hunter2" << true;
    QTest::newRow("slash identify") << "/msg nickserv identify account hunter2" << true;
    QTest::newRow("ns") << "/ns id hunter2" << true;
    QTest::newRow("nickserv command") << "nickserv identify hunter2" << true;
    QTest::newRow("pass") << "quote PASS hunter2" << true;
    QTest::newRow("oper") << "/oper admin hunter2" << true;
    QTest::newRow("q auth") << "msg Q@CServe.quakenet.org AUTH me hunter2" << true;
    QTest::newRow("x login") << "MSG x@channels.undernet.org login %u %p" << true;
    QTest::newRow("percent p") << "msg bot unlock %p" << true;
    QTest::newRow("ghost") << "msg NickServ GHOST me hunter2" << true;
    QTest::newRow("join with key") << "/join #secret hunter2" << true;
    QTest::newRow("j with key") << "j #secret hunter2" << true;
    QTest::newRow("mode") << "/mode me +i" << false;
    QTest::newRow("join") << "/join #adirc,#qt" << false;
    QTest::newRow("umode") << "umode +x" << false;
    QTest::newRow("away") << "/away back later" << false;
    QTest::newRow("message") << "msg ChanServ op #adirc" << false;
}

void TestHexChatConfig::commands()
{
    QFETCH(QString, command);
    QFETCH(bool, holdsPassword);
    QCOMPARE(ClientConfig::holdsPassword(command), holdsPassword);
}

void TestHexChatConfig::missing()
{
    QTemporaryDir empty;
    ClientConfig config = HexChatConfig::read(empty.path());
    QVERIFY(!config.found);
    QVERIFY(config.networks.isEmpty());
    config = HexChatConfig::read(QString());
    QVERIFY(!config.found);
    // ignore.conf and notify.conf alone are not HexChat's settings
    write(empty.filePath(QStringLiteral("notify.conf")), "alice\n");
    QVERIFY(!HexChatConfig::read(empty.path()).found);
}

QTEST_GUILESS_MAIN(TestHexChatConfig)
#include "tst_hexchatconfig.moc"
