// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcertificate.h"
#include "ircconnection.h"

#include <QRegularExpression>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QTest>

#include <algorithm>

namespace {

// A scripted IRC server on localhost: keeps the lines the client sends and
// sends whatever the test tells it to
class FakeServer : public QObject
{
public:
    // `certificate`: TLS with this certificate (a PEM file with its key)
    explicit FakeServer(const QString &certificate = {})
    {
        if (certificate.isEmpty()) {
            m_server = new QTcpServer(this);
        } else {
            const ClientCertificate own = ClientCertificate::load(certificate);
            auto *tls = new QSslServer(this);
            QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
            configuration.setLocalCertificate(own.certificate);
            configuration.setPrivateKey(own.key);
            // Asks for the client's certificate, as networks do, without checking it
            configuration.setPeerVerifyMode(QSslSocket::QueryPeer);
            tls->setSslConfiguration(configuration);
            connect(tls, &QSslServer::sslErrors, this, [](QSslSocket *socket, const QList<QSslError> &) {
                socket->ignoreSslErrors();
            });
            connect(tls, &QSslServer::startedEncryptionHandshake, this, [this] { ++handshakes; });
            m_server = tls;
        }
        connect(m_server, &QTcpServer::pendingConnectionAvailable, this, [this] {
            m_client = m_server->nextPendingConnection();
            if (auto *tls = qobject_cast<QSslSocket *>(m_client))
                clientFingerprint = IrcConnection::fingerprint(tls->peerCertificate());
            connect(m_client, &QTcpSocket::readyRead, this, &FakeServer::readLines);
            readLines(); // sent with the end of the handshake
        });
        m_server->listen(QHostAddress::LocalHost);
    }

    quint16 port() const { return m_server->serverPort(); }

    void send(const QByteArray &line)
    {
        m_client->write(line + "\r\n");
        m_client->flush();
    }

    qsizetype count(const char *line) const { return lines.count(QString::fromLatin1(line)); }
    bool sent(const char *line) const { return count(line) > 0; }

    QStringList nickLines() const
    {
        QStringList out;
        std::copy_if(lines.cbegin(), lines.cend(), std::back_inserter(out),
                     [](const QString &l) { return l.startsWith(QLatin1String("NICK ")); });
        return out;
    }

    // The line the client sent that starts so ("" if none)
    QString lineStarting(const char *start) const
    {
        for (const QString &line : lines) {
            if (line.startsWith(QLatin1String(start)))
                return line;
        }
        return {};
    }

    QStringList lines;
    int handshakes = 0;        // TLS
    QString clientFingerprint; // the certificate the client showed (TLS)

private:
    void readLines()
    {
        m_buffer += m_client->readAll();
        qsizetype end;
        while ((end = m_buffer.indexOf("\r\n")) >= 0) {
            lines << QString::fromUtf8(m_buffer.left(end));
            m_buffer.remove(0, end + 2);
        }
    }

    QTcpServer *m_server = nullptr;
    QTcpSocket *m_client = nullptr;
    QByteArray m_buffer;
};

ClientCertificate testCertificate(const char *name)
{
    return ClientCertificate::load(QStringLiteral(":/tls/") + QLatin1String(name));
}

QString fingerprintOf(const char *name)
{
    return IrcConnection::fingerprint(testCertificate(name).certificate);
}

} // namespace

class TestIrcConnection : public QObject
{
    Q_OBJECT

    FakeServer *server = nullptr;
    IrcConnection *conn = nullptr;
    QStringList shown;    // commands passed on to the session
    QStringList statuses; // status messages
    QList<QVariantList> presences; // presenceChanged: nicks, online, initial

    // Registered as adrien, with this ISUPPORT, to the end of the welcome
    void welcome(const QByteArray &isupport = {})
    {
        start();
        if (QTest::currentTestFailed())
            return;
        server->send(":srv 001 adrien :Welcome");
        if (!isupport.isEmpty())
            server->send(":srv 005 adrien " + isupport + " :are supported by this server");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
    }

