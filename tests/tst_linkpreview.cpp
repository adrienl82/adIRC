// SPDX-License-Identifier: GPL-3.0-or-later
#include "linkpreviewer.h"

#include <QBuffer>
#include <QImage>
#include <QImageWriter>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

// A web server for the tests: an answer for each path, and what was asked
class WebServer : public QObject
{
public:
    struct Answer
    {
        QByteArray status = "200 OK";
        QList<QByteArray> headers; // "Name: value"
        QByteArray body;
        qint64 length = -1;    // the Content-Length said, when it is not the body's
        bool hang = false;     // answers nothing
        bool keepOpen = false; // leaves the connection open after the body
    };

    struct Request
    {
        QByteArray path;
        QByteArray head; // the request line and the headers
    };

    WebServer()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, &WebServer::accept);
    }

    bool listening() const { return m_server.isListening(); }

    QString url(const QByteArray &path) const
    {
        return u"http://127.0.0.1:%1%2"_s.arg(m_server.serverPort()).arg(QString::fromLatin1(path));
    }

    QByteArray headOf(const QByteArray &path) const
    {
        for (const Request &r : requests) {
            if (r.path == path)
                return r.head;
        }
        return {};
    }

    int count(const QByteArray &path) const
    {
        return int(std::count_if(requests.cbegin(), requests.cend(), [&](const Request &r) { return r.path == path; }));
    }

    QHash<QByteArray, Answer> answers;
    QList<Request> requests;
    // Connections the client closed before the end of what was said
    int closedEarly = 0;

private:
    void accept()
    {
        while (QTcpSocket *socket = m_server.nextPendingConnection()) {
            auto received = std::make_shared<QByteArray>();
            auto answered = std::make_shared<bool>(false);
            auto closing = std::make_shared<bool>(false);
            connect(socket, &QTcpSocket::readyRead, this, [=, this] {
                received->append(socket->readAll());
                const qsizetype end = received->indexOf("\r\n\r\n");
                if (end < 0 || *answered)
                    return;
                *answered = true;
                const QByteArray head = received->left(end);
                const QByteArray path = head.split(' ').value(1);
                requests.append({path, head});
                Answer a = answers.value(path);
                if (!answers.contains(path)) {
                    a.status = "404 Not Found";
                    a.headers = {"Content-Type: text/html"};
                    a.body = "<title>Not here</title>";
                }
                if (a.hang)
                    return;
                QByteArray out = "HTTP/1.1 " + a.status + "\r\n";
                for (const QByteArray &h : std::as_const(a.headers))
                    out += h + "\r\n";
                out += "Content-Length: " + QByteArray::number(a.length >= 0 ? a.length : a.body.size()) + "\r\n";
                out += "Connection: close\r\n\r\n";
                out += a.body;
                socket->write(out);
                if (!a.keepOpen) {
                    *closing = true;
                    socket->disconnectFromHost();
                }
            });
            connect(socket, &QTcpSocket::disconnected, this, [=, this] {
                if (*answered && !*closing)
                    ++closedEarly;
                socket->deleteLater();
            });
        }
    }

    QTcpServer m_server;
};

QByteArray png(int width, int height, const char *format = "PNG")
{
    QImage picture(width, height, QImage::Format_RGB32);
    picture.fill(QColor(0x33, 0x66, 0x99));
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    picture.save(&buffer, format);
    return buffer.data();
}

WebServer::Answer htmlAnswer(const QByteArray &body, const QByteArray &contentType = "text/html; charset=utf-8")
{
    WebServer::Answer a;
    a.headers = {"Content-Type: " + contentType};
    a.body = body;
    return a;
}

WebServer::Answer imageAnswer(const QByteArray &body, const QByteArray &type = "image/png")
{
    WebServer::Answer a;
    a.headers = {"Content-Type: " + type};
    a.body = body;
    return a;
}

