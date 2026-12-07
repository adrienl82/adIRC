// SPDX-License-Identifier: GPL-3.0-or-later
#include "dcc.h"
#include "dcctransfer.h"

#include <QFile>
#include <QLocale>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QtEndian>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

QByteArray content(qsizetype size, quint32 seed = 7)
{
    QByteArray data(size + 4, Qt::Uninitialized);
    QRandomGenerator(seed).fillRange(reinterpret_cast<quint32 *>(data.data()), (size + 4) / 4);
    data.truncate(size);
    return data;
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(missing)");
}

DccTransfer::Listening local()
{
    DccTransfer::Listening l;
    l.address = QHostAddress(QHostAddress::LocalHost);
    return l;
}

// The IRC messages between the one who offers and the one offered to, a
// little later as through a server. The first message is the offer: the
// other end is made of it, and `accept` answers it.
void wire(DccTransfer *offerer, std::unique_ptr<DccTransfer> &offered, const std::function<void(DccTransfer *)> &accept,
          bool forwardResume = true)
{
    QObject::connect(offerer, &DccTransfer::ctcpRequested, offerer, [=, &offered](const QString &arguments) {
        const Dcc::Request r = Dcc::parse(arguments);
        QTimer::singleShot(5, offerer, [=, &offered] {
            if (!offered) {
                offered.reset(new DccTransfer(r, u"alice"_s, nullptr));
                QObject::connect(offered.get(), &DccTransfer::ctcpRequested, offerer, [=](const QString &answer) {
                    const Dcc::Request a = Dcc::parse(answer);
                    if (a.type == Dcc::Request::Resume && !forwardResume)
                        return;
                    QTimer::singleShot(5, offerer, [=] {
                        if (offerer->matches(a))
                            offerer->handleAnswer(a);
                    });
                });
                accept(offered.get());
            } else if (offered->matches(r)) {
                offered->handleAnswer(r);
            }
        });
    });
}

// A sender that is not adIRC: it listens, and the test has it send what it wants
struct RawSender
{
    QTcpServer server;
    QTcpSocket *socket = nullptr;
    QByteArray acks;

    RawSender()
    {
        server.listen(QHostAddress::LocalHost);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, &server, [this] { acks += socket->readAll(); });
        });
    }

    QString offer(const QString &name, qint64 size) const
    {
        return size < 0 ? u"SEND %1 2130706433 %2"_s.arg(name).arg(server.serverPort())
                        : Dcc::sendOffer(name, QHostAddress(QHostAddress::LocalHost), server.serverPort(), size);
    }

    quint32 lastAck() const
    {
        return acks.size() >= 4 ? qFromBigEndian<quint32>(acks.constData() + acks.size() - 4) : 0;
    }
};

} // namespace

class TestDcc : public QObject
{
    Q_OBJECT

private slots:
    void parse_data();
    void parse();
    void format();
    void addresses();
    void publicAddresses_data();
    void publicAddresses();
    void safeFileName_data();
    void safeFileName();
    void freePath();
    void formatSize();

    void sendFile_data();
    void sendFile();
    void moreThanAnnounced();
    void unknownSize();
    void closedBeforeTheEnd();
    void cancelledMidway();
    void receiverWithoutAcks();
    void receiverLeavesEarly();
    void cannotConnect();
    void missingFile();
    void declined();
    void answers();
    void chat_data();
    void chat();
    void chatLines();
};

