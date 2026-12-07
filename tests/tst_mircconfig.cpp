// SPDX-License-Identifier: GPL-3.0-or-later
// mIRC's settings as adIRC takes them over, never with a password
#include "clientconfig.h"
#include "mircconfig.h"

#include <QDir>
#include <QFile>
#include <QStringEncoder>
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
    out << c.friends << c.ignores << c.highlightWords << c.highlightExceptions << c.highlightsLeftOut;
    for (const ClientConfig::Network &n : c.networks) {
        out << n.name << n.host << n.nick << n.user << n.realName << n.saslUser;
        out << n.hosts << n.channels << n.keyedChannelsLeftOut << n.commands;
    }
    return out.join(u'\n');
}

} // namespace

class TestMircConfig : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void networks();
    void current();
    void names();
    void favorites();
    void perform();
    void used();
    void friendsHighlights();
    void noPassword();
    void scripts_data();
    void scripts();
    void otherFiles();
    void encodings();
    void clients();
    void missing();

private:
    QTemporaryDir m_dir;
    ClientConfig m_config;
};

void TestMircConfig::initTestCase()
{
    QVERIFY(m_dir.isValid());
    const QString folder = m_dir.path();
    // As mIRC 7 writes it, its BOM included
    write(folder + QStringLiteral("/mirc.ini"),
          "\xEF\xBB\xBF[chanfolder]\r\n"
          "n0=#AllNiteCafe\r\n"
          "n1=#chatterz,\"Fun chat for all =)\"\r\n"
          "n2=#adirc,\"adIRC, the client\",,Libera.Chat,1\r\n"
          "n3=#keyed,\"With its key\",SECRET-key-1,Libera.Chat,1\r\n"
          "n4=#everywhere,\"On every network\",,,1\r\n"
          "n5=#two,,,\"Libera.Chat,UnderNet\",1\r\n"
          "n6=#notjoined,,,Libera.Chat,0\r\n"
          "n7=#ADIRC,,,libera.chat,1\r\n"
          "n8=notachannel,,,Libera.Chat,1\r\n"
          "n9=#elsewhere,,,NoSuchNet,1\r\n"
          "[text]\r\nignore=*.exe,*.com\r\n"
          "[mirc]\r\n"
          "user=Adrien L\r\n"
          "email=adrien@example.org\r\n"
          "nick=adrien\r\n"
          "anick=adrien_\r\n"
          "host=Libera.Chat: Random serverSERVER:irc.eu.libera.chat:+6697GROUP:Libera.Chat\r\n"
          "[ident]\r\nactive=yes\r\nuserid=adr\r\nsystem=UNIX\r\nport=113\r\n"
          "[files]\r\nservers=servers.ini\r\naddrbk=addrbk.ini\r\n"
          "[notify]\r\n"
          "n0=alice\r\n"
          "n1=bobNOTE:a friendWAVE:sounds\\notify.wav\r\n"
          "n2=ALICE\r\n"
          "n3=CAROLNET:Libera.Chat\r\n"
          "[highlight]\r\n"
          "n0=5,0,1,0,sounds\\Alert.wav,,\"adirc, release*\",0\r\n"
          "n1=5,0,0,0,\"\",\"\",\"$me\",0,0,0,3\r\n"
          "n2=5,0,2,0,\"\",\"\",\"~((.*destiny.*)|(.*steven.*))\",0,1,0,3\r\n"
          "n3=8,0,0,0,\"\",\"\",\"$anick, urgent, ADIRC\",0,0,0,3\r\n");
    // mIRC's list, a network of the user's with a password, and older forms
    write(folder + QStringLiteral("/servers.ini"),
          "[networks]\r\nn0=DALnet\r\nn1=EFnet\r\n"
          "[servers]\r\n"
          "n0=Random serverSERVER:irc.dal.net:+6697GROUP:DALnet\r\n"
          "n1=Random serverSERVER:irc.efnet.org:6667GROUP:EFnet\r\n"
          "n2=Random serverSERVER:irc.ircnet.com:6667:GROUP:IRCnet\r\n"
          "n3=Libera.Chat: Random serverSERVER:irc.libera.chat:+6697GROUP:Libera.Chat\r\n"
          "n4=Libera.Chat: EU serverSERVER:irc.eu.libera.chat:6667,+6697GROUP:Libera.Chat\r\n"
          "n5=UnderNet: US serverSERVER:us.undernet.org:6660-6669,7000GROUP:UnderNet\r\n"
          "n6=My bouncerSERVER:bnc.example.org:+7000:SECRET-encoded-2GROUP:Bouncer\r\n"
          "n7=SoloSERVER:solo.example.org:7000\r\n"
          "n8=Broken-PipeSERVER:irc.broken-pipe.net:6667-6669,+7000GROUP:Broken-Pipe\r\n"
          "n9=STARTTLSSERVER:tls.example.org:*6697GROUP:StartNet\r\n"
          "n10=A line without a server\r\n");
    write(folder + QStringLiteral("/perform.ini"),
          "[perform]\r\n"
          "n0=All Networks,/mode $me +i\r\n"
          "n1=Libera.Chat,/msg NickServ IDENTIFY SECRET-ns-3\r\n"
          "n2=UnderNet,/msg x@channels.undernet.org login me SECRET-x-4\r\n"
          "n3=UnderNet,//mode $me +x\r\n"
          "n4=Libera.Chat,/join #from-perform\r\n"
          "n5=libera.chat,/echo -a connected to $network\r\n"
          "n6=NoSuchNet,/join #nowhere\r\n"
          "n7=Libera.Chat,/set %connected 1\r\n");
    m_config = MircConfig::read(folder);
    QVERIFY(m_config.found);
    QCOMPARE(m_config.client, QStringLiteral("mirc"));
}