WebServer::Answer redirectAnswer(const QByteArray &to)
{
    WebServer::Answer a;
    a.status = "302 Found";
    a.headers = {"Location: " + to, "Content-Type: text/html"};
    a.body = "moved";
    return a;
}

} // namespace

class TestLinkPreview : public QObject
{
    Q_OBJECT

    static QString stateOf(const LinkPreviewer &p, const QString &url)
    {
        return p.preview(url).value(u"state"_s).toString();
    }

private slots:
    void htmlText_data()
    {
        QTest::addColumn<QString>("html");
        QTest::addColumn<QString>("text");

        QTest::newRow("plain") << u"Hello"_s << u"Hello"_s;
        QTest::newRow("escapes") << u"A &amp; B &lt;b&gt; &quot;q&quot; &apos;a&apos;"_s << u"A & B <b> \"q\" 'a'"_s;
        QTest::newRow("accents") << u"Caf&eacute; &#233; &#xE9; &#XE9; &Eacute;"_s << u"Café é é é É"_s;
        QTest::newRow("punctuation") << u"&hellip;&mdash;&rsquo;&euro;&oelig;&laquo;&raquo;"_s
                                     << u"…—’€œ«»"_s;
        QTest::newRow("spaces") << u"  many \n  spaces\t&nbsp;"_s << u"many spaces"_s;
        QTest::newRow("unknown") << u"&unknown; &amp AT&T"_s << u"&unknown; &amp AT&T"_s;
        QTest::newRow("invalid numbers") << u"&#0;&#x110000;&#xD800;"_s << u"&#0;&#x110000;&#xD800;"_s;
        QTest::newRow("controls") << u"a&#9;b&#10;c\u0001d"_s << u"a b c d"_s;
    }

    void htmlText()
    {
        QFETCH(QString, html);
        QFETCH(QString, text);
        QCOMPARE(LinkPreview::htmlText(html), text);
    }