void TestDcc::parse_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<int>("type");
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QString>("address");
    QTest::addColumn<int>("port");
    QTest::addColumn<qint64>("size");
    QTest::addColumn<qint64>("position");
    QTest::addColumn<QString>("token");

    const int send = Dcc::Request::Send, chat = Dcc::Request::Chat, invalid = Dcc::Request::Invalid;
    QTest::newRow("send") << u"SEND file.txt 3232235777 5000 1234"_s << send << u"file.txt"_s << u"192.168.1.1"_s
                          << 5000 << qint64(1234) << qint64(0) << QString();
    QTest::newRow("lower case") << u"send file.txt 3232235777 5000 1234"_s << send << u"file.txt"_s
                                << u"192.168.1.1"_s << 5000 << qint64(1234) << qint64(0) << QString();
    QTest::newRow("quoted") << u"SEND \"my holiday photo.jpg\" 3232235777 5000 1234"_s << send
                            << u"my holiday photo.jpg"_s << u"192.168.1.1"_s << 5000 << qint64(1234) << qint64(0)
                            << QString();
    QTest::newRow("spaces, not quoted") << u"SEND my holiday photo.jpg 3232235777 5000 1234"_s << send
                                        << u"my holiday photo.jpg"_s << u"192.168.1.1"_s << 5000 << qint64(1234)
                                        << qint64(0) << QString();
    QTest::newRow("passive") << u"SEND file.txt 199 0 1234 42"_s << send << u"file.txt"_s << u"0.0.0.199"_s << 0
                             << qint64(1234) << qint64(0) << u"42"_s;
    QTest::newRow("ipv6") << u"SEND file.txt 2001:db8::1 5000 1234"_s << send << u"file.txt"_s << u"2001:db8::1"_s
                          << 5000 << qint64(1234) << qint64(0) << QString();
    QTest::newRow("dotted") << u"SEND file.txt 10.0.0.2 5000 1234"_s << send << u"file.txt"_s << u"10.0.0.2"_s << 5000
                            << qint64(1234) << qint64(0) << QString();
    QTest::newRow("no size") << u"SEND file.txt 3232235777 5000"_s << send << u"file.txt"_s << u"192.168.1.1"_s
                             << 5000 << qint64(-1) << qint64(0) << QString();
    QTest::newRow("big file") << u"SEND big.iso 3232235777 5000 8589934592"_s << send << u"big.iso"_s
                              << u"192.168.1.1"_s << 5000 << qint64(8589934592) << qint64(0) << QString();
    QTest::newRow("chat") << u"CHAT chat 2130706433 4000"_s << chat << u"chat"_s << u"127.0.0.1"_s << 4000 << qint64(-1)
                          << qint64(0) << QString();
    QTest::newRow("passive chat") << u"CHAT chat 199 0 77"_s << chat << u"chat"_s << u"0.0.0.199"_s << 0 << qint64(-1)
                                  << qint64(0) << u"77"_s;
    QTest::newRow("resume") << u"RESUME file.txt 5000 1024"_s << int(Dcc::Request::Resume) << u"file.txt"_s
                            << QString() << 5000 << qint64(-1) << qint64(1024) << QString();
    QTest::newRow("passive resume") << u"RESUME \"file.ext\" 0 1024 42"_s << int(Dcc::Request::Resume)
                                    << u"file.ext"_s << QString() << 0 << qint64(-1) << qint64(1024) << u"42"_s;
    QTest::newRow("accept") << u"ACCEPT file.ext 5000 1024"_s << int(Dcc::Request::Accept) << u"file.ext"_s
                            << QString() << 5000 << qint64(-1) << qint64(1024) << QString();
    QTest::newRow("port too big") << u"SEND file.txt 3232235777 70000 1234"_s << invalid << QString() << QString() << 0
                                  << qint64(-1) << qint64(0) << QString();
    QTest::newRow("negative size") << u"SEND file.txt 3232235777 5000 -5"_s << invalid << QString() << QString() << 0
                                   << qint64(-1) << qint64(0) << QString();
    QTest::newRow("address too big") << u"SEND file.txt 4294967296 5000 1"_s << invalid << QString() << QString()
                                     << 0 << qint64(-1) << qint64(0) << QString();
    QTest::newRow("nothing") << u"SEND"_s << invalid << QString() << QString() << 0 << qint64(-1) << qint64(0)
                             << QString();
    QTest::newRow("unclosed quote") << u"SEND \"file.txt 3232235777 5000 1"_s << invalid << QString() << QString()
                                    << 0 << qint64(-1) << qint64(0) << QString();
    QTest::newRow("name or address?") << u"SEND file.txt 5000 1234"_s << send << u"file.txt"_s << u"0.0.19.136"_s
                                      << 1234 << qint64(-1) << qint64(0) << QString();
    QTest::newRow("unknown") << u"XMIT file.txt 3232235777 5000"_s << invalid << QString() << QString() << 0
                             << qint64(-1) << qint64(0) << QString();
}

void TestDcc::parse()
{
    QFETCH(QString, text);
    QFETCH(int, type);
    QFETCH(QString, fileName);
    QFETCH(QString, address);
    QFETCH(int, port);
    QFETCH(qint64, size);
    QFETCH(qint64, position);
    QFETCH(QString, token);

    const Dcc::Request r = Dcc::parse(text);
    QCOMPARE(int(r.type), type);
    if (type == Dcc::Request::Invalid)
        return;
    QCOMPARE(r.fileName, fileName);
    QCOMPARE(r.address.isNull() ? QString() : r.address.toString(), address);
    QCOMPARE(int(r.port), port);
    QCOMPARE(r.size, size);
    QCOMPARE(r.position, position);
    QCOMPARE(r.token, token);
}