void TestMircConfig::networks()
{
    QStringList names;
    for (const ClientConfig::Network &n : m_config.networks)
        names << n.name;
    // In the list's order, a network once with all its servers; the server
    // without a group, by its description
    QCOMPARE(names, QStringList({QStringLiteral("DALnet"), QStringLiteral("EFnet"), QStringLiteral("IRCnet"),
                                 QStringLiteral("Libera.Chat"), QStringLiteral("UnderNet"), QStringLiteral("Bouncer"),
                                 QStringLiteral("Solo"), QStringLiteral("Broken-Pipe"), QStringLiteral("StartNet")}));

    // "+6697": TLS
    const ClientConfig::Network *dalnet = network(m_config, QStringLiteral("DALnet"));
    QCOMPARE(dalnet->host, QStringLiteral("irc.dal.net"));
    QCOMPARE(dalnet->port, quint16(6697));
    QVERIFY(dalnet->tls);
    // An empty password field: no password
    const ClientConfig::Network *ircnet = network(m_config, QStringLiteral("IRCnet"));
    QCOMPARE(ircnet->port, quint16(6667));
    QVERIFY(!ircnet->tls);
    QCOMPARE(ircnet->login, ClientConfig::Login::None);
    // A range and a list: their first port
    const ClientConfig::Network *undernet = network(m_config, QStringLiteral("UnderNet"));
    QCOMPARE(undernet->port, quint16(6660));
    QVERIFY(!undernet->tls);
    // Plain ports and a TLS one: the TLS one
    const ClientConfig::Network *pipe = network(m_config, QStringLiteral("Broken-Pipe"));
    QCOMPARE(pipe->port, quint16(7000));
    QVERIFY(pipe->tls);
    // STARTTLS, which secures a plain connection: that port, as mIRC opens it
    const ClientConfig::Network *startNet = network(m_config, QStringLiteral("StartNet"));
    QCOMPARE(startNet->port, quint16(6697));
    QVERIFY(!startNet->tls);
    const ClientConfig::Network *solo = network(m_config, QStringLiteral("Solo"));
    QCOMPARE(solo->host, QStringLiteral("solo.example.org"));
    QCOMPARE(solo->port, quint16(7000));

    // The password of the bouncer: only that there is one
    const ClientConfig::Network *bouncer = network(m_config, QStringLiteral("Bouncer"));
    QCOMPARE(bouncer->login, ClientConfig::Login::Password);
    QCOMPARE(bouncer->port, quint16(7000));
    QVERIFY(bouncer->tls);
    QVERIFY(bouncer->saslUser.isEmpty());
    QVERIFY(!bouncer->autoConnect);
}

