// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcertificate.h"
#include "fakeserver.h"
#include "ircconnection.h"
#include "scram.h"

#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QSignalSpy>
#include <QTest>
#include <QtEndian>

#include <algorithm>

namespace {

ClientCertificate testCertificate(const char *name)
{
    return ClientCertificate::load(QStringLiteral(":/tls/") + QLatin1String(name));
}

QString fingerprintOf(const char *name)
{
    return IrcConnection::fingerprint(testCertificate(name).certificate);
}

// A proxy on localhost, SOCKS5 (RFC 1928, with the account of RFC 1929) or
// HTTP (CONNECT, with Basic): takes its client to the given server whatever
// it asks for, and keeps what it was asked
class FakeProxy : public QObject
{
public:
    enum Kind { Socks5, Http };

    // An account to ask for, unless empty
    FakeProxy(Kind kind, quint16 serverPort, const QByteArray &user = {}, const QByteArray &password = {})
        : m_kind(kind)
        , m_serverPort(serverPort)
        , m_user(user)
        , m_password(password)
    {
        connect(&m_listener, &QTcpServer::pendingConnectionAvailable, this, [this] {
            // One client at a time: the last one
            m_client = m_listener.nextPendingConnection();
            m_buffer.clear();
            m_stage = m_kind == Socks5 ? Greeting : Request;
            ++connections;
            connect(m_client, &QTcpSocket::readyRead, this, [this, client = m_client] {
                if (client == m_client)
                    read();
            });
        });
        m_listener.listen(QHostAddress::LocalHost);
    }

    quint16 port() const { return m_listener.serverPort(); }

    int connections = 0;
    QByteArray host;     // the server asked for: a name, or an address
    quint16 hostPort = 0;
    QByteArray user;     // the account given
    QByteArray password;
    QList<QByteArray> requests; // HTTP: each request, with its headers

private:
    enum Stage { Greeting, Account, Request, Relaying };

    void read()
    {
        m_buffer += m_client->readAll();
        if (m_stage == Relaying)
            relay();
        else if (m_kind == Socks5)
            readSocks();
        else
            readHttp();
    }

    void readSocks()
    {
        if (m_stage == Greeting) {
            // 05, the number of methods, the methods
            if (m_buffer.size() < 2 || m_buffer.size() < 2 + uchar(m_buffer.at(1)))
                return;
            const QByteArray methods = m_buffer.mid(2, uchar(m_buffer.at(1)));
            m_buffer.remove(0, 2 + methods.size());
            const char wanted = m_user.isEmpty() ? 0x00 : 0x02;
            if (!methods.contains(wanted)) {
                m_client->write(QByteArray("\x05\xff", 2));
                m_client->disconnectFromHost();
                return;
            }
            m_client->write(QByteArray("\x05", 1) + wanted);
            m_stage = wanted == 0x02 ? Account : Request;
        }
        if (m_stage == Account) {
            // 01, the account and the password, each after its length
            if (m_buffer.size() < 2)
                return;
            const int userSize = uchar(m_buffer.at(1));
            if (m_buffer.size() < 3 + userSize)
                return;
            const int passwordSize = uchar(m_buffer.at(2 + userSize));
            if (m_buffer.size() < 3 + userSize + passwordSize)
                return;
            user = m_buffer.mid(2, userSize);
            password = m_buffer.mid(3 + userSize, passwordSize);
            m_buffer.remove(0, 3 + userSize + passwordSize);
            const bool known = user == m_user && password == m_password;
            m_client->write(known ? QByteArray("\x01\x00", 2) : QByteArray("\x01\x01", 2));
            if (!known) {
                m_client->disconnectFromHost();
                return;
            }
            m_stage = Request;
        }
        if (m_stage == Request) {
            // 05 01 (CONNECT) 00, the kind of address, the address, the port
            if (m_buffer.size() < 5)
                return;
            const char kind = m_buffer.at(3);
            const int start = kind == 0x03 ? 5 : 4;
            const int size = kind == 0x03 ? uchar(m_buffer.at(4)) : kind == 0x04 ? 16 : 4;
            if (m_buffer.size() < start + size + 2)
                return;
            const QByteArray address = m_buffer.mid(start, size);
            if (kind == 0x03) {
                host = address;
            } else {
                QHostAddress ip;
                if (kind == 0x04)
                    ip.setAddress(reinterpret_cast<const quint8 *>(address.constData()));
                else
                    ip.setAddress(qFromBigEndian<quint32>(address.constData()));
                host = ip.toString().toLatin1();
            }
            hostPort = qFromBigEndian<quint16>(m_buffer.constData() + start + size);
            m_buffer.remove(0, start + size + 2);
            // Succeeded, from 0.0.0.0:0 (as Tor says)
            startRelay(QByteArray("\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00", 10));
        }
    }