void TestDcc::format()
{
    const QHostAddress home(u"192.168.1.1"_s);
    QCOMPARE(Dcc::sendOffer(u"my file.txt"_s, home, 5000, 1234), u"SEND \"my file.txt\" 3232235777 5000 1234"_s);
    QCOMPARE(Dcc::sendOffer(u"file.txt"_s, home, 0, 1234, u"42"_s), u"SEND file.txt 3232235777 0 1234 42"_s);
    QCOMPARE(Dcc::chatOffer(home, 4000), u"CHAT chat 3232235777 4000"_s);
    QCOMPARE(Dcc::chatOffer(QHostAddress(), 0, u"7"_s), u"CHAT chat 0 0 7"_s);
    QCOMPARE(Dcc::resume(u"a b.txt"_s, 5000, 1024), u"RESUME \"a b.txt\" 5000 1024"_s);
    QCOMPARE(Dcc::accept(u"file.txt"_s, 0, 1024, u"42"_s), u"ACCEPT file.txt 0 1024 42"_s);
    QCOMPARE(Dcc::reject(Dcc::Request::Send, u"a b.txt"_s), u"REJECT SEND \"a b.txt\""_s);
    QCOMPARE(Dcc::reject(Dcc::Request::Chat, {}), u"REJECT CHAT chat"_s);
    // A quote cannot be part of a quoted name
    QCOMPARE(Dcc::sendOffer(u"say \"hi\".txt"_s, home, 5000, 1), u"SEND \"say 'hi'.txt\" 3232235777 5000 1"_s);

    // What is sent is read back the same
    const Dcc::Request r = Dcc::parse(Dcc::sendOffer(u"my file.txt"_s, QHostAddress(u"2001:db8::7"_s), 6000, 99, u"5"_s));
    QCOMPARE(r.type, Dcc::Request::Send);
    QCOMPARE(r.fileName, u"my file.txt"_s);
    QCOMPARE(r.address, QHostAddress(u"2001:db8::7"_s));
    QCOMPARE(r.port, quint16(6000));
    QCOMPARE(r.size, qint64(99));
    QCOMPARE(r.token, u"5"_s);

    const Dcc::Request rejected = Dcc::parse(u"REJECT SEND \"a b.txt\""_s);
    QCOMPARE(rejected.type, Dcc::Request::Reject);
    QCOMPARE(rejected.rejected, Dcc::Request::Send);
    QCOMPARE(rejected.fileName, u"a b.txt"_s);
    QCOMPARE(Dcc::parse(u"REJECT CHAT chat"_s).rejected, Dcc::Request::Chat);
    QVERIFY(!Dcc::parse(u"REJECT WHAT"_s).isValid());
}

void TestDcc::addresses()
{
    QCOMPARE(Dcc::encodeAddress(QHostAddress(u"192.168.1.1"_s)), u"3232235777"_s);
    QCOMPARE(Dcc::encodeAddress(QHostAddress(u"::ffff:192.168.1.1"_s)), u"3232235777"_s);
    QCOMPARE(Dcc::encodeAddress(QHostAddress(u"2001:db8::1"_s)), u"2001:db8::1"_s);
    QCOMPARE(Dcc::encodeAddress(QHostAddress()), u"0"_s);
    QCOMPARE(Dcc::decodeAddress(u"3232235777"_s), QHostAddress(u"192.168.1.1"_s));
    QCOMPARE(Dcc::decodeAddress(u"2130706433"_s), QHostAddress(QHostAddress::LocalHost));
    QCOMPARE(Dcc::decodeAddress(u"fe80::1"_s), QHostAddress(u"fe80::1"_s));
    QVERIFY(Dcc::decodeAddress(u"nowhere"_s).isNull());
    QVERIFY(Dcc::decodeAddress(u"4294967296"_s).isNull());
}

void TestDcc::publicAddresses_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<bool>("isPublic");
    QTest::newRow("internet") << u"8.8.8.8"_s << true;
    QTest::newRow("172.32") << u"172.32.0.1"_s << true;
    QTest::newRow("home") << u"192.168.1.20"_s << false;
    QTest::newRow("10") << u"10.1.2.3"_s << false;
    QTest::newRow("172.16") << u"172.16.5.4"_s << false;
    QTest::newRow("carrier nat") << u"100.64.0.1"_s << false;
    QTest::newRow("loopback") << u"127.0.0.1"_s << false;
    QTest::newRow("link-local") << u"169.254.10.1"_s << false;
    QTest::newRow("zero") << u"0.0.0.0"_s << false;
    QTest::newRow("ipv6 internet") << u"2001:4860:4860::8888"_s << true;
    QTest::newRow("ipv6 mapped") << u"::ffff:8.8.8.8"_s << true;
    QTest::newRow("ipv6 loopback") << u"::1"_s << false;
    QTest::newRow("ipv6 link-local") << u"fe80::1"_s << false;
    QTest::newRow("ipv6 unique local") << u"fd12:3456::1"_s << false;
}

