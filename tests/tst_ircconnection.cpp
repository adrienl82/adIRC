// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircconnection.h"

#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include <algorithm>

namespace {

// A scripted IRC server on localhost: keeps the lines the client sends and
// sends whatever the test tells it to
class FakeServer : public QObject
{
public:
    FakeServer()
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            m_client = m_server.nextPendingConnection();
            connect(m_client, &QTcpSocket::readyRead, this, [this] {
                m_buffer += m_client->readAll();
                qsizetype end;
                while ((end = m_buffer.indexOf("\r\n")) >= 0) {
                    lines << QString::fromUtf8(m_buffer.left(end));
                    m_buffer.remove(0, end + 2);
                }
            });
        });
        m_server.listen(QHostAddress::LocalHost);
    }

    quint16 port() const { return m_server.serverPort(); }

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

    QStringList lines;

private:
    QTcpServer m_server;
    QTcpSocket *m_client = nullptr;
    QByteArray m_buffer;
};

} // namespace

class TestIrcConnection : public QObject
{
    Q_OBJECT

    FakeServer *server = nullptr;
    IrcConnection *conn = nullptr;
    QStringList shown;    // commands passed on to the session
    QStringList statuses; // status messages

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

    bool hasStatus(const char *text) const
    {
        return std::any_of(statuses.cbegin(), statuses.cend(),
                           [text](const QString &s) { return s.contains(QLatin1String(text)); });
    }

private slots:
    void init()
    {
        server = new FakeServer;
        conn = new IrcConnection;
        shown.clear();
        statuses.clear();
        connect(conn, &IrcConnection::messageReceived, conn, [this](const IrcMessage &m) { shown << m.command; });
        connect(conn, &IrcConnection::statusMessage, conn, [this](const QString &text) { statuses << text; });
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
};

QTEST_GUILESS_MAIN(TestIrcConnection)
#include "tst_ircconnection.moc"