    QStringList sentStarting(const char *start) const
    {
        QStringList out;
        std::copy_if(server->lines.cbegin(), server->lines.cend(), std::back_inserter(out),
                     [start](const QString &l) { return l.startsWith(QLatin1String(start)); });
        return out;
    }

    static QVariantList presence(const QStringList &nicks, bool online, bool initial)
    {
        return {nicks, online, initial};
    }

    void start()
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.user = QStringLiteral("u");
        s.realName = QStringLiteral("Real Name");
        s.autoReconnect = false;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("USER u 0 * :Real Name"));
        QVERIFY(server->sent("NICK adrien"));
    }

    // adrien is taken (by our ghost): registered as adrien_
    void registerWithFallback(const QByteArray &isupport)
    {
        start();
        if (QTest::currentTestFailed())
            return;
        server->send(":srv 433 * adrien :Nickname is already in use");
        QTRY_VERIFY(server->sent("NICK adrien_"));
        server->send(":srv 001 adrien_ :Welcome");
        server->send(":srv 005 adrien_ " + isupport + " :are supported by this server");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
        QCOMPARE(conn->nick(), QStringLiteral("adrien_"));
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));
    }

    // A client of a TLS server: its certificate is for irc.adirc.test, and
    // self-signed
    IrcConnection::Settings tlsSettings(quint16 port) const
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = port;
        s.tls = true;
        s.nick = QStringLiteral("adrien");
        s.user = QStringLiteral("u");
        s.realName = QStringLiteral("Real Name");
        s.autoReconnect = false;
        return s;
    }

    // Registration over TLS up to CAP LS, which the server answers so
    void startTls(FakeServer &tls, IrcConnection::Settings s, const QByteArray &capLs)
    {
        s.trustedCertificates = {fingerprintOf("server-a.pem")};
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(tls.sent("CAP LS 302"));
        tls.send(":srv CAP * LS :" + capLs);
    }

    bool hasStatus(const char *text) const
    {
        return std::any_of(statuses.cbegin(), statuses.cend(),
                           [text](const QString &s) { return s.contains(QLatin1String(text)); });
    }