void TestDcc::publicAddresses()
{
    QFETCH(QString, address);
    QFETCH(bool, isPublic);
    QCOMPARE(Dcc::isPublic(QHostAddress(address)), isPublic);
}

void TestDcc::safeFileName_data()
{
    QTest::addColumn<QString>("offered");
    QTest::addColumn<QString>("safe");
    QTest::newRow("plain") << u"holiday.jpg"_s << u"holiday.jpg"_s;
    QTest::newRow("spaces and accents") << u"vacances d'été.jpg"_s << u"vacances d'été.jpg"_s;
    QTest::newRow("emoji") << u"party 🎉.png"_s << u"party 🎉.png"_s;
    QTest::newRow("up the tree") << u"../../etc/passwd"_s << u"passwd"_s;
    QTest::newRow("windows path") << u"C:\\Windows\\System32\\evil.dll"_s << u"evil.dll"_s;
    QTest::newRow("mixed separators") << u"..\\../x.txt"_s << u"x.txt"_s;
    QTest::newRow("hidden") << u".bashrc"_s << u"bashrc"_s;
    QTest::newRow("disguised extension") << u"photo\u202Egpj.exe"_s << u"photogpj.exe"_s;
    QTest::newRow("zero width") << u"in\u200Bvisible.txt"_s << u"invisible.txt"_s;
    QTest::newRow("forbidden characters") << u"a<b>c:d\"e|f?g*h.txt"_s << u"a_b_c_d_e_f_g_h.txt"_s;
    QTest::newRow("control codes") << u"\u0002bold\u0002 \u000304red.txt"_s << u"bold 04red.txt"_s;
    QTest::newRow("tab") << u"tab\there.txt"_s << u"tabhere.txt"_s;
    QTest::newRow("no-break space") << u"a\u00A0b.txt"_s << u"a b.txt"_s;
    QTest::newRow("dots at the end") << u"trailing. . ."_s << u"trailing"_s;
    QTest::newRow("reserved") << u"con.txt"_s << u"_con.txt"_s;
    QTest::newRow("reserved, upper case") << u"NUL"_s << u"_NUL"_s;
    QTest::newRow("reserved port") << u"com1.tar.gz"_s << u"_com1.tar.gz"_s;
    QTest::newRow("reserved superscript") << u"LPT\u00B9.txt"_s << u"_LPT\u00B9.txt"_s;
    QTest::newRow("not reserved") << u"console.txt"_s << u"console.txt"_s;
    QTest::newRow("empty") << QString() << u"file"_s;
    QTest::newRow("dots") << u"..."_s << u"file"_s;
    QTest::newRow("folder") << u"dir/"_s << u"file"_s;
}

void TestDcc::safeFileName()
{
    QFETCH(QString, offered);
    QFETCH(QString, safe);
    QCOMPARE(Dcc::safeFileName(offered), safe);
}

void TestDcc::freePath()
{
    // Long names are cut, keeping the extension
    const QString longName = Dcc::safeFileName(QString(300, u'a') + u".txt"_s);
    QCOMPARE(longName.size(), 180);
    QVERIFY(longName.endsWith(u"aaa.txt"_s));

    QCOMPARE(Dcc::numberedName(u"a.txt"_s, 1), u"a.txt"_s);
    QCOMPARE(Dcc::numberedName(u"a.txt"_s, 2), u"a (2).txt"_s);
    QCOMPARE(Dcc::numberedName(u"backup.tar.gz"_s, 3), u"backup (3).tar.gz"_s);
    QCOMPARE(Dcc::numberedName(u"README"_s, 2), u"README (2)"_s);
    QCOMPARE(Dcc::numberedName(u"100%2 done.txt"_s, 2), u"100%2 done (2).txt"_s);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QCOMPARE(Dcc::freePath(dir.path(), u"a.txt"_s), dir.filePath(u"a.txt"_s));
    QVERIFY(writeFile(dir.filePath(u"a.txt"_s), "x"));
    QCOMPARE(Dcc::freePath(dir.path(), u"a.txt"_s), dir.filePath(u"a (2).txt"_s));
    // A part being received takes the name too
    QVERIFY(writeFile(Dcc::partPath(dir.filePath(u"a (2).txt"_s)), "x"));
    QCOMPARE(Dcc::freePath(dir.path(), u"a.txt"_s), dir.filePath(u"a (3).txt"_s));
    QCOMPARE(Dcc::freePath(dir.path(), u"a.txt"_s, {dir.filePath(u"A (3).TXT"_s)}), dir.filePath(u"a (4).txt"_s));
}