    void parsePage_data()
    {
        QTest::addColumn<QByteArray>("page");
        QTest::addColumn<QByteArray>("charset");
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("description");
        QTest::addColumn<QString>("site");
        QTest::addColumn<QString>("image");

        QTest::newRow("open graph")
            << QByteArray("<!DOCTYPE html><html><head><title>Other</title>"
                          "<meta property=\"og:title\" content=\"The &amp; Title\">"
                          "<meta property=\"og:description\" content=\"Some  text\">"
                          "<meta property=\"og:site_name\" content=\"Example\">"
                          "<meta property=\"og:image\" content=\"/img/og.png\"></head>"
                          "<body><meta property=\"og:title\" content=\"late\"></body>")
            << QByteArray() << u"https://www.example.org/a/b"_s << u"The & Title"_s << u"Some text"_s << u"Example"_s
            << u"https://www.example.org/img/og.png"_s;
        QTest::newRow("attributes") << QByteArray("<meta content='Single' property=og:title>"
                                                  "<meta name=\"description\" content=Unquoted/>")
                                    << QByteArray() << u"https://example.org/"_s << u"Single"_s << u"Unquoted/"_s
                                    << u"example.org"_s << QString();
        QTest::newRow("twitter") << QByteArray("<meta name=\"twitter:title\" content=\"T\">"
                                               "<meta name=\"twitter:description\" content=\"D\">"
                                               "<meta name=\"twitter:image\" content=\"//cdn.example.net/i.jpg\">")
                                 << QByteArray() << u"http://www.example.org/"_s << u"T"_s << u"D"_s
                                 << u"example.org"_s << u"http://cdn.example.net/i.jpg"_s;
        QTest::newRow("title") << QByteArray("<html><head><title>\n  Hello\n  World  </title>")
                               << QByteArray() << u"https://example.org/"_s << u"Hello World"_s << QString()
                               << u"example.org"_s << QString();
        QTest::newRow("comments and scripts")
            << QByteArray("<head><!-- <meta property=\"og:title\" content=\"comment\"> -->"
                          "<script>var s = '<meta property=\"og:title\" content=\"script\">';</script>"
                          "<style>/* <title>style</title> */</style>"
                          "<meta property=\"og:title\" content=\"real\"></head>")
            << QByteArray() << u"https://example.org/"_s << u"real"_s << QString() << u"example.org"_s << QString();
        QTest::newRow("not the body") << QByteArray("<head></head><body><title>body</title>") << QByteArray()
                                      << u"https://example.org/"_s << QString() << QString() << u"example.org"_s
                                      << QString();
        QTest::newRow("the first") << QByteArray("<meta property=\"og:title\" content=\"first\">"
                                                 "<meta property=\"og:title\" content=\"second\">")
                                   << QByteArray() << u"https://example.org/"_s << u"first"_s << QString()
                                   << u"example.org"_s << QString();
        QTest::newRow("base") << QByteArray("<base href=\"https://static.example.org/x/\">"
                                            "<meta property=\"og:image\" content=\"i.png\">")
                              << QByteArray() << u"https://example.org/page"_s << QString() << QString()
                              << u"example.org"_s << u"https://static.example.org/x/i.png"_s;
        QTest::newRow("not a web image")
            << QByteArray("<meta property=\"og:image\" content=\"javascript:alert(1)\">"
                          "<meta name=\"twitter:image\" content=\"data:image/png;base64,AA\">")
                                         << QByteArray() << u"https://example.org/"_s << QString() << QString()
                                         << u"example.org"_s << QString();
        QTest::newRow("secure url")
            << QByteArray("<meta property=\"og:image\" content=\"http://e.org/a.png\">"
                          "<meta property=\"og:image:secure_url\" content=\"https://e.org/a.png\">")
                                    << QByteArray() << u"https://example.org/"_s << QString() << QString()
                                    << u"example.org"_s << u"https://e.org/a.png"_s;
        QTest::newRow("upper case") << QByteArray("<META PROPERTY=\"OG:TITLE\" CONTENT=\"Upper\">") << QByteArray()
                                    << u"https://example.org/"_s << u"Upper"_s << QString() << u"example.org"_s
                                    << QString();
        QTest::newRow("meta charset") << QByteArray("<meta charset=\"iso-8859-1\"><title>Caf\xe9 \x93q\x94</title>")
                                      << QByteArray() << u"https://example.org/"_s << u"Café “q”"_s << QString()
                                      << u"example.org"_s << QString();
        QTest::newRow("http-equiv") << QByteArray("<meta http-equiv=\"Content-Type\" "
                                                  "content=\"text/html; charset=windows-1252\"><title>\x80</title>")
                                    << QByteArray() << u"https://example.org/"_s << u"€"_s << QString()
                                    << u"example.org"_s << QString();
        QTest::newRow("the server's charset") << QByteArray("<meta charset=\"iso-8859-1\"><title>Caf\xc3\xa9</title>")
                                              << QByteArray("utf-8") << u"https://example.org/"_s << u"Café"_s
                                              << QString() << u"example.org"_s << QString();
        QTest::newRow("utf-8") << QByteArray("<title>Caf\xc3\xa9</title>") << QByteArray()
                               << u"https://example.org/"_s << u"Café"_s << QString() << u"example.org"_s << QString();
        QTest::newRow("byte order mark") << QByteArray("\xEF\xBB\xBF<title>Caf\xc3\xa9</title>")
                                         << QByteArray("iso-8859-1") << u"https://example.org/"_s << u"Café"_s
                                         << QString() << u"example.org"_s << QString();
        QTest::newRow("long") << "<meta property=\"og:title\" content=\"" + QByteArray(400, 'a') + "\">"
                              << QByteArray() << u"https://example.org/"_s << QString(299, u'a') + u'…'
                              << QString() << u"example.org"_s << QString();
    }

    void parsePage()
    {
        QFETCH(QByteArray, page);
        QFETCH(QByteArray, charset);
        QFETCH(QString, url);
        QFETCH(QString, title);
        QFETCH(QString, description);
        QFETCH(QString, site);
        QFETCH(QString, image);

        const LinkPreview::Page p = LinkPreview::parsePage(page, charset, QUrl(url));
        QCOMPARE(p.title, title);
        QCOMPARE(p.description, description);
        QCOMPARE(p.site, site);
        QCOMPARE(p.image.toString(), image);
    }