private slots:
    void initTestCase()
    {
        // ADIRC_TLS_BACKEND=schannel: as adIRC on Windows when Qt finds no
        // OpenSSL (which a Git in the PATH brings)
        const QString backend = qEnvironmentVariable("ADIRC_TLS_BACKEND");
        if (!backend.isEmpty())
            QVERIFY(QSslSocket::setActiveBackend(backend));
        qInfo("TLS backend: %s", qPrintable(QSslSocket::activeBackend()));
    }

    void init()
    {
        server = new FakeServer;
        conn = new IrcConnection;
        shown.clear();
        statuses.clear();
        presences.clear();
        connect(conn, &IrcConnection::messageReceived, conn, [this](const IrcMessage &m) { shown << m.command; });
        connect(conn, &IrcConnection::statusMessage, conn, [this](const QString &text) { statuses << text; });
        connect(conn, &IrcConnection::presenceChanged, conn,
                [this](const QStringList &nicks, bool online, bool initial) {
                    presences << presence(nicks, online, initial);
                });
    }

    void cleanup()
    {
        delete conn;
        delete server;
    }

    void reclaimWhenGhostQuits()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        QVERIFY(hasStatus("adIRC will take adrien back"));

        server->send(":adrien!u@ghost QUIT :Ping timeout: 240 seconds");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        server->send(":adrien_!u@here NICK :adrien");
        QTRY_COMPARE(conn->nick(), QStringLiteral("adrien"));
        QVERIFY(conn->nickToReclaim().isEmpty());
        QCOMPARE(conn->wantedNick(), QStringLiteral("adrien"));
    }

    void reclaimWhenGhostChangesNick()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        server->send(":adrien!u@ghost NICK :someone");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
    }

    void reclaimWhenIsonSaysOffline()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        // First check once ISUPPORT is known
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("ISON adrien"), 5000);
        server->send(":srv 303 adrien_ :adrien");
        QTest::qWait(300);
        QCOMPARE(server->count("NICK adrien"), 1); // still online: no attempt

        // The next check is a minute away: the ghost quitting is seen at once
        server->send(":adrien!u@ghost QUIT :Ping timeout");
        QTRY_COMPARE(server->count("NICK adrien"), 2);

        // Taken again in the meantime: the refusal is not shown, we keep waiting
        server->send(":srv 433 adrien_ adrien :Nickname is already in use");
        QTest::qWait(300);
        QCOMPARE(conn->nick(), QStringLiteral("adrien_"));
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));
        QCOMPARE(shown.count(QStringLiteral("433")), 1); // the registration one only
        QVERIFY(!shown.contains(QStringLiteral("303")));
    }

    void isonOfflineTriggersAttempt()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("ISON adrien"), 5000);
        server->send(":srv 303 adrien_ :");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        QVERIFY(!shown.contains(QStringLiteral("303")));
    }

    void reclaimWithMonitor()
    {
        registerWithFallback("MONITOR=100 NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("MONITOR + adrien"), 5000);
        server->send(":srv 730 adrien_ :adrien!u@ghost");
        server->send(":srv 303 adrien_ :adrien");
        QTest::qWait(300);
        QCOMPARE(server->count("NICK adrien"), 1);

        server->send(":srv 731 adrien_ :adrien");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        server->send(":adrien_!u@here NICK :adrien");
        QTRY_COMPARE(conn->nick(), QStringLiteral("adrien"));
        QTRY_VERIFY(server->sent("MONITOR - adrien"));
        QVERIFY(!shown.contains(QStringLiteral("730")));
        QVERIFY(!shown.contains(QStringLiteral("731")));
        QVERIFY(!shown.contains(QStringLiteral("303")));
    }

    void watchWithMonitor()
    {
        conn->setWatchedNicks({QStringLiteral("alice"), QStringLiteral(" Bob "), QStringLiteral("#chan"),
                               QStringLiteral("*!*@host"), QStringLiteral("two nicks"), QStringLiteral("ALICE"),
                               QString()});
        QCOMPARE(conn->watchedNicks(), (QStringList{QStringLiteral("alice"), QStringLiteral("Bob")}));
        welcome("MONITOR=100");
        if (QTest::currentTestFailed())
            return;
        // At the end of the welcome, without waiting
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("MONITOR + alice,Bob"), 1000);
        QCOMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Unknown);

        server->send(":srv 730 adrien :alice!a@home.example");
        server->send(":srv 731 adrien :bob");
        QTRY_COMPARE(presences.size(), 2);
        QCOMPARE(presences.at(0), presence({QStringLiteral("alice")}, true, true));
        QCOMPARE(presences.at(1), presence({QStringLiteral("bob")}, false, true));
        QCOMPARE(conn->presence(QStringLiteral("ALICE")), IrcConnection::Online);
        QCOMPARE(conn->presence(QStringLiteral("Bob")), IrcConnection::Offline);

        // They come and go
        server->send(":srv 730 adrien :Bob!b@work.example");
        server->send(":srv 731 adrien :alice");
        server->send(":srv 731 adrien :alice"); // nothing new
        QTRY_COMPARE(presences.size(), 4);
        QCOMPARE(presences.at(2), presence({QStringLiteral("Bob")}, true, false));
        QCOMPARE(presences.at(3), presence({QStringLiteral("alice")}, false, false));
        QVERIFY(!shown.contains(QStringLiteral("730")));
        QVERIFY(!shown.contains(QStringLiteral("731")));
        QVERIFY(sentStarting("ISON").isEmpty()); // MONITOR tells

        // alice is no longer watched, carol is
        conn->setWatchedNicks({QStringLiteral("Bob"), QStringLiteral("carol")});
        QTRY_VERIFY(server->sent("MONITOR - alice"));
        QTRY_VERIFY(server->sent("MONITOR + carol"));
        QCOMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Unknown);
        server->send(":srv 730 adrien :carol!c@home.example");
        QTRY_COMPARE(presences.size(), 5);
        QCOMPARE(presences.at(4), presence({QStringLiteral("carol")}, true, true));

        // What the user follows himself is shown
        server->send(":srv 730 adrien :dave!d@home.example");
        QTRY_VERIFY(shown.contains(QStringLiteral("730")));
        QCOMPARE(presences.size(), 5);

        // Not connected: unknown
        conn->close();
        QCOMPARE(conn->presence(QStringLiteral("Bob")), IrcConnection::Unknown);
    }

    void watchWithIson()
    {
        conn->setWatchedNicks({QStringLiteral("alice"), QStringLiteral("bob")});
        start();
        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 422 adrien :MOTD File is missing");
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("ISON alice bob"), 1000);
        QVERIFY(sentStarting("MONITOR").isEmpty());
        server->send(":srv 303 adrien :Alice");
        QTRY_COMPARE(presences.size(), 2);
        QCOMPARE(presences.at(0), presence({QStringLiteral("Alice")}, true, true));
        QCOMPARE(presences.at(1), presence({QStringLiteral("bob")}, false, true));
        QVERIFY(!shown.contains(QStringLiteral("303")));

        // What they do in our channels tells at once
        server->send(":bob!b@home.example JOIN #adirc");
        QTRY_COMPARE(presences.size(), 3);
        QCOMPARE(presences.at(2), presence({QStringLiteral("bob")}, true, false));
        server->send(":Alice!a@home.example QUIT :Bye");
        QTRY_COMPARE(presences.size(), 4);
        QCOMPARE(presences.at(3), presence({QStringLiteral("Alice")}, false, false));
        server->send(":bob!b@home.example NICK :Bob"); // the same nick
        server->send(":bob!b@home.example NICK :bob_away");
        QTRY_COMPARE(presences.size(), 5);
        QCOMPARE(presences.at(4), presence({QStringLiteral("bob")}, false, false));
        server->send(":carol!c@home.example NICK :alice");
        QTRY_COMPARE(presences.size(), 6);
        QCOMPARE(presences.at(5), presence({QStringLiteral("alice")}, true, false));

        // Added while connected: asked at once
        conn->setWatchedNicks({QStringLiteral("alice"), QStringLiteral("bob"), QStringLiteral("dave")});
        QTRY_VERIFY(server->sent("ISON dave"));
        server->send(":srv 303 adrien :");
        QTRY_COMPARE(presences.size(), 7);
        QCOMPARE(presences.at(6), presence({QStringLiteral("dave")}, false, true));
    }

    void isonOfTheUser()
    {
        conn->setWatchedNicks({QStringLiteral("alice")});
        welcome();
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("ISON alice"), 1000);
        conn->sendRaw(QStringLiteral("ison zed"));
        QTRY_VERIFY(server->sent("ison zed"));
        server->send(":srv 303 adrien :alice");
        server->send(":srv 303 adrien :zed");
        QTRY_COMPARE(shown.count(QStringLiteral("303")), 1); // the user's
        QCOMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Online);

        // A reply to nothing we asked
        server->send(":srv 303 adrien :someone");
        QTRY_COMPARE(shown.count(QStringLiteral("303")), 2);
        QCOMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Online);
    }

    void monitorLimit()
    {
        conn->setWatchedNicks({QStringLiteral("alice"), QStringLiteral("bob"), QStringLiteral("carol")});
        welcome("MONITOR=2");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("MONITOR + alice,bob"), 1000);
        QTRY_VERIFY(server->sent("ISON carol"));
        // The server has less room than it said
        server->send(":srv 734 adrien 2 bob :Monitor list is full.");
        QTRY_VERIFY(server->sent("ISON bob"));
        QVERIFY(!shown.contains(QStringLiteral("734")));
        server->send(":srv 730 adrien :alice!a@home.example");
        server->send(":srv 303 adrien :carol");
        server->send(":srv 303 adrien :");
        QTRY_COMPARE(conn->presence(QStringLiteral("bob")), IrcConnection::Offline);
        QCOMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Online);
        QCOMPARE(conn->presence(QStringLiteral("carol")), IrcConnection::Online);
        QVERIFY(!shown.contains(QStringLiteral("303")));
    }

    void watchedNicksInLines()
    {
        QStringList many;
        for (int i = 0; i < 60; ++i)
            many << QStringLiteral("friend_number_%1").arg(i);
        conn->setWatchedNicks(many);
        welcome("MONITOR");
        if (QTest::currentTestFailed())
            return;
        QTRY_COMPARE_WITH_TIMEOUT(sentStarting("MONITOR + ").size(), 3, 1000);
        QStringList all;
        for (const QString &line : sentStarting("MONITOR + ")) {
            QVERIFY(line.toUtf8().size() < 510);
            all += line.mid(10).split(u',');
        }
        QCOMPARE(all, many);
    }

    void reclaimAndFriends()
    {
        conn->setWatchedNicks({QStringLiteral("alice")});
        registerWithFallback("MONITOR=100 NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY_WITH_TIMEOUT(server->sent("MONITOR + adrien"), 5000);
        QTRY_VERIFY(server->sent("MONITOR + alice"));
        QTRY_VERIFY(server->sent("ISON adrien"));
        server->send(":srv 303 adrien_ :adrien");
        server->send(":srv 731 adrien_ :alice");
        QTRY_COMPARE(conn->presence(QStringLiteral("alice")), IrcConnection::Offline);
        QCOMPARE(server->count("NICK adrien"), 1); // alice is not the nick to take back

        server->send(":srv 731 adrien_ :adrien");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        QCOMPARE(presences.size(), 1); // adrien is not a friend
        server->send(":adrien_!u@here NICK :adrien");
        QTRY_VERIFY(server->sent("MONITOR - adrien"));
        QVERIFY(!server->sent("MONITOR - alice")); // still followed
        QVERIFY(!shown.contains(QStringLiteral("303")));
        QVERIFY(!shown.contains(QStringLiteral("731")));
    }

    void chosenNickStopsReclaim()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        conn->changeNick(QStringLiteral("bob"));
        QTRY_VERIFY(server->sent("NICK bob"));
        server->send(":adrien_!u@here NICK :bob");
        QTRY_COMPARE(conn->nick(), QStringLiteral("bob"));
        QVERIFY(conn->nickToReclaim().isEmpty());
        QCOMPARE(conn->wantedNick(), QStringLiteral("bob"));
        QVERIFY(hasStatus("no longer takes adrien back"));

        server->send(":adrien!u@ghost QUIT :Ping timeout");
        QTest::qWait(800);
        QCOMPARE(server->count("NICK adrien"), 1);
    }

    void refusedChoiceKeepsReclaim()
    {
        registerWithFallback("NICKLEN=15");
        if (QTest::currentTestFailed())
            return;
        conn->changeNick(QStringLiteral("bob"));
        QTRY_VERIFY(server->sent("NICK bob"));
        server->send(":srv 433 adrien_ bob :Nickname is already in use");
        QTRY_COMPARE(shown.count(QStringLiteral("433")), 2); // shown: the user asked for it
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));
        QCOMPARE(conn->wantedNick(), QStringLiteral("adrien"));
    }

    void forcedRenameIsNotReclaimed()
    {
        start();
        if (QTest::currentTestFailed())
            return;
        server->send(":srv 001 adrien :Welcome");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
        QVERIFY(conn->nickToReclaim().isEmpty());

        // E.g. services renaming an unidentified user
        server->send(":adrien!u@here NICK :Guest4242");
        QTRY_COMPARE(conn->nick(), QStringLiteral("Guest4242"));
        QVERIFY(conn->nickToReclaim().isEmpty());
        QCOMPARE(conn->wantedNick(), QStringLiteral("adrien"));
    }

    void invalidNickIsNotReclaimed()
    {
        start();
        if (QTest::currentTestFailed())
            return;
        server->send(":srv 432 * adrien :Erroneous nickname");
        QTRY_VERIFY(server->sent("NICK adrien_"));
        server->send(":srv 001 adrien_ :Welcome");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
        QVERIFY(conn->nickToReclaim().isEmpty());
    }

    void fallbackNicksAreBounded()
    {
        start();
        if (QTest::currentTestFailed())
            return;
        QStringList tried;
        for (int i = 0; i <= 8; ++i) {
            QTRY_COMPARE(server->nickLines().size(), i + 1);
            const QString nick = server->nickLines().constLast().mid(5);
            tried << nick;
            server->send(":srv 433 * " + nick.toUtf8() + " :Nickname is already in use");
        }
        QCOMPARE(tried.at(0), QStringLiteral("adrien"));
        QCOMPARE(tried.at(1), QStringLiteral("adrien_"));
        QCOMPARE(tried.at(2), QStringLiteral("adrien__"));
        static const QRegularExpression shortNick(QStringLiteral("^adrie\\d{4}$"));
        for (qsizetype i = 3; i < tried.size(); ++i)
            QVERIFY2(shortNick.match(tried.at(i)).hasMatch(), qPrintable(tried.at(i)));
        QTRY_VERIFY(hasStatus("No free nickname found"));
        QTest::qWait(1000);
        QCOMPARE(server->nickLines().size(), 9);
    }

    void clientCertificates()
    {
        // RSA, as OpenSSL 3 writes it (PKCS#8), and older ones (PKCS#1)
        for (const char *name : {"client.pem", "client-pkcs1.pem"}) {
            const ClientCertificate c = testCertificate(name);
            QVERIFY2(c.isUsable(), qPrintable(c.error));
            QCOMPARE(c.key.algorithm(), QSsl::Rsa);
            QCOMPARE(c.certificate.subjectInfo(QSslCertificate::CommonName).value(0), QStringLiteral("tester"));
        }
        // EC: only OpenSSL passes such keys on
        for (const char *name : {"client-ec.pem", "client-ec-sec1.pem"}) {
            const ClientCertificate c = testCertificate(name);
            if (QSslSocket::activeBackend() == QLatin1String("openssl")) {
                QVERIFY2(c.isUsable(), qPrintable(c.error));
                QCOMPARE(c.key.algorithm(), QSsl::Ec);
            } else {
                QVERIFY2(c.error.contains(QLatin1String("RSA")), qPrintable(c.error));
            }
        }
        QVERIFY(testCertificate("client-locked.pem").error.contains(QLatin1String("passphrase")));
        QVERIFY(testCertificate("client-nokey.pem").error.contains(QLatin1String("no private key")));
        QVERIFY(testCertificate("missing.pem").error.contains(QLatin1String("cannot be read")));
        QTemporaryFile other;
        QVERIFY(other.open());
        other.write("not a certificate\n");
        other.close();
        QVERIFY(ClientCertificate::load(other.fileName()).error.contains(QLatin1String("no certificate")));
    }

    void untrustedCertificateIsRejected()
    {
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.autoReconnect = true; // and yet not tried again
        conn->setSettings(s);
        QStringList rejected;
        qsizetype errors = 0;
        connect(conn, &IrcConnection::certificateRejected, conn,
                [&](const QSslCertificate &certificate, const QList<QSslError> &list) {
                    rejected << IrcConnection::fingerprint(certificate);
                    errors = list.size();
                });
        conn->open();
        QTRY_COMPARE(rejected.size(), 1);
        QCOMPARE(rejected.at(0), fingerprintOf("server-a.pem"));
        QVERIFY(errors > 0);
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);
        QTest::qWait(3500); // past the first delay before reconnecting
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(tls.handshakes, 1);
        QVERIFY(!hasStatus("Reconnecting"));
        QVERIFY(tls.lines.isEmpty());

        // Asked again: refused again, and said again
        conn->open();
        QTRY_COMPARE(rejected.size(), 2);
    }

    void trustedCertificateConnects()
    {
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.trustedCertificates = {fingerprintOf("server-a.pem").toUpper()};
        conn->setSettings(s);
        bool rejected = false;
        connect(conn, &IrcConnection::certificateRejected, conn, [&rejected] { rejected = true; });
        conn->open();
        QTRY_VERIFY(tls.sent("USER u 0 * :Real Name"));
        QCOMPARE(conn->state(), IrcConnection::Registering);
        QVERIFY(!rejected);
        QVERIFY(tls.clientFingerprint.isEmpty() || tls.clientFingerprint == IrcConnection::fingerprint(QSslCertificate()));
    }

    void changedCertificateIsRejected()
    {
        // Another certificate than the one trusted: perhaps renewed,
        // perhaps someone in between
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.trustedCertificates = {fingerprintOf("server-b.pem")};
        conn->setSettings(s);
        int rejected = 0;
        connect(conn, &IrcConnection::certificateRejected, conn, [&rejected] { ++rejected; });
        conn->open();
        QTRY_COMPARE(rejected, 1);
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);
        QVERIFY(tls.lines.isEmpty());
    }

    void saslExternal()
    {
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.clientCertificate = QStringLiteral(":/tls/client.pem");
        startTls(tls, s, "sasl=PLAIN,EXTERNAL server-time");
        if (QTest::currentTestFailed())
            return;
        // The server knows us by our certificate (OpenSSL asks for it as a
        // server: Schannel does not)
        if (QSslSocket::activeBackend() == QLatin1String("openssl"))
            QCOMPARE(tls.clientFingerprint, fingerprintOf("client.pem"));
        QTRY_VERIFY(tls.lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        tls.send(":srv CAP * ACK :sasl server-time");
        QTRY_VERIFY(tls.sent("AUTHENTICATE EXTERNAL"));
        tls.send("AUTHENTICATE +");
        QTRY_VERIFY(tls.sent("AUTHENTICATE +"));
        tls.send(":srv 900 adrien adrien!u@host tester :You are now logged in as tester");
        tls.send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(tls.sent("CAP END"));
        QVERIFY(!tls.sent("AUTHENTICATE PLAIN"));
    }

    void saslFallsBackToPassword()
    {
        // The certificate is not known to the account: the password then
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.clientCertificate = QStringLiteral(":/tls/client.pem");
        s.saslUser = QStringLiteral("adrien");
        s.saslPassword = QStringLiteral("secret");
        startTls(tls, s, "sasl");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(tls.lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        tls.send(":srv CAP * ACK :sasl");
        QTRY_VERIFY(tls.sent("AUTHENTICATE EXTERNAL"));
        tls.send("AUTHENTICATE +");
        QTRY_VERIFY(tls.sent("AUTHENTICATE +"));
        tls.send(":srv 904 adrien :SASL authentication failed");
        QTRY_VERIFY(tls.sent("AUTHENTICATE PLAIN"));
        QVERIFY(hasStatus("SASL EXTERNAL failed"));
        tls.send("AUTHENTICATE +");
        const QByteArray plain = QByteArray("adrien\0adrien\0secret", 20).toBase64();
        QTRY_VERIFY(tls.sent(("AUTHENTICATE " + plain).constData()));
        tls.send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(tls.sent("CAP END"));
    }

    void saslMechanismsOfTheServer()
    {
        // It lists PLAIN only: the certificate is not tried
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.clientCertificate = QStringLiteral(":/tls/client.pem");
        s.saslUser = QStringLiteral("adrien");
        s.saslPassword = QStringLiteral("secret");
        startTls(tls, s, "sasl=PLAIN");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(tls.lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        tls.send(":srv CAP * ACK :sasl");
        QTRY_VERIFY(tls.sent("AUTHENTICATE PLAIN"));
        QVERIFY(!tls.sent("AUTHENTICATE EXTERNAL"));
    }

    void saslMechanismsListedOnFailure()
    {
        // No list in CAP LS; after the failure, 908 says EXTERNAL only: the
        // password is not tried
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.clientCertificate = QStringLiteral(":/tls/client.pem");
        s.saslUser = QStringLiteral("adrien");
        s.saslPassword = QStringLiteral("secret");
        startTls(tls, s, "sasl");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(tls.lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        tls.send(":srv CAP * ACK :sasl");
        QTRY_VERIFY(tls.sent("AUTHENTICATE EXTERNAL"));
        tls.send(":srv 908 adrien EXTERNAL :are available SASL mechanisms");
        tls.send(":srv 904 adrien :SASL authentication failed");
        QTRY_VERIFY(tls.sent("CAP END"));
        QVERIFY(!tls.sent("AUTHENTICATE PLAIN"));
        QVERIFY(hasStatus("SASL authentication failed"));
    }

    void saslWithoutPassword()
    {
        // Without TLS, no certificate is shown: a server that only has
        // EXTERNAL cannot sign us in, which the user is told
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.saslUser = QStringLiteral("adrien");
        s.saslPassword = QStringLiteral("secret");
        s.clientCertificate = QStringLiteral(":/tls/client.pem");
        s.autoReconnect = false;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :sasl=EXTERNAL");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(server->lineStarting("CAP REQ").isEmpty());
        QVERIFY(hasStatus("does not offer SASL with a password"));
    }

    void saslAccountWithoutPassword()
    {
        // Its password not entered yet: not tried, and the user is told
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.saslUser = QStringLiteral("adrien");
        s.autoReconnect = false;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :sasl multi-prefix");
        QTRY_VERIFY(server->lineStarting("CAP REQ").contains(QLatin1String("multi-prefix")));
        QVERIFY(!server->lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        QVERIFY(hasStatus("has no password"));
        QVERIFY(!hasStatus("does not offer SASL"));
        server->send(":srv CAP * ACK :multi-prefix");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(!server->sent("AUTHENTICATE PLAIN"));
    }

    // The history kept by the server (soju, Ergo), or ZNC's playback module
    // where there is none: never both
    void historyCaps_data()
    {
        QTest::addColumn<QString>("offered");
        QTest::addColumn<QString>("wanted");
        QTest::addColumn<QString>("unwanted");
        QTest::newRow("soju") << "batch server-time draft/chathistory znc.in/playback" << "draft/chathistory"
                              << "znc.in/playback";
        QTest::newRow("ratified") << "batch server-time chathistory" << "chathistory" << "znc.in/playback";
        QTest::newRow("znc") << "batch server-time znc.in/playback" << "znc.in/playback" << "chathistory";
    }

    void historyCaps()
    {
        QFETCH(QString, offered);
        QFETCH(QString, wanted);
        QFETCH(QString, unwanted);
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.autoReconnect = false;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :" + offered.toUtf8());
        QTRY_VERIFY(!server->lineStarting("CAP REQ").isEmpty());
        const QStringList asked = server->lineStarting("CAP REQ").section(u':', 1).split(u' ', Qt::SkipEmptyParts);
        QVERIFY2(asked.contains(wanted), qPrintable(asked.join(u' ')));
        QVERIFY2(asked.contains(QStringLiteral("batch")), qPrintable(asked.join(u' ')));
        QVERIFY2(!asked.contains(unwanted), qPrintable(asked.join(u' ')));
    }

    void unusableClientCertificate()
    {
        // Not without it: the network would not know us
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(tls.port());
        s.clientCertificate = QStringLiteral(":/tls/client-locked.pem");
        s.autoReconnect = true;
        conn->setSettings(s);
        conn->open();
        QVERIFY(hasStatus("Not connecting: the client certificate"));
        QVERIFY(hasStatus("passphrase"));
        QCOMPARE(conn->state(), IrcConnection::Disconnected);
        QTest::qWait(200);
        QCOMPARE(tls.handshakes, 0);
    }
};

QTEST_GUILESS_MAIN(TestIrcConnection)
#include "tst_ircconnection.moc"