void TestDcc::formatSize()
{
    const QLocale locale;
    QCOMPARE(Dcc::formatSize(0), u"0 bytes"_s);
    QCOMPARE(Dcc::formatSize(1), u"1 byte"_s);
    QCOMPARE(Dcc::formatSize(1023), u"1023 bytes"_s);
    QCOMPARE(Dcc::formatSize(1024), locale.toString(1.0, 'f', 1) + u" KB"_s);
    QCOMPARE(Dcc::formatSize(2411724), locale.toString(2.3, 'f', 1) + u" MB"_s);
    QCOMPARE(Dcc::formatSize(150LL * 1024 * 1024), u"150 MB"_s);
    QCOMPARE(Dcc::formatSize(5LL * 1024 * 1024 * 1024), locale.toString(5.0, 'f', 1) + u" GB"_s);
}

// ---------------------------------------------------------------------------
// Transfers between two ends
// ---------------------------------------------------------------------------

void TestDcc::sendFile_data()
{
    QTest::addColumn<bool>("passive");
    QTest::addColumn<int>("size");
    QTest::addColumn<int>("partial"); // already received
    QTest::newRow("active") << false << 3000000 << 0;
    QTest::newRow("passive") << true << 3000000 << 0;
    QTest::newRow("active, resumed") << false << 3000000 << 1000000;
    QTest::newRow("passive, resumed") << true << 3000000 << 1000000;
    QTest::newRow("empty file") << false << 0 << 0;
    QTest::newRow("one byte") << true << 1 << 0;
}

void TestDcc::sendFile()
{
    QFETCH(bool, passive);
    QFETCH(int, size);
    QFETCH(int, partial);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray data = content(size);
    const QString source = dir.filePath(u"source file.bin"_s);
    QVERIFY(writeFile(source, data));
    const QString destination = dir.filePath(u"received.bin"_s);
    if (partial > 0)
        QVERIFY(writeFile(Dcc::partPath(destination), data.left(partial)));

    DccTransfer sender(u"bob"_s, source, nullptr);
    sender.setPassive(passive);
    QCOMPARE(sender.state(), DccTransfer::Waiting);
    std::unique_ptr<DccTransfer> receiver;
    wire(&sender, receiver, [&](DccTransfer *offer) {
        QCOMPARE(offer->state(), DccTransfer::Offered);
        QCOMPARE(offer->isPassive(), passive);
        offer->setDestination(destination, partial);
        offer->start(local());
    });
    sender.start(local());

    QTRY_VERIFY_WITH_TIMEOUT(receiver && receiver->isFinished() && sender.isFinished(), 20000);
    QCOMPARE(receiver->error(), QString());
    QCOMPARE(sender.error(), QString());
    QCOMPARE(receiver->state(), DccTransfer::Done);
    QCOMPARE(sender.state(), DccTransfer::Done);
    QCOMPARE(receiver->fileName(), u"source file.bin"_s);
    QCOMPARE(receiver->size(), qint64(size));
    QCOMPARE(receiver->position(), qint64(size));
    QCOMPARE(receiver->resumedFrom(), qint64(partial));
    QCOMPARE(sender.resumedFrom(), qint64(partial));
    QCOMPARE(receiver->peer(), u"127.0.0.1"_s);
    QCOMPARE(receiver->filePath(), destination);
    QVERIFY(readFile(destination) == data);
    QVERIFY(!QFile::exists(Dcc::partPath(destination)));
}

void TestDcc::moreThanAnnounced()
{
    QTemporaryDir dir;
    RawSender peer;
    DccTransfer receiver(Dcc::parse(peer.offer(u"f.bin"_s, 1000)), u"bob"_s, nullptr);
    const QString destination = dir.filePath(u"f.bin"_s);
    receiver.setDestination(destination, 0);
    receiver.start(local());
    QTRY_VERIFY(peer.socket);
    const QByteArray data = content(1500);
    peer.socket->write(data);
    QTRY_COMPARE(receiver.state(), DccTransfer::Done);
    QCOMPARE(readFile(destination), data.left(1000));
    // Acknowledged: what it has of the file, 4 bytes at a time
    QTRY_COMPARE(peer.lastAck(), 1000u);
    QCOMPARE(peer.acks.size() % 4, 0);
}