    void localHosts_data()
    {
        QTest::addColumn<QString>("host");
        QTest::addColumn<bool>("local");

        for (const char *host : {"localhost", "LOCALHOST.", "foo.localhost", "router", "printer.local", "nas.lan",
                                 "box.home.arpa", "127.0.0.1", "127.1.2.3", "10.0.0.1", "100.64.0.1", "172.16.0.1",
                                 "172.31.255.255", "192.168.1.1", "169.254.1.1", "0.0.0.0", "::1", "[::1]", "::",
                                 "fe80::1", "fc00::1", "fd12:3456::1", "::ffff:127.0.0.1", "::ffff:192.168.0.1",
                                 "2130706433", "0x7f.1", ""}) {
            QTest::newRow(*host ? host : "(none)") << QString::fromLatin1(host) << true;
        }
        for (const char *host : {"example.org", "www.example.org", "8.8.8.8", "172.32.0.1", "192.169.0.1",
                                 "2001:4860:4860::8888", "::ffff:8.8.8.8", "deadbeef.cafe", "1.example"}) {
            QTest::newRow(host) << QString::fromLatin1(host) << false;
        }
    }

    void localHosts()
    {
        QFETCH(QString, host);
        QFETCH(bool, local);
        QCOMPARE(LinkPreview::isLocalHost(host), local);
    }

    void follows_data()
    {
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<bool>("followed");

        QTest::newRow("to https") << u"http://example.org/"_s << u"https://example.org/x"_s << true;
        QTest::newRow("another site") << u"https://example.org/"_s << u"https://example.net/x"_s << true;
        QTest::newRow("down to http") << u"https://example.org/"_s << u"http://example.org/x"_s << false;
        QTest::newRow("http to http") << u"http://example.org/"_s << u"http://example.net/"_s << true;
        QTest::newRow("ftp") << u"https://example.org/"_s << u"ftp://example.org/x"_s << false;
        QTest::newRow("file") << u"https://example.org/"_s << u"file:///etc/passwd"_s << false;
        QTest::newRow("no host") << u"https://example.org/"_s << u"https:///x"_s << false;
        QTest::newRow("onto this computer") << u"https://example.org/"_s << u"http://127.0.0.1:8080/"_s << false;
        QTest::newRow("onto localhost") << u"http://example.org/"_s << u"http://localhost/admin"_s << false;
        QTest::newRow("onto the network") << u"http://example.org/"_s << u"http://192.168.1.1/reboot"_s << false;
        QTest::newRow("onto a name") << u"http://example.org/"_s << u"http://router/"_s << false;
        QTest::newRow("local to local") << u"http://127.0.0.1:8080/"_s << u"http://localhost:9000/"_s << true;
        QTest::newRow("local to the web") << u"http://192.168.1.1/"_s << u"https://example.org/"_s << true;
    }

    void follows()
    {
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(bool, followed);
        QCOMPARE(LinkPreview::follows(QUrl(from), QUrl(to)), followed);
    }