void TestMircConfig::current()
{
    // The server mIRC last connected to, rather than the first of its network
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->host, QStringLiteral("irc.eu.libera.chat"));
    QCOMPARE(libera->port, quint16(6697));
    QVERIFY(libera->tls);
    QCOMPARE(libera->hosts, QStringList({QStringLiteral("irc.libera.chat"), QStringLiteral("irc.eu.libera.chat")}));

    // Not in the list (an older mirc.ini, without a group): a network of
    // its own
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("mirc.ini")),
          "[mirc]\nnick=K|ck\nhost=zildjan.mine.nuSERVER:zildjan.mine.nu:7000\n");
    const ClientConfig config = MircConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    QCOMPARE(config.networks.first().name, QStringLiteral("zildjan.mine.nu"));
    QCOMPARE(config.networks.first().port, quint16(7000));
    QVERIFY(config.networks.first().used);
    QCOMPARE(config.networks.first().nick, QStringLiteral("K|ck"));
}

void TestMircConfig::names()
{
    QCOMPARE(m_config.nick, QStringLiteral("adrien"));
    QCOMPARE(m_config.realName, QStringLiteral("Adrien L"));
    // identd's user name, as it is on
    QCOMPARE(m_config.user, QStringLiteral("adr"));
    for (const ClientConfig::Network &n : m_config.networks) {
        QCOMPARE(n.nick, QStringLiteral("adrien"));
        QCOMPARE(n.user, QStringLiteral("adr"));
        QCOMPARE(n.realName, QStringLiteral("Adrien L"));
    }

    // identd off: the email address's
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("mirc.ini")),
          "[mirc]\nuser=Team BC\nemail=bc@email.com\nnick=newnick1\n[ident]\nactive=no\nuserid=TpA\n");
    const ClientConfig config = MircConfig::read(dir.path());
    QCOMPARE(config.user, QStringLiteral("bc"));
    QCOMPARE(config.realName, QStringLiteral("Team BC"));
    QVERIFY(config.networks.isEmpty());
}

void TestMircConfig::favorites()
{
    // Those to join on connect: on their network, or on every one; the one
    // with a key left out; once each
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->channels,
             QStringList({QStringLiteral("#adirc"), QStringLiteral("#everywhere"), QStringLiteral("#two")}));
    QCOMPARE(libera->keyedChannelsLeftOut, QStringList{QStringLiteral("#keyed")});
    const ClientConfig::Network *undernet = network(m_config, QStringLiteral("UnderNet"));
    QCOMPARE(undernet->channels, QStringList({QStringLiteral("#everywhere"), QStringLiteral("#two")}));
    QVERIFY(undernet->keyedChannelsLeftOut.isEmpty());
    QCOMPARE(network(m_config, QStringLiteral("EFnet"))->channels, QStringList{QStringLiteral("#everywhere")});
}

void TestMircConfig::perform()
{
    // Every network's first, then its own; "//" as "/"; $me kept, adIRC
    // knows it
    const ClientConfig::Network *libera = network(m_config, QStringLiteral("Libera.Chat"));
    QCOMPARE(libera->commands, QStringList({QStringLiteral("/mode $me +i"), QStringLiteral("/join #from-perform")}));
    QCOMPARE(libera->commandsLeftOut, 1);
    // $network and %connected: mIRC's
    QCOMPARE(libera->scriptedCommandsLeftOut, 2);
    const ClientConfig::Network *undernet = network(m_config, QStringLiteral("UnderNet"));
    QCOMPARE(undernet->commands, QStringList({QStringLiteral("/mode $me +i"), QStringLiteral("/mode $me +x")}));
    QCOMPARE(undernet->commandsLeftOut, 1);
    QCOMPARE(undernet->scriptedCommandsLeftOut, 0);
    const ClientConfig::Network *efnet = network(m_config, QStringLiteral("EFnet"));
    QCOMPARE(efnet->commands, QStringList{QStringLiteral("/mode $me +i")});
    QCOMPARE(efnet->commandsLeftOut, 0);
}