void TestDcc::unknownSize()
{
    QTemporaryDir dir;
    RawSender peer;
    const Dcc::Request offer = Dcc::parse(peer.offer(u"f.bin"_s, -1));
    QCOMPARE(offer.size, qint64(-1));
    DccTransfer receiver(offer, u"bob"_s, nullptr);
    const QString destination = dir.filePath(u"f.bin"_s);
    receiver.setDestination(destination, 0);
    receiver.start(local());
    QTRY_VERIFY(peer.socket);
    const QByteArray data = content(777);
    peer.socket->write(data);
    peer.socket->disconnectFromHost();
    // Its end is the end of the connection
    QTRY_COMPARE(receiver.state(), DccTransfer::Done);
    QCOMPARE(readFile(destination), data);
}

void TestDcc::closedBeforeTheEnd()
{
    QTemporaryDir dir;
    RawSender peer;
    DccTransfer receiver(Dcc::parse(peer.offer(u"f.bin"_s, 1000)), u"bob"_s, nullptr);
    const QString destination = dir.filePath(u"f.bin"_s);
    receiver.setDestination(destination, 0);
    receiver.start(local());
    QTRY_VERIFY(peer.socket);
    const QByteArray data = content(400);
    peer.socket->write(data);
    QTRY_COMPARE(receiver.position(), qint64(400));
    peer.socket->disconnectFromHost();
    QTRY_COMPARE(receiver.state(), DccTransfer::Failed);
    QVERIFY(receiver.error().contains(u"bob closed the connection"_s));
    // Kept, to be resumed
    QVERIFY(!QFile::exists(destination));
    QCOMPARE(readFile(Dcc::partPath(destination)), data);
}

void TestDcc::cancelledMidway()
{
    QTemporaryDir dir;
    RawSender peer;
    DccTransfer receiver(Dcc::parse(peer.offer(u"f.bin"_s, 1000)), u"bob"_s, nullptr);
    const QString destination = dir.filePath(u"f.bin"_s);
    receiver.setDestination(destination, 0);
    receiver.start(local());
    QTRY_VERIFY(peer.socket);
    const QByteArray data = content(400);
    peer.socket->write(data);
    QTRY_COMPARE(receiver.position(), qint64(400));
    receiver.cancel();
    QCOMPARE(receiver.state(), DccTransfer::Cancelled);
    QCOMPARE(receiver.error(), QString());
    QTRY_COMPARE(peer.socket->state(), QAbstractSocket::UnconnectedState);
    QCOMPARE(readFile(Dcc::partPath(destination)), data);

    // Declined before it started: nothing on disk
    RawSender other;
    DccTransfer offer(Dcc::parse(other.offer(u"g.bin"_s, 10)), u"bob"_s, nullptr);
    QSignalSpy reply(&offer, &DccTransfer::ctcpReplyRequested);
    offer.setDestination(dir.filePath(u"g.bin"_s), 0);
    offer.cancel();
    QCOMPARE(offer.state(), DccTransfer::Cancelled);
    QCOMPARE(reply.size(), 1);
    QCOMPARE(reply.at(0).at(0).toString(), u"REJECT SEND g.bin"_s);
    QVERIFY(!QFile::exists(Dcc::partPath(dir.filePath(u"g.bin"_s))));
}

void TestDcc::receiverWithoutAcks()
{
    QTemporaryDir dir;
    const QByteArray data = content(200000);
    const QString source = dir.filePath(u"s.bin"_s);
    QVERIFY(writeFile(source, data));
    DccTransfer sender(u"bob"_s, source, nullptr);
    QSignalSpy offers(&sender, &DccTransfer::ctcpRequested);
    sender.start(local());
    QCOMPARE(offers.size(), 1);
    const Dcc::Request offer = Dcc::parse(offers.at(0).at(0).toString());
    QCOMPARE(offer.size, qint64(data.size()));

    // It reads everything, says nothing, and leaves
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, offer.port);
    QByteArray got;
    connect(&client, &QTcpSocket::readyRead, this, [&] { got += client.readAll(); });
    QTRY_COMPARE_WITH_TIMEOUT(got.size(), data.size(), 10000);
    client.disconnectFromHost();
    QTRY_COMPARE(sender.state(), DccTransfer::Done);
    QVERIFY(got == data);
}