    void readHttp()
    {
        const qsizetype end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray request = m_buffer.left(end + 2);
        m_buffer.remove(0, end + 4);
        requests << request;
        const QList<QByteArray> lines = request.split('\n');
        // CONNECT name:port HTTP/1.1
        const QList<QByteArray> words = lines.constFirst().trimmed().split(' ');
        const QByteArray target = words.value(1);
        host = target.left(target.lastIndexOf(':'));
        hostPort = target.mid(target.lastIndexOf(':') + 1).toUShort();
        if (words.value(0) != "CONNECT") {
            m_client->write("HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\n\r\n");
            m_client->disconnectFromHost();
            return;
        }
        if (!m_user.isEmpty()) {
            const QByteArray expected = "Basic " + (m_user + ':' + m_password).toBase64();
            const bool given = std::any_of(lines.cbegin(), lines.cend(), [&expected](const QByteArray &line) {
                const qsizetype colon = line.indexOf(':');
                return colon > 0 && line.left(colon).trimmed().toLower() == "proxy-authorization"
                       && line.mid(colon + 1).trimmed() == expected;
            });
            if (!given) {
                m_client->write("HTTP/1.1 407 Proxy Authentication Required\r\n"
                                "Proxy-Authenticate: Basic realm=\"fake\"\r\nContent-Length: 0\r\n\r\n");
                return; // asked again, with the account
            }
            user = m_user;
            password = m_password;
        }
        startRelay("HTTP/1.1 200 Connection established\r\n\r\n");
    }

    // From now on, what one says goes to the other
    void startRelay(const QByteArray &reply)
    {
        m_stage = Relaying;
        auto *server = new QTcpSocket(this);
        m_server = server;
        QTcpSocket *client = m_client;
        connect(server, &QTcpSocket::connected, this, [this, client, reply] {
            client->write(reply);
            relay();
        });
        connect(server, &QTcpSocket::readyRead, this, [server, client] { client->write(server->readAll()); });
        connect(server, &QTcpSocket::disconnected, client, &QTcpSocket::disconnectFromHost);
        connect(client, &QTcpSocket::disconnected, server, &QTcpSocket::disconnectFromHost);
        server->connectToHost(QHostAddress::LocalHost, m_serverPort);
    }

    void relay()
    {
        if (m_server && m_server->state() == QAbstractSocket::ConnectedState && !m_buffer.isEmpty()) {
            m_server->write(m_buffer);
            m_buffer.clear();
        }
    }

    Kind m_kind;
    quint16 m_serverPort;
    QByteArray m_user;
    QByteArray m_password;
    QTcpServer m_listener;
    QTcpSocket *m_client = nullptr;
    QTcpSocket *m_server = nullptr;
    QByteArray m_buffer;
    Stage m_stage = Greeting;
};

// The server's side of SCRAM, written apart from adIRC's: what it keeps of
// the password (StoredKey, ServerKey), its first message, and the check of
// the client's proof
struct ScramServer
{
    QCryptographicHash::Algorithm algorithm;
    QByteArray salt;
    int iterations = 4096;
    QByteArray storedKey;
    QByteArray serverKey;
    QByteArray clientFirstBare;
    QByteArray serverFirst;
    QByteArray nonce;

    ScramServer(QCryptographicHash::Algorithm a, const QByteArray &password, const QByteArray &s = "salt of the test")
        : algorithm(a)
        , salt(s)
    {
        const QByteArray salted =
            QPasswordDigestor::deriveKeyPbkdf2(a, password, salt, iterations, QCryptographicHash::hashLength(a));
        const QByteArray clientKey = QMessageAuthenticationCode::hash("Client Key", salted, a);
        storedKey = QCryptographicHash::hash(clientKey, a);
        serverKey = QMessageAuthenticationCode::hash("Server Key", salted, a);
    }

    // n,,n=user,r=nonce: r=nonce and ours,s=salt,i=4096
    QByteArray first(const QByteArray &clientFirst)
    {
        clientFirstBare = clientFirst.mid(3);
        nonce = clientFirstBare.mid(clientFirstBare.indexOf(",r=") + 3) + "3rfcNHYJY1ZVvWVs7j";
        serverFirst = "r=" + nonce + ",s=" + salt.toBase64() + ",i=" + QByteArray::number(iterations);
        return serverFirst;
    }

    // c=biws,r=nonce,p=proof: v=signature when the proof is right, else
    // nothing
    QByteArray check(const QByteArray &clientFinal) const
    {
        const qsizetype p = clientFinal.indexOf(",p=");
        const QByteArray withoutProof = clientFinal.left(p);
        const QByteArray authMessage = clientFirstBare + ',' + serverFirst + ',' + withoutProof;
        const QByteArray signature = QMessageAuthenticationCode::hash(authMessage, storedKey, algorithm);
        QByteArray clientKey = QByteArray::fromBase64(clientFinal.mid(p + 3));
        if (p < 0 || clientKey.size() != signature.size() || withoutProof != "c=biws,r=" + nonce)
            return {};
        for (qsizetype i = 0; i < clientKey.size(); ++i)
            clientKey[i] = char(clientKey.at(i) ^ signature.at(i));
        if (QCryptographicHash::hash(clientKey, algorithm) != storedKey)
            return {};
        return "v=" + QMessageAuthenticationCode::hash(authMessage, serverKey, algorithm).toBase64();
    }
};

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