void TestMircConfig::used()
{
    QStringList used;
    for (const ClientConfig::Network &n : m_config.networks) {
        if (n.used)
            used << n.name;
    }
    // Where mIRC last connected, a password, Perform or favorites of its
    // own; not those of mIRC's list, nor what is for every network
    QCOMPARE(used, QStringList({QStringLiteral("Libera.Chat"), QStringLiteral("UnderNet"), QStringLiteral("Bouncer")}));
}

void TestMircConfig::friendsHighlights()
{
    // The notify list, its notes and sounds aside
    QCOMPARE(m_config.friends, QStringList({QStringLiteral("alice"), QStringLiteral("bob")}));
    // The words; $me, the nick, highlights anyway; a regular expression and
    // an identifier left out
    QCOMPARE(m_config.highlightWords,
             QStringList({QStringLiteral("adirc"), QStringLiteral("release*"), QStringLiteral("urgent")}));
    QCOMPARE(m_config.highlightsLeftOut,
             QStringList({QStringLiteral("~((.*destiny.*)|(.*steven.*))"), QStringLiteral("$anick")}));
    QVERIFY(m_config.highlightExceptions.isEmpty());
    QVERIFY(m_config.ignores.isEmpty());
}

void TestMircConfig::noPassword()
{
    const QString all = everything(m_config);
    QVERIFY(!all.isEmpty());
    QVERIFY2(!all.contains(QLatin1String("SECRET"), Qt::CaseInsensitive), qPrintable(all));
}

void TestMircConfig::scripts_data()
{
    QTest::addColumn<QString>("command");
    QTest::addColumn<bool>("usesScript");
    QTest::newRow("me") << "/mode $me +x" << false;
    QTest::newRow("ME") << "mode $ME +i" << false;
    QTest::newRow("plain") << "/join #adirc" << false;
    QTest::newRow("percent") << "/msg ChanServ op #adirc 100 %" << false;
    QTest::newRow("dollar amount") << "/away back in $5" << false;
    QTest::newRow("identifier") << "/echo -a $network" << true;
    QTest::newRow("me and more") << "/msg $chan hi from $me" << true;
    QTest::newRow("meow") << "/nick $meow" << true;
    QTest::newRow("variable") << "/set %away 1" << true;
}

void TestMircConfig::scripts()
{
    QFETCH(QString, command);
    QFETCH(bool, usesScript);
    QCOMPARE(ClientConfig::usesScript(command), usesScript);
}

void TestMircConfig::otherFiles()
{
    // The server list where mirc.ini's [files] says; the favorites of
    // channels.ini (mIRC 7.69) rather than [chanfolder]; Perform of an older
    // mirc.ini
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("mirc.ini")),
          "[files]\nservers=script\\servers.ini\n[chanfolder]\nn0=#old,,,,1\n"
          "[perform]\nn0=All Networks,/umode +x\n");
    write(dir.filePath(QStringLiteral("script/servers.ini")),
          "[servers]\nn0=Random serverSERVER:irc.oftc.net:+6697GROUP:OFTC\n");
    write(dir.filePath(QStringLiteral("channels.ini")), "[channels]\nn0=#new,\"From channels.ini\",,OFTC,1\n");
    const ClientConfig config = MircConfig::read(dir.path());
    QCOMPARE(config.networks.size(), 1);
    const ClientConfig::Network &oftc = config.networks.first();
    QCOMPARE(oftc.name, QStringLiteral("OFTC"));
    QCOMPARE(oftc.channels, QStringList{QStringLiteral("#new")});
    QCOMPARE(oftc.commands, QStringList{QStringLiteral("/umode +x")});
    QVERIFY(oftc.used);
}