void TestDcc::receiverLeavesEarly()
{
    QTemporaryDir dir;
    const QString source = dir.filePath(u"s.bin"_s);
    QVERIFY(writeFile(source, content(5000000)));
    DccTransfer sender(u"bob"_s, source, nullptr);
    QSignalSpy offers(&sender, &DccTransfer::ctcpRequested);
    sender.start(local());
    const Dcc::Request offer = Dcc::parse(offers.at(0).at(0).toString());

    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, offer.port);
    QTRY_VERIFY(client.bytesAvailable() >= 1000);
    // It acknowledges a part, then leaves (as when its user cancels)
    const quint32 ack = qToBigEndian(quint32(1000));
    client.write(reinterpret_cast<const char *>(&ack), 4);
    QTRY_COMPARE(sender.position(), qint64(1000));
    client.disconnectFromHost();
    QTRY_COMPARE(sender.state(), DccTransfer::Failed);
}

void TestDcc::cannotConnect()
{
    // A port where nobody listens
    QTcpServer gone;
    QVERIFY(gone.listen(QHostAddress::LocalHost));
    const quint16 port = gone.serverPort();
    gone.close();

    QTemporaryDir dir;
    DccTransfer receiver(Dcc::parse(Dcc::sendOffer(u"f.bin"_s, QHostAddress(QHostAddress::LocalHost), port, 10)),
                         u"bob"_s, nullptr);
    receiver.setDestination(dir.filePath(u"f.bin"_s), 0);
    receiver.start(local());
    QTRY_COMPARE_WITH_TIMEOUT(receiver.state(), DccTransfer::Failed, 10000);
#ifdef Q_OS_MACOS
    // macOS may tell the refusal only once the connection seems open
    QVERIFY2(receiver.error().startsWith(u"Cannot connect to 127.0.0.1"_s)
                 || receiver.error() == u"Connection refused"_s,
             qPrintable(receiver.error()));
#else
    QVERIFY2(receiver.error().startsWith(u"Cannot connect to 127.0.0.1"_s), qPrintable(receiver.error()));
#endif
    QVERIFY(!QFile::exists(Dcc::partPath(dir.filePath(u"f.bin"_s))));

    // An offer without an address to connect to
    DccTransfer nowhere(Dcc::parse(u"SEND f.bin 0 5000 10"_s), u"bob"_s, nullptr);
    nowhere.setDestination(dir.filePath(u"g.bin"_s), 0);
    nowhere.start(local());
    QCOMPARE(nowhere.state(), DccTransfer::Failed);
}

void TestDcc::missingFile()
{
    QTemporaryDir dir;
    DccTransfer sender(u"bob"_s, dir.filePath(u"not here.bin"_s), nullptr);
    QSignalSpy offers(&sender, &DccTransfer::ctcpRequested);
    sender.start(local());
    QCOMPARE(sender.state(), DccTransfer::Failed);
    QVERIFY(sender.error().startsWith(u"Cannot read"_s));
    QCOMPARE(offers.size(), 0);
}

void TestDcc::declined()
{
    QTemporaryDir dir;
    const QString source = dir.filePath(u"s.bin"_s);
    QVERIFY(writeFile(source, "abc"));
    DccTransfer sender(u"bob"_s, source, nullptr);
    sender.start(local());
    QCOMPARE(sender.state(), DccTransfer::Waiting);
    sender.rejected();
    QCOMPARE(sender.state(), DccTransfer::Cancelled);
    QCOMPARE(sender.error(), u"bob declined."_s);
}