    // A client of a server known by its name only (not to be looked up
    // here: RFC 2606), through a proxy on localhost
    static IrcConnection::Settings proxiedSettings(IrcConnection::Settings::Proxy::Type type, quint16 proxyPort,
                                                   const QString &user = {}, const QString &password = {})
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("irc.example.invalid");
        s.port = 6667;
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.user = QStringLiteral("u");
        s.realName = QStringLiteral("Real Name");
        s.autoReconnect = false;
        s.proxy = {type, QStringLiteral("127.0.0.1"), proxyPort, user, password};
        return s;
    }

    // Registered without TLS, by the account "user" and this password, up to
    // CAP LS, which the server answers so; sasl acknowledged
    void startSasl(const QByteArray &capLs, const QString &password = QStringLiteral("pencil"))
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.user = QStringLiteral("u");
        s.realName = QStringLiteral("Real Name");
        s.autoReconnect = false;
        s.saslUser = QStringLiteral("user");
        s.saslPassword = password;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :" + capLs);
        QTRY_VERIFY(server->lineStarting("CAP REQ").contains(QLatin1String("sasl")));
        server->send(":srv CAP * ACK :sasl");
    }

    // What the client sent with AUTHENTICATE, in order (the mechanism, then
    // its messages)
    QStringList authenticate() const { return sentStarting("AUTHENTICATE "); }
    QByteArray authenticateDecoded(qsizetype i) const
    {
        return QByteArray::fromBase64(authenticate().value(i).mid(13).toLatin1());
    }

    // SCRAM with the server up to the client's proof, which the server
    // checks: its signature, or nothing
    QByteArray scramUntilProof(ScramServer &scram, const char *mechanism)
    {
        if (!QTest::qWaitFor([&] { return server->sent(mechanism); }, 5000)) {
            qWarning("not asked for %s", mechanism);
            return {};
        }
        server->send("AUTHENTICATE +");
        if (!QTest::qWaitFor([this] { return authenticate().size() == 2; }, 5000))
            return {};
        const QByteArray clientFirst = authenticateDecoded(1);
        if (!clientFirst.startsWith("n,,n=user,r=")) {
            qWarning("client-first-message: %s", clientFirst.constData());
            return {};
        }
        server->send("AUTHENTICATE " + scram.first(clientFirst).toBase64());
        // Hi() is computed away from the window: a little later
        if (!QTest::qWaitFor([this] { return authenticate().size() == 3; }, 5000))
            return {};
        return scram.check(authenticateDecoded(2));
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
        // CAP LS, NICK, USER and CAP END sent first: the second and the third
        // lines wait for their turn, 600 ms each
        QTRY_COMPARE_WITH_TIMEOUT(sentStarting("MONITOR + ").size(), 3, 5000);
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

    // Ergo refuses a nick reserved for another account with a standard
    // reply, FAIL NICK NICKNAME_RESERVED <nick>, and a 433 too while
    // registering: told once there; once registered, it comes alone
    void reservedNick()
    {
        start();
        if (QTest::currentTestFailed())
            return;
        server->send(":srv 433 * adrien :Nickname is reserved by a different account");
        server->send(":srv FAIL NICK NICKNAME_RESERVED adrien :Nickname is reserved by a different account");
        QTRY_VERIFY(server->sent("NICK adrien_"));
        server->send(":srv 001 adrien_ :Welcome");
        server->send(":srv 005 adrien_ NICKLEN=15 :are supported by this server");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
        QCOMPARE(server->nickLines(), QStringList({QStringLiteral("NICK adrien"), QStringLiteral("NICK adrien_")}));
        QCOMPARE(shown.count(QStringLiteral("433")), 1);
        QVERIFY(!shown.contains(QStringLiteral("FAIL")));
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));

        // An attempt to take it back refused that way: not shown, and the
        // next chance is taken
        server->send(":adrien!u@ghost QUIT :Ping timeout");
        QTRY_COMPARE(server->count("NICK adrien"), 2);
        server->send(":srv FAIL NICK NICKNAME_RESERVED adrien :Nickname is reserved by a different account");
        QTest::qWait(200);
        QVERIFY(!shown.contains(QStringLiteral("FAIL")));
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));
        server->send(":adrien!u@other QUIT :Quit");
        QTRY_COMPARE(server->count("NICK adrien"), 3);

        // The user's own choice, refused the same way: shown, and the nick to
        // take back stays
        conn->changeNick(QStringLiteral("bob"));
        QTRY_VERIFY(server->sent("NICK bob"));
        server->send(":srv FAIL NICK NICKNAME_RESERVED bob :Nickname is reserved by a different account");
        QTRY_COMPARE(shown.count(QStringLiteral("FAIL")), 1);
        QCOMPARE(conn->nickToReclaim(), QStringLiteral("adrien"));
        QCOMPARE(conn->wantedNick(), QStringLiteral("adrien"));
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

    // IRCv3 STS in clear: the port asked, with TLS, at once; the rest of
    // the policy (duration) not taken in clear
    void stsUpgrade()
    {
        FakeServer plain;
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(plain.port());
        s.tls = false;
        s.trustedCertificates = {fingerprintOf("server-a.pem")};
        conn->setSettings(s);
        QSignalSpy policy(conn, &IrcConnection::stsPolicy);
        conn->open();
        QTRY_VERIFY(plain.sent("CAP LS 302"));
        plain.send(QByteArray(":srv CAP * LS :multi-prefix sts=duration=300,port=") + QByteArray::number(tls.port()));
        QTRY_VERIFY(tls.sent("CAP LS 302"));
        QVERIFY(conn->secureTransport());
        QCOMPARE(conn->transportPort(), tls.port());
        // Nothing more said in clear, no capability asked there
        QVERIFY(plain.lineStarting("CAP REQ").isEmpty());
        QCOMPARE(policy.size(), 0);

        // With TLS: the policy, on the port connected to; sts never asked
        tls.send(":srv CAP * LS :multi-prefix sts=port=7000,duration=86400,preload,unknown=1");
        QTRY_COMPARE(policy.size(), 1);
        QCOMPARE(policy.at(0).at(0).value<quint16>(), tls.port());
        QCOMPARE(policy.at(0).at(1).toLongLong(), 86400);
        QVERIFY(policy.at(0).at(2).toBool());
        QTRY_VERIFY(!tls.lineStarting("CAP REQ").isEmpty());
        QVERIFY(!tls.lineStarting("CAP REQ").contains(QStringLiteral("sts")));
        // Changed by CAP NEW, never taken back by CAP DEL
        tls.send(":srv CAP adrien NEW :sts=duration=0");
        QTRY_COMPARE(policy.size(), 2);
        QCOMPARE(policy.at(1).at(1).toLongLong(), 0);
    }

    // A policy in force: TLS on its port whatever the settings say; expired,
    // the settings again
    void stsPolicyApplied()
    {
        FakeServer plain;
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(plain.port());
        s.tls = false;
        s.trustedCertificates = {fingerprintOf("server-a.pem")};
        conn->setSettings(s);
        conn->setStsPolicy(tls.port(), QDateTime::currentDateTimeUtc().addSecs(3600));
        QVERIFY(conn->stsEnforced());
        conn->open();
        QTRY_VERIFY(tls.sent("CAP LS 302"));
        QVERIFY(plain.lines.isEmpty());
        conn->close();
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);

        conn->setStsPolicy(tls.port(), QDateTime::currentDateTimeUtc().addSecs(-1));
        QVERIFY(!conn->stsEnforced());
        conn->open();
        QTRY_VERIFY(plain.sent("CAP LS 302"));
    }

    // A certificate that cannot be verified, under a policy: refused, and
    // no connection in clear instead
    void stsBadCertificate()
    {
        FakeServer plain;
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        IrcConnection::Settings s = tlsSettings(plain.port());
        s.tls = false;
        conn->setSettings(s);
        conn->setStsPolicy(tls.port(), QDateTime::currentDateTimeUtc().addSecs(3600));
        int rejected = 0;
        connect(conn, &IrcConnection::certificateRejected, conn, [&rejected] { ++rejected; });
        conn->open();
        QTRY_COMPARE(rejected, 1);
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);
        QTest::qWait(300);
        QVERIFY(plain.lines.isEmpty());
        QVERIFY(tls.lines.isEmpty());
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
        // Not history, but asked the same way: any FAIL, WARN or NOTE
        QTest::newRow("standard replies") << "batch standard-replies" << "standard-replies" << "chathistory";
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

    // A network of a soju bouncer: chosen once signed in, before the end of
    // the registration; what changes on the bouncer is for the bouncer's
    // own connection
    void bouncerBind()
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.user = QStringLiteral("u");
        s.realName = QStringLiteral("Real Name");
        s.autoReconnect = false;
        s.saslUser = QStringLiteral("user");
        s.saslPassword = QStringLiteral("pencil");
        s.bouncerNetwork = QStringLiteral("42");
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :sasl=PLAIN soju.im/bouncer-networks soju.im/bouncer-networks-notify "
                     "server-time");
        QTRY_VERIFY(!server->lineStarting("CAP REQ").isEmpty());
        const QStringList asked = server->lineStarting("CAP REQ").section(u':', 1).split(u' ', Qt::SkipEmptyParts);
        QVERIFY2(asked.contains(QStringLiteral("soju.im/bouncer-networks")), qPrintable(asked.join(u' ')));
        QVERIFY2(!asked.contains(QStringLiteral("soju.im/bouncer-networks-notify")), qPrintable(asked.join(u' ')));
        server->send(":srv CAP * ACK :sasl soju.im/bouncer-networks server-time");
        QTRY_VERIFY(server->sent("AUTHENTICATE PLAIN"));
        server->send("AUTHENTICATE +");
        QTRY_COMPARE(authenticate().size(), 2);
        QVERIFY(!server->sent("BOUNCER BIND 42"));
        server->send(":srv 900 adrien adrien!u@host user :You are now logged in as user");
        server->send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(server->sent("CAP END"));
        const qsizetype bind = server->lines.indexOf(QStringLiteral("BOUNCER BIND 42"));
        QVERIFY(bind >= 0);
        QVERIFY(bind < server->lines.indexOf(QStringLiteral("CAP END")));
    }

    // The bouncer's own connection: told what changes
    void bouncerNotify()
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.autoReconnect = false;
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :soju.im/bouncer-networks soju.im/bouncer-networks-notify");
        QTRY_VERIFY(!server->lineStarting("CAP REQ").isEmpty());
        const QStringList asked = server->lineStarting("CAP REQ").section(u':', 1).split(u' ', Qt::SkipEmptyParts);
        QVERIFY2(asked.contains(QStringLiteral("soju.im/bouncer-networks")), qPrintable(asked.join(u' ')));
        QVERIFY2(asked.contains(QStringLiteral("soju.im/bouncer-networks-notify")), qPrintable(asked.join(u' ')));
        server->send(":srv CAP * ACK :soju.im/bouncer-networks soju.im/bouncer-networks-notify");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(sentStarting("BOUNCER").isEmpty());
    }

    // A network of a bouncer which no longer has them: not reached, said so
    void bouncerGone()
    {
        IrcConnection::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.tls = false;
        s.nick = QStringLiteral("adrien");
        s.autoReconnect = false;
        s.bouncerNetwork = QStringLiteral("42");
        conn->setSettings(s);
        conn->open();
        QTRY_VERIFY(server->sent("CAP LS 302"));
        server->send(":srv CAP * LS :server-time");
        QTRY_VERIFY(server->lineStarting("CAP REQ").contains(QLatin1String("server-time")));
        server->send(":srv CAP * ACK :server-time");
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);
        QVERIFY(hasStatus("no longer offers its networks"));
        QVERIFY(!server->sent("CAP END"));
        QVERIFY(sentStarting("BOUNCER").isEmpty());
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

    void proxyTypeNames()
    {
        using Proxy = IrcConnection::Settings::Proxy;
        for (const Proxy::Type type : {Proxy::None, Proxy::Socks5, Proxy::Http})
            QCOMPARE(Proxy::typeNamed(Proxy::nameOf(type)), type);
        QCOMPARE(Proxy::nameOf(Proxy::Socks5), QStringLiteral("socks5"));
        QCOMPARE(Proxy::nameOf(Proxy::Http), QStringLiteral("http"));
        QCOMPARE(Proxy::typeNamed(QStringLiteral(" SOCKS5 ")), Proxy::Socks5);
        QCOMPARE(Proxy::typeNamed(QStringLiteral("socks")), Proxy::Socks5);
        QCOMPARE(Proxy::typeNamed(QStringLiteral("HTTPS")), Proxy::Http);
        QCOMPARE(Proxy::typeNamed(QStringLiteral("socks4")), Proxy::None);
        QCOMPARE(Proxy::typeNamed(QString()), Proxy::None);
    }

    // Through a SOCKS5 proxy, given the account it asks for: it is told
    // the server's name, which is not looked up here
    void socks5Proxy()
    {
        FakeProxy proxy(FakeProxy::Socks5, server->port(), "proxy user", "s3cret pass");
        conn->setSettings(proxiedSettings(IrcConnection::Settings::Proxy::Socks5, proxy.port(),
                                          QStringLiteral("proxy user"), QStringLiteral("s3cret pass")));
        conn->open();
        QVERIFY(hasStatus(qPrintable(
            QStringLiteral("Connecting to irc.example.invalid:6667 through the SOCKS5 proxy 127.0.0.1:%1")
                .arg(proxy.port()))));
        QTRY_VERIFY(server->sent("USER u 0 * :Real Name"));
        QVERIFY(server->sent("NICK adrien"));
        QCOMPARE(proxy.host, QByteArray("irc.example.invalid"));
        QCOMPARE(proxy.hostPort, quint16(6667));
        QCOMPARE(proxy.user, QByteArray("proxy user"));
        QCOMPARE(proxy.password, QByteArray("s3cret pass"));
        QCOMPARE(proxy.connections, 1);

        server->send(":srv 001 adrien :Welcome");
        server->send(":srv 376 adrien :End of /MOTD command.");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
        conn->sendRaw(QStringLiteral("PRIVMSG #adirc :through the proxy"));
        QTRY_VERIFY(server->sent("PRIVMSG #adirc :through the proxy"));
    }

    // TLS with the server, through the proxy: the certificate is checked
    // against the server's name
    void tlsThroughProxy()
    {
        FakeServer tls(QStringLiteral(":/tls/server-a.pem"));
        FakeProxy proxy(FakeProxy::Socks5, tls.port());
        IrcConnection::Settings s = proxiedSettings(IrcConnection::Settings::Proxy::Socks5, proxy.port());
        s.host = QStringLiteral("irc.adirc.test");
        s.port = 6697;
        s.tls = true;
        s.trustedCertificates = {fingerprintOf("server-a.pem")};
        conn->setSettings(s);
        bool rejected = false;
        connect(conn, &IrcConnection::certificateRejected, conn, [&rejected] { rejected = true; });
        conn->open();
        QVERIFY(hasStatus("irc.adirc.test:6697 (TLS) through the SOCKS5 proxy"));
        QTRY_VERIFY(tls.sent("USER u 0 * :Real Name"));
        QCOMPARE(proxy.host, QByteArray("irc.adirc.test"));
        QCOMPARE(proxy.hostPort, quint16(6697));
        QVERIFY(proxy.user.isEmpty()); // not asked for
        QCOMPARE(tls.handshakes, 1);
        QVERIFY(!rejected);
    }

    // Through an HTTP proxy (CONNECT), which asks for the account
    void httpProxy()
    {
        FakeProxy proxy(FakeProxy::Http, server->port(), "proxy user", "s3cret pass");
        conn->setSettings(proxiedSettings(IrcConnection::Settings::Proxy::Http, proxy.port(),
                                          QStringLiteral("proxy user"), QStringLiteral("s3cret pass")));
        conn->open();
        QVERIFY(hasStatus(qPrintable(
            QStringLiteral("Connecting to irc.example.invalid:6667 through the HTTP proxy 127.0.0.1:%1")
                .arg(proxy.port()))));
        QTRY_VERIFY(server->sent("USER u 0 * :Real Name"));
        QCOMPARE(proxy.host, QByteArray("irc.example.invalid"));
        QCOMPARE(proxy.hostPort, quint16(6667));
        QCOMPARE(proxy.user, QByteArray("proxy user"));
        // Asked for the account (407), then given it
        QCOMPARE(proxy.requests.size(), 2);
        QVERIFY2(proxy.requests.constFirst().startsWith("CONNECT irc.example.invalid:6667 HTTP/1.1\r\n"),
                 proxy.requests.constFirst().constData());
        QVERIFY(!proxy.requests.constFirst().contains("Proxy-Authorization"));
        QVERIFY(proxy.requests.constLast().contains("Proxy-Authorization: Basic "));
        server->send(":srv 001 adrien :Welcome");
        QTRY_COMPARE(conn->state(), IrcConnection::Connected);
    }

    // A proxy without its address or its port: not connected at all, rather
    // than directly
    void incompleteProxy()
    {
        IrcConnection::Settings s = proxiedSettings(IrcConnection::Settings::Proxy::Socks5, 0);
        s.host = QStringLiteral("127.0.0.1");
        s.port = server->port();
        s.autoReconnect = true;
        conn->setSettings(s);
        conn->open();
        QVERIFY(hasStatus("Not connecting: the proxy has no address or no port."));
        QCOMPARE(conn->state(), IrcConnection::Disconnected);

        statuses.clear();
        s.proxy.port = 1080;
        s.proxy.host.clear();
        conn->setSettings(s);
        conn->open();
        QVERIFY(hasStatus("Not connecting: the proxy has no address or no port."));
        QTest::qWait(300);
        QCOMPARE(conn->state(), IrcConnection::Disconnected);
        QVERIFY(server->lines.isEmpty());
    }

    // What goes wrong with the proxy says which one
    void proxyErrors()
    {
        quint16 nothing = 0; // a port nobody listens on
        {
            QTcpServer gone;
            QVERIFY(gone.listen(QHostAddress::LocalHost));
            nothing = gone.serverPort();
        }
        conn->setSettings(proxiedSettings(IrcConnection::Settings::Proxy::Socks5, nothing));
        conn->open();
        QTRY_VERIFY2_WITH_TIMEOUT(hasStatus(qPrintable(QStringLiteral("Proxy 127.0.0.1:%1: ").arg(nothing))),
                                  qPrintable(statuses.join(u" | ")), 10000);
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);

        // An account it does not know
        statuses.clear();
        FakeProxy proxy(FakeProxy::Socks5, server->port(), "proxy user", "s3cret pass");
        conn->setSettings(proxiedSettings(IrcConnection::Settings::Proxy::Socks5, proxy.port(),
                                          QStringLiteral("proxy user"), QStringLiteral("wrong")));
        conn->open();
        QTRY_VERIFY(hasStatus(qPrintable(QStringLiteral("Proxy 127.0.0.1:%1: ").arg(proxy.port()))));
        QTRY_COMPARE(conn->state(), IrcConnection::Disconnected);
        QCOMPARE(proxy.password, QByteArray("wrong"));
        QVERIFY(server->lines.isEmpty());
    }

    void scram_data()
    {
        QTest::addColumn<QByteArray>("offered");
        QTest::addColumn<QString>("mechanism");

        QTest::newRow("SCRAM-SHA-256") << QByteArray("sasl=PLAIN,SCRAM-SHA-256") << QStringLiteral("SCRAM-SHA-256");
        QTest::newRow("SCRAM-SHA-512 rather") << QByteArray("sasl=SCRAM-SHA-256,EXTERNAL,scram-sha-512,PLAIN")
                                              << QStringLiteral("SCRAM-SHA-512");
        QTest::newRow("SCRAM alone") << QByteArray("sasl=SCRAM-SHA-256") << QStringLiteral("SCRAM-SHA-256");
    }

    // SCRAM where the server lists it: the proof that we know the password
    // goes, not the password; the server's own proof is checked
    void scram()
    {
        QFETCH(QByteArray, offered);
        QFETCH(QString, mechanism);
        startSasl(offered);
        if (QTest::currentTestFailed())
            return;
        ScramServer scram(Scram::algorithmOf(mechanism).value(), "pencil");
        const QByteArray signature = scramUntilProof(scram, qPrintable(QStringLiteral("AUTHENTICATE ") + mechanism));
        QVERIFY(!signature.isEmpty()); // the proof is right
        server->send("AUTHENTICATE " + signature.toBase64());
        QTRY_COMPARE(authenticate().size(), 4);
        QCOMPARE(authenticate().at(3), QStringLiteral("AUTHENTICATE +"));
        server->send(":srv 900 adrien adrien!u@host user :You are now logged in as user");
        server->send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(hasStatus(qPrintable(QStringLiteral("Signed in with ") + mechanism + QStringLiteral(", without sending the password."))));
        QVERIFY(std::none_of(server->lines.cbegin(), server->lines.cend(),
                             [](const QString &line) { return line.contains(QLatin1String("pencil")); }));
        QVERIFY(!server->sent("AUTHENTICATE PLAIN"));
    }

    void scramInParts_data()
    {
        QTest::addColumn<int>("saltSize");
        QTest::addColumn<int>("size"); // of the message in base64
        QTest::newRow("two parts") << 300 << 616;
        QTest::newRow("exactly 400, then +") << 177 << 400;
        QTest::newRow("two of 400, then +") << 400 << 800;
    }

    // The server's first message in parts of 400 characters (a long salt)
    void scramInParts()
    {
        QFETCH(int, saltSize);
        QFETCH(int, size);
        startSasl("sasl=SCRAM-SHA-256,PLAIN");
        if (QTest::currentTestFailed())
            return;
        ScramServer scram(QCryptographicHash::Sha256, "pencil", QByteArray(saltSize, 's'));
        QTRY_VERIFY(server->sent("AUTHENTICATE SCRAM-SHA-256"));
        server->send("AUTHENTICATE +");
        QTRY_COMPARE(authenticate().size(), 2);
        const QByteArray first = scram.first(authenticateDecoded(1)).toBase64();
        QCOMPARE(first.size(), size);
        for (qsizetype i = 0; i < first.size(); i += 400) {
            server->send("AUTHENTICATE " + first.mid(i, 400));
            QTest::qWait(50);
            QCOMPARE(authenticate().size(), 2); // not before the end
        }
        if (first.size() % 400 == 0)
            server->send("AUTHENTICATE +");
        QTRY_COMPARE_WITH_TIMEOUT(authenticate().size(), 3, 5000);
        QVERIFY(!scram.check(authenticateDecoded(2)).isEmpty());
    }

    // The password as SASLprep has it, as the server keeps it
    void scramPreparedPassword()
    {
        startSasl("sasl=SCRAM-SHA-256", QStringLiteral("pass­wörd !"));
        if (QTest::currentTestFailed())
            return;
        ScramServer scram(QCryptographicHash::Sha256, QStringLiteral("passwörd !").toUtf8());
        QVERIFY(!scramUntilProof(scram, "AUTHENTICATE SCRAM-SHA-256").isEmpty());
    }

    // The server turns SCRAM down (an account without SCRAM keys, as Ergo
    // may have): PLAIN then
    void scramFallsBackToPlain()
    {
        startSasl("sasl=PLAIN,SCRAM-SHA-256");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(server->sent("AUTHENTICATE SCRAM-SHA-256"));
        server->send("AUTHENTICATE +");
        QTRY_COMPARE(authenticate().size(), 2);
        server->send(":srv 904 adrien :SASL authentication failed");
        QTRY_VERIFY(server->sent("AUTHENTICATE PLAIN"));
        QVERIFY(hasStatus("SASL SCRAM-SHA-256 failed (SASL authentication failed), trying PLAIN"));
        server->send("AUTHENTICATE +");
        const QByteArray plain = QByteArray("user\0user\0pencil", 16).toBase64();
        QTRY_VERIFY(server->sent(("AUTHENTICATE " + plain).constData()));
        server->send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(!hasStatus("without sending the password"));
    }

    // A server that does not list its mechanisms is not asked for SCRAM
    void scramOnlyWhenListed()
    {
        startSasl("sasl");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(server->sent("AUTHENTICATE PLAIN"));
        QCOMPARE(authenticate().size(), 1);
    }

    void scramRefused_data()
    {
        QTest::addColumn<QString>("how");
        QTest::addColumn<QString>("why");

        QTest::newRow("another nonce") << QStringLiteral("nonce")
                                       << QStringLiteral("the server's nonce does not continue adIRC's");
        QTest::newRow("not in base64") << QStringLiteral("base64")
                                       << QStringLiteral("the server's message is not understood");
        QTest::newRow("too many rounds") << QStringLiteral("rounds")
                                         << QStringLiteral("the server asks for 6000000 rounds, more than 5000000");
        QTest::newRow("a wrong proof") << QStringLiteral("proof")
                                       << QStringLiteral("the server could not prove that it knows the password");
        QTest::newRow("refused") << QStringLiteral("refused") << QStringLiteral("the server refuses it (invalid-proof)");
    }

    // What the server says of SCRAM is wrong, or a refusal: given up, said,
    // and not tried with PLAIN, which would send it the password
    void scramRefused()
    {
        QFETCH(QString, how);
        QFETCH(QString, why);
        startSasl("sasl=SCRAM-SHA-256,PLAIN");
        if (QTest::currentTestFailed())
            return;
        ScramServer scram(QCryptographicHash::Sha256, "pencil");
        if (how == QLatin1String("proof") || how == QLatin1String("refused")) {
            QVERIFY(!scramUntilProof(scram, "AUTHENTICATE SCRAM-SHA-256").isEmpty());
            const QByteArray last = how == QLatin1String("proof") ? "v=" + QByteArray(32, 'x').toBase64()
                                                                  : QByteArray("e=invalid-proof");
            server->send("AUTHENTICATE " + last.toBase64());
        } else {
            QTRY_VERIFY(server->sent("AUTHENTICATE SCRAM-SHA-256"));
            server->send("AUTHENTICATE +");
            QTRY_COMPARE(authenticate().size(), 2);
            if (how == QLatin1String("rounds"))
                scram.iterations = 6'000'000;
            const QByteArray first = scram.first(authenticateDecoded(1));
            if (how == QLatin1String("nonce"))
                server->send("AUTHENTICATE " + ("r=another" + first.mid(first.indexOf(','))).toBase64());
            else if (how == QLatin1String("base64"))
                server->send("AUTHENTICATE !!!");
            else
                server->send("AUTHENTICATE " + first.toBase64());
        }
        QTRY_VERIFY(server->sent("AUTHENTICATE *"));
        const QString said = QStringLiteral("SASL SCRAM-SHA-256 failed: ") + why + QStringLiteral(". Not signed in.");
        QVERIFY2(hasStatus(qPrintable(said)), qPrintable(statuses.join(u" | ")));
        server->send(":srv 906 adrien :SASL authentication aborted");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(!server->sent("AUTHENTICATE PLAIN"));
        QVERIFY(!hasStatus("SASL authentication failed"));
        QCOMPARE(authenticate().constLast(), QStringLiteral("AUTHENTICATE *"));
    }

    // Signed in, without the server proving that it knows the password:
    // said
    void scramWithoutServerProof()
    {
        startSasl("sasl=SCRAM-SHA-256");
        if (QTest::currentTestFailed())
            return;
        ScramServer scram(QCryptographicHash::Sha256, "pencil");
        QVERIFY(!scramUntilProof(scram, "AUTHENTICATE SCRAM-SHA-256").isEmpty());
        server->send(":srv 903 adrien :SASL authentication successful");
        QTRY_VERIFY(server->sent("CAP END"));
        QVERIFY(hasStatus("Signed in with SCRAM-SHA-256, but the server did not prove that it knows the password."));
    }
};

QTEST_GUILESS_MAIN(TestIrcConnection)
#include "tst_ircconnection.moc"