void TestMircConfig::encodings()
{
    // UTF-8 with its BOM (mIRC 7)
    QCOMPARE(m_config.networks.first().name, QStringLiteral("DALnet"));
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("mirc.ini")), "\xEF\xBB\xBF[mirc]\nuser=Andr\xC3\xA9\nnick=andre\n");
    QCOMPARE(MircConfig::read(dir.path()).realName, QStringLiteral("André"));
    // UTF-8 without it
    write(dir.filePath(QStringLiteral("mirc.ini")), "[mirc]\nuser=Andr\xC3\xA9\n");
    QCOMPARE(MircConfig::read(dir.path()).realName, QStringLiteral("André"));
    // An older version's 8-bit text: one character for the byte, from the
    // system's code page
    write(dir.filePath(QStringLiteral("mirc.ini")), "[mirc]\nuser=Andr\xE9\n");
    const QString name = MircConfig::read(dir.path()).realName;
    QCOMPARE(name.size(), 5);
    QVERIFY(name.startsWith(QLatin1String("Andr")));
    QVERIFY(name.at(4) != QChar(QChar::ReplacementCharacter));
    // UTF-16 with its BOM
    QStringEncoder toUtf16(QStringEncoder::Utf16LE);
    const QByteArray utf16 = QByteArray("\xFF\xFE") + QByteArray(toUtf16(QStringLiteral("[mirc]\nnick=wide\n")));
    write(dir.filePath(QStringLiteral("mirc.ini")), utf16);
    QCOMPARE(MircConfig::read(dir.path()).nick, QStringLiteral("wide"));
}

void TestMircConfig::clients()
{
    QStringList ids;
    for (const ClientConfig::Client &c : ClientConfig::clients())
        ids << c.id;
    QCOMPARE(ids, QStringList({QStringLiteral("hexchat"), QStringLiteral("mirc"), QStringLiteral("kvirc"),
                                QStringLiteral("irssi"), QStringLiteral("weechat"), QStringLiteral("konversation"),
                                QStringLiteral("xchat")}));
    QCOMPARE(ClientConfig::clientName(QStringLiteral("mirc")), QStringLiteral("mIRC"));
    // What their own identifiers look like, for the clients whose commands
    // on connect may be left out for them
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("mirc")), QStringLiteral("$nick, %name"));
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("kvirc")), QStringLiteral("$chan.name, %name"));
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("irssi")), QStringLiteral("$C, $tag, /window"));
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("weechat")), QStringLiteral("$channel, ${…}, /buffer"));
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("konversation")), QStringLiteral("%B, /amsg, /exec"));
    QCOMPARE(ClientConfig::clientScripts(QStringLiteral("xchat")), QStringLiteral("%c, /allchan, /timer"));
    QVERIFY(ClientConfig::clientScripts(QStringLiteral("nothing")).isEmpty());
    // Read through the list of clients, the same
    const ClientConfig config = ClientConfig::read(QStringLiteral("mirc"), m_dir.path());
    QCOMPARE(config.client, QStringLiteral("mirc"));
    QCOMPARE(config.networks.size(), m_config.networks.size());
    QVERIFY(!ClientConfig::read(QStringLiteral("nothing"), m_dir.path()).found);
}

void TestMircConfig::missing()
{
    QTemporaryDir empty;
    ClientConfig config = MircConfig::read(empty.path());
    QVERIFY(!config.found);
    QVERIFY(config.networks.isEmpty());
    config = MircConfig::read(QString());
    QVERIFY(!config.found);
    // A server list alone is not mIRC's settings
    write(empty.filePath(QStringLiteral("servers.ini")), "[servers]\nn0=xSERVER:irc.example.org:6667GROUP:X\n");
    QVERIFY(!MircConfig::read(empty.path()).found);
}

QTEST_GUILESS_MAIN(TestMircConfig)
#include "tst_mircconfig.moc"