void TestDcc::answers()
{
    QTemporaryDir dir;
    const QString source = dir.filePath(u"s.bin"_s);
    QVERIFY(writeFile(source, content(5000)));
    DccTransfer sender(u"bob"_s, source, nullptr);
    QSignalSpy said(&sender, &DccTransfer::ctcpRequested);
    sender.start(local());
    const quint16 port = Dcc::parse(said.at(0).at(0).toString()).port;
    QVERIFY(port != 0);

    // A RESUME for our port, and no other
    QVERIFY(sender.matches(Dcc::parse(u"RESUME s.bin %1 1000"_s.arg(port))));
    QVERIFY(!sender.matches(Dcc::parse(u"RESUME s.bin %1 1000"_s.arg(port + 1))));
    QVERIFY(!sender.matches(Dcc::parse(u"ACCEPT s.bin %1 1000"_s.arg(port))));
    QVERIFY(!sender.matches(Dcc::parse(u"SEND s.bin 2130706433 %1 5000 1"_s.arg(port))));
    // mIRC names the file "file.ext" in RESUME: the port is what counts
    sender.handleAnswer(Dcc::parse(u"RESUME file.ext %1 99999"_s.arg(port)));
    QCOMPARE(said.size(), 2);
    QCOMPARE(said.at(1).at(0).toString(), u"ACCEPT file.ext %1 5000"_s.arg(port));
    QCOMPARE(sender.resumedFrom(), qint64(5000));

    // A passive offer: its token
    DccTransfer passive(u"bob"_s, source, nullptr);
    passive.setPassive(true);
    QSignalSpy passiveSaid(&passive, &DccTransfer::ctcpRequested);
    passive.start(local());
    const Dcc::Request offer = Dcc::parse(passiveSaid.at(0).at(0).toString());
    QVERIFY(offer.isPassive());
    QVERIFY(!offer.token.isEmpty());
    QVERIFY(passive.matches(Dcc::parse(u"SEND s.bin 2130706433 4000 5000 %1"_s.arg(offer.token))));
    QVERIFY(!passive.matches(Dcc::parse(u"SEND s.bin 2130706433 4000 5000 %1"_s.arg(offer.token + u'0'))));
    QVERIFY(!passive.matches(Dcc::parse(u"CHAT chat 2130706433 4000 %1"_s.arg(offer.token))));
    QVERIFY(passive.matches(Dcc::parse(u"RESUME s.bin 0 10 %1"_s.arg(offer.token))));
}

void TestDcc::chat_data()
{
    QTest::addColumn<bool>("passive");
    QTest::newRow("active") << false;
    QTest::newRow("passive") << true;
}

void TestDcc::chat()
{
    QFETCH(bool, passive);
    DccTransfer offerer(u"bob"_s, QString(), nullptr);
    QVERIFY(offerer.isChat());
    offerer.setPassive(passive);
    std::unique_ptr<DccTransfer> offered;
    wire(&offerer, offered, [&](DccTransfer *offer) {
        QVERIFY(offer->isChat());
        offer->start(local());
    });
    offerer.start(local());
    QTRY_VERIFY(offered && offered->state() == DccTransfer::Active && offerer.state() == DccTransfer::Active);

    QSignalSpy theirs(offered.get(), &DccTransfer::lineReceived);
    QSignalSpy ours(&offerer, &DccTransfer::lineReceived);
    QVERIFY(offerer.sendLine(u"héllo 👋"_s, false));
    QVERIFY(offered->sendLine(u"waves"_s, true));
    QTRY_COMPARE(theirs.size(), 1);
    QTRY_COMPARE(ours.size(), 1);
    QCOMPARE(theirs.at(0).at(0).toString(), u"héllo 👋"_s);
    QCOMPARE(theirs.at(0).at(1).toBool(), false);
    QCOMPARE(ours.at(0).at(0).toString(), u"waves"_s);
    QCOMPARE(ours.at(0).at(1).toBool(), true);

    // One leaves: closed for the other
    offerer.cancel();
    QCOMPARE(offerer.state(), DccTransfer::Cancelled);
    QTRY_COMPARE(offered->state(), DccTransfer::Done);
    QVERIFY(!offered->sendLine(u"anyone?"_s, false));
}

void TestDcc::chatLines()
{
    RawSender peer;
    DccTransfer chat(Dcc::parse(u"CHAT chat 2130706433 %1"_s.arg(peer.server.serverPort())), u"bob"_s, nullptr);
    chat.start(local());
    QTRY_VERIFY(peer.socket);
    QTRY_COMPARE(chat.state(), DccTransfer::Active);
    QSignalSpy lines(&chat, &DccTransfer::lineReceived);
    // Latin-1 from an older client, a CTCP request, an empty line, a line
    // in two pieces, and one far too long
    peer.socket->write("caf\xe9\r\n\x01VERSION\x01\n\nin two");
    QTRY_COMPARE(lines.size(), 1);
    peer.socket->write(" pieces\n" + QByteArray(DccTransfer::MaxLine + 10, 'x'));
    QTRY_COMPARE(lines.size(), 3);
    QCOMPARE(lines.at(0).at(0).toString(), u"café"_s);
    QCOMPARE(lines.at(1).at(0).toString(), u"in two pieces"_s);
    QCOMPARE(lines.at(2).at(0).toString().size(), DccTransfer::MaxLine);

    QVERIFY(chat.sendLine(u"ok"_s, false));
    QVERIFY(chat.sendLine(u"nods"_s, true));
    QTRY_VERIFY(peer.acks.contains("ok\n\x01" "ACTION nods\x01\n"));
}

QTEST_GUILESS_MAIN(TestDcc)
#include "tst_dcc.moc"