    void thumbnail()
    {
        const QSize bounds = LinkPreviewer::PictureBounds;
        QSize original;
        QImage t = LinkPreview::thumbnail(png(1200, 630), bounds, &original);
        QCOMPARE(t.size(), QSize(640, 336));
        QCOMPARE(original, QSize(1200, 630));
        QCOMPARE(LinkPreview::thumbnail(png(800, 600), bounds).size(), QSize(640, 480));
        QCOMPARE(LinkPreview::thumbnail(png(500, 2000), bounds).size(), QSize(120, 480));
        QCOMPARE(LinkPreview::thumbnail(png(300, 200), bounds).size(), QSize(300, 200)); // not made larger
        QCOMPARE(t.pixelColor(10, 10), QColor(0x33, 0x66, 0x99));

        // Too many pixels, not an image, an SVG
        QVERIFY(LinkPreview::thumbnail(png(800, 600), bounds, nullptr, 100'000).isNull());
        QVERIFY(LinkPreview::thumbnail("not an image at all", bounds).isNull());
        QVERIFY(LinkPreview::thumbnail("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"100\">"
                                       "<rect width=\"100\" height=\"100\"/></svg>",
                                       bounds)
                    .isNull());

        // A JPEG is read at the size it is shown
        if (!QImageWriter::supportedImageFormats().contains("jpeg"))
            QSKIP("No JPEG support");
        QCOMPARE(LinkPreview::thumbnail(png(4000, 3000, "JPEG"), bounds).size(), QSize(640, 480));
    }

    // A page: its head, then its picture
    void page()
    {
        WebServer web;
        QVERIFY(web.listening());
        web.answers["/page.html"] =
            htmlAnswer("<html><head><title>Fallback</title><meta property=\"og:title\" content=\"A page\">"
                 "<meta property=\"og:description\" content=\"What it says\">"
                 "<meta property=\"og:image\" content=\"/og.png\"></head><body>text</body></html>");
        web.answers["/og.png"] = imageAnswer(png(1200, 630));

        LinkPreviewer p;
        QSignalSpy changed(&p, &LinkPreviewer::changed);
        const QString url = web.url("/page.html");
        QCOMPARE(stateOf(p, url), u"none"_s);
        p.load({url});
        QCOMPARE(stateOf(p, url), u"loading"_s);
        QTRY_COMPARE(stateOf(p, url), u"ready"_s);
        QVERIFY(changed.count() >= 2);
        QCOMPARE(p.revision() > 0, true);

        const QVariantMap info = p.preview(url);
        QCOMPARE(info.value(u"kind"_s).toString(), u"page"_s);
        QCOMPARE(info.value(u"title"_s).toString(), u"A page"_s);
        QCOMPARE(info.value(u"description"_s).toString(), u"What it says"_s);
        QCOMPARE(info.value(u"site"_s).toString(), u"127.0.0.1"_s);
        QCOMPARE(info.value(u"host"_s).toString(), u"127.0.0.1"_s);
        QCOMPARE(info.value(u"imageWidth"_s).toInt(), 640);
        QCOMPARE(info.value(u"imageHeight"_s).toInt(), 336);
        QVERIFY(info.value(u"largeImage"_s).toBool());
        const QString source = info.value(u"image"_s).toString();
        QVERIFY(source.startsWith(u"image://preview/"_s));
        QCOMPARE(LinkPreviewer::picture(source.mid(16)).size(), QSize(640, 336));
        QCOMPARE(PreviewImageProvider().requestImage(source.mid(16), nullptr, QSize(64, 64)).size(), QSize(64, 33));

        // What went with the requests: no cookie, no Referer, as adIRC
        QCOMPARE(web.count("/page.html"), 1);
        QCOMPARE(web.count("/og.png"), 1);
        const QByteArray head = web.headOf("/page.html").toLower();
        QVERIFY2(head.contains("user-agent: mozilla/5.0 (compatible; adirc"), head);
        QVERIFY(head.contains("accept: text/html"));
        QVERIFY(!head.contains("referer"));
        QVERIFY(!head.contains("cookie"));
        QVERIFY(web.headOf("/og.png").toLower().contains("accept: image/*"));

        // Asked again: from what is kept
        p.load({url});
        p.request(url);
        QCOMPARE(stateOf(p, url), u"ready"_s);
        QCOMPARE(web.count("/page.html"), 1);
    }

    void imagePreview()
    {
        WebServer web;
        web.answers["/photo.png"] = imageAnswer(png(800, 600));
        LinkPreviewer p;
        const QString url = web.url("/photo.png");
        p.request(url);
        QTRY_COMPARE(stateOf(p, url), u"ready"_s);
        const QVariantMap info = p.preview(url);
        QCOMPARE(info.value(u"kind"_s).toString(), u"image"_s);
        QCOMPARE(info.value(u"imageWidth"_s).toInt(), 640);
        QCOMPARE(info.value(u"imageHeight"_s).toInt(), 480);
        QCOMPARE(info.value(u"fileName"_s).toString(), u"photo.png"_s);
        QCOMPARE(info.value(u"type"_s).toString(), u"image/png"_s);
        QCOMPARE(info.value(u"size"_s).toLongLong(), qint64(png(800, 600).size()));
        QVERIFY(!info.value(u"sizeText"_s).toString().isEmpty());
    }

    // Any other file: what it is, not what it holds
    void file()
    {
        WebServer web;
        WebServer::Answer big;
        big.headers = {"Content-Type: application/pdf",
                       "Content-Disposition: attachment; filename=\"report 2026.pdf\""};
        big.body = QByteArray(64 * 1024, 'x');
        big.length = 50LL * 1024 * 1024;
        big.keepOpen = true;
        web.answers["/download?id=7"] = big;
        WebServer::Answer huge = big; // an image too large to be read
        huge.headers = {"Content-Type: image/jpeg"};
        huge.length = 20LL * 1024 * 1024;
        web.answers["/huge.jpg"] = huge;
        web.answers["/broken.png"] = imageAnswer("not a picture");
        web.answers["/drawing.svg"] = imageAnswer("<svg xmlns=\"http://www.w3.org/2000/svg\"/>", "image/svg+xml");

        LinkPreviewer p;
        const QString pdf = web.url("/download?id=7");
        const QString jpg = web.url("/huge.jpg");
        const QString broken = web.url("/broken.png");
        const QString svg = web.url("/drawing.svg");
        p.load({pdf, jpg, broken, svg});
        QTRY_COMPARE(stateOf(p, pdf), u"ready"_s);
        QTRY_COMPARE(stateOf(p, jpg), u"ready"_s);
        QTRY_COMPARE(stateOf(p, broken), u"ready"_s);
        QTRY_COMPARE(stateOf(p, svg), u"ready"_s);

        QVariantMap info = p.preview(pdf);
        QCOMPARE(info.value(u"kind"_s).toString(), u"file"_s);
        QCOMPARE(info.value(u"type"_s).toString(), u"application/pdf"_s);
        QCOMPARE(info.value(u"size"_s).toLongLong(), 50LL * 1024 * 1024);
        QCOMPARE(info.value(u"fileName"_s).toString(), u"report 2026.pdf"_s);
        QCOMPARE(info.value(u"image"_s).toString(), QString());
        info = p.preview(jpg);
        QCOMPARE(info.value(u"kind"_s).toString(), u"file"_s);
        QCOMPARE(info.value(u"type"_s).toString(), u"image/jpeg"_s);
        QCOMPARE(info.value(u"fileName"_s).toString(), u"huge.jpg"_s);
        for (const QString &url : {broken, svg}) {
            QCOMPARE(p.preview(url).value(u"kind"_s).toString(), u"file"_s);
            QCOMPARE(p.preview(url).value(u"image"_s).toString(), QString());
        }
        QCOMPARE(p.preview(svg).value(u"type"_s).toString(), u"image/svg+xml"_s);
        // Not downloaded: the connections were left before their end
        QTRY_COMPARE(web.closedEarly, 2);
    }

    // The head of a page is enough
    void pageHeadOnly()
    {
        WebServer web;
        WebServer::Answer endOfHead = htmlAnswer("<html><head><title>Short head</title></head><body>"
                                           + QByteArray(8192, 'x'));
        endOfHead.length = 1024 * 1024;
        endOfHead.keepOpen = true;
        web.answers["/head"] = endOfHead;
        // No end to its head: the first MiB
        WebServer::Answer endless =
            htmlAnswer("<html><head><title>Endless</title><script>" + QByteArray(1536 * 1024, 'x'));
        endless.length = 2 * 1024 * 1024;
        endless.keepOpen = true;
        web.answers["/endless"] = endless;

        LinkPreviewer p;
        p.load({web.url("/head"), web.url("/endless")});
        QTRY_COMPARE(stateOf(p, web.url("/head")), u"ready"_s);
        QTRY_COMPARE(stateOf(p, web.url("/endless")), u"ready"_s);
        QCOMPARE(p.preview(web.url("/head")).value(u"title"_s).toString(), u"Short head"_s);
        QCOMPARE(p.preview(web.url("/endless")).value(u"title"_s).toString(), u"Endless"_s);
        QTRY_COMPARE(web.closedEarly, 2);
    }

    void redirections()
    {
        WebServer web;
        web.answers["/old"] = redirectAnswer("/new");
        web.answers["/new"] = htmlAnswer("<title>Moved here</title>");
        web.answers["/loop"] = redirectAnswer("/loop");
        web.answers["/nowhere"] = redirectAnswer("ftp://127.0.0.1/file");

        LinkPreviewer p;
        p.load({web.url("/old"), web.url("/loop"), web.url("/nowhere")});
        QTRY_COMPARE(stateOf(p, web.url("/old")), u"ready"_s);
        QCOMPARE(p.preview(web.url("/old")).value(u"title"_s).toString(), u"Moved here"_s);
        QTRY_COMPARE(stateOf(p, web.url("/loop")), u"failed"_s);
        QCOMPARE(p.preview(web.url("/loop")).value(u"error"_s).toString(), u"Too many redirections"_s);
        QVERIFY(web.count("/loop") <= 6);
        QTRY_COMPARE(stateOf(p, web.url("/nowhere")), u"failed"_s);
        QCOMPARE(p.preview(web.url("/nowhere")).value(u"error"_s).toString(), u"Redirected to an unsafe address"_s);
    }

    void failures()
    {
        WebServer web;
        WebServer::Answer silent;
        silent.hang = true;
        web.answers["/silent"] = silent;
        WebServer::Answer error = htmlAnswer("<title>Oops</title>");
        error.status = "500 Internal Server Error";
        web.answers["/error"] = error;
        web.answers["/page.html"] =
            htmlAnswer("<title>The page</title><meta property=\"og:image\" content=\"/gone.png\">");

        LinkPreviewer p;
        p.setTimeout(300);
        const QString missing = web.url("/missing");
        p.load({missing, web.url("/error"), web.url("/silent"), web.url("/page.html")});
        QTRY_COMPARE(stateOf(p, missing), u"failed"_s);
        QCOMPARE(p.preview(missing).value(u"error"_s).toString(), u"The server answered 404"_s);
        QTRY_COMPARE(stateOf(p, web.url("/error")), u"failed"_s);
        QCOMPARE(p.preview(web.url("/error")).value(u"error"_s).toString(), u"The server answered 500"_s);
        QTRY_COMPARE(stateOf(p, web.url("/silent")), u"failed"_s);
        QCOMPARE(p.preview(web.url("/silent")).value(u"error"_s).toString(), u"The server did not answer"_s);
        // Its picture is missing: the page without it
        QTRY_COMPARE(stateOf(p, web.url("/page.html")), u"ready"_s);
        QCOMPARE(p.preview(web.url("/page.html")).value(u"title"_s).toString(), u"The page"_s);
        QCOMPARE(p.preview(web.url("/page.html")).value(u"image"_s).toString(), QString());
        QCOMPARE(web.count("/gone.png"), 1);

        // Shown again, it is not asked again; asked for again, it is
        p.request(missing);
        QCOMPARE(stateOf(p, missing), u"failed"_s);
        QCOMPARE(web.count("/missing"), 1);
        web.answers["/missing"] = htmlAnswer("<title>Back</title>");
        p.load({missing});
        QTRY_COMPARE(stateOf(p, missing), u"ready"_s);
        QCOMPARE(p.preview(missing).value(u"title"_s).toString(), u"Back"_s);
        QCOMPARE(web.count("/missing"), 2);

        // Nobody listens there (Windows takes a while to say so; macOS may
        // say nothing, until the wait ends)
        LinkPreviewer patient;
        const QString closed = u"http://127.0.0.1:1/x"_s;
        patient.load({closed});
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(patient, closed), u"failed"_s, 20000);
        const QString why = patient.preview(closed).value(u"error"_s).toString();
#ifdef Q_OS_MACOS
        QVERIFY2(why == u"The server could not be reached"_s || why == u"The server did not answer"_s,
                 qPrintable(why));
#else
        QCOMPARE(why, u"The server could not be reached"_s);
#endif
    }

    // Only the web, and nothing that could follow the user
    void notTheWeb()
    {
        LinkPreviewer p;
        for (const QString &url : {u"ftp://example.org/file"_s, u"file:///C:/Windows/win.ini"_s,
                                   u"javascript:alert(1)"_s, u"https:///nohost"_s, u"not a url"_s}) {
            p.load({url});
            QCOMPARE(stateOf(p, url), u"failed"_s);
            QCOMPARE(p.preview(url).value(u"error"_s).toString(), u"Only web pages and images can be previewed"_s);
        }
    }

    void noCookies()
    {
        WebServer web;
        WebServer::Answer cookie = htmlAnswer("<title>Cookie</title>");
        cookie.headers << "Set-Cookie: session=42; Path=/" << "Set-Cookie: other=1";
        web.answers["/cookie"] = cookie;
        web.answers["/page.html"] = htmlAnswer("<title>Page</title>");

        LinkPreviewer p;
        p.load({web.url("/cookie")});
        QTRY_COMPARE(stateOf(p, web.url("/cookie")), u"ready"_s);
        p.load({web.url("/page.html")});
        QTRY_COMPARE(stateOf(p, web.url("/page.html")), u"ready"_s);
        QVERIFY(!web.headOf("/page.html").toLower().contains("cookie"));
    }

    // Only so many are kept: the least recently asked for are forgotten
    void forgetting()
    {
        WebServer web;
        for (const char *path : {"/a", "/b", "/c"})
            web.answers[path] = htmlAnswer(QByteArray("<title>") + path + "</title>");
        web.answers["/1.png"] = imageAnswer(png(100, 100));
        web.answers["/2.png"] = imageAnswer(png(100, 100));

        LinkPreviewer p;
        p.setLimits(3, 1);
        for (const char *path : {"/a", "/b"}) {
            p.load({web.url(path)});
            QTRY_COMPARE(stateOf(p, web.url(path)), u"ready"_s);
        }
        p.request(web.url("/a")); // shown again: kept longer than /b
        p.load({web.url("/c")});
        QTRY_COMPARE(stateOf(p, web.url("/c")), u"ready"_s);
        QCOMPARE(stateOf(p, web.url("/a")), u"ready"_s);
        QCOMPARE(stateOf(p, web.url("/b")), u"ready"_s);

        p.load({web.url("/1.png")});
        QTRY_COMPARE(stateOf(p, web.url("/1.png")), u"ready"_s);
        const QString first = p.preview(web.url("/1.png")).value(u"image"_s).toString().mid(16);
        QVERIFY(!LinkPreviewer::picture(first).isNull());
        QCOMPARE(stateOf(p, web.url("/b")), u"none"_s); // four of them: the oldest went
        p.load({web.url("/2.png")});
        QTRY_COMPARE(stateOf(p, web.url("/2.png")), u"ready"_s);
        QCOMPARE(stateOf(p, web.url("/1.png")), u"none"_s); // one picture at most
        QVERIFY(LinkPreviewer::picture(first).isNull());

        // A card shown again asks for it: loaded again
        p.request(web.url("/1.png"));
        QTRY_COMPARE(stateOf(p, web.url("/1.png")), u"ready"_s);
        QCOMPARE(web.count("/1.png"), 2);
    }
};

QTEST_GUILESS_MAIN(TestLinkPreview)
#include "tst_linkpreview.moc"
