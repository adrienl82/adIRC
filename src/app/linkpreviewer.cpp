// SPDX-License-Identifier: GPL-3.0-or-later
#include "linkpreviewer.h"

#include "dcc.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QHostAddress>
#include <QImageReader>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QPromise>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

namespace {

// ---------------------------------------------------------------------------
// The head of a page
// ---------------------------------------------------------------------------

// The named entities of HTML 4, those met in titles and descriptions
const QHash<QString, char32_t> &entities()
{
    static const QHash<QString, char32_t> table = [] {
        QHash<QString, char32_t> t = {
            {QStringLiteral("amp"), U'&'},       {QStringLiteral("lt"), U'<'},        {QStringLiteral("gt"), U'>'},
            {QStringLiteral("quot"), U'"'},      {QStringLiteral("apos"), U'\''},     {QStringLiteral("OElig"), 0x152},
            {QStringLiteral("oelig"), 0x153},    {QStringLiteral("Scaron"), 0x160},   {QStringLiteral("scaron"), 0x161},
            {QStringLiteral("Yuml"), 0x178},     {QStringLiteral("fnof"), 0x192},     {QStringLiteral("circ"), 0x2C6},
            {QStringLiteral("tilde"), 0x2DC},    {QStringLiteral("ensp"), 0x2002},    {QStringLiteral("emsp"), 0x2003},
            {QStringLiteral("thinsp"), 0x2009},  {QStringLiteral("zwnj"), 0x200C},    {QStringLiteral("zwj"), 0x200D},
            {QStringLiteral("lrm"), 0x200E},     {QStringLiteral("rlm"), 0x200F},     {QStringLiteral("ndash"), 0x2013},
            {QStringLiteral("mdash"), 0x2014},   {QStringLiteral("lsquo"), 0x2018},   {QStringLiteral("rsquo"), 0x2019},
            {QStringLiteral("sbquo"), 0x201A},   {QStringLiteral("ldquo"), 0x201C},   {QStringLiteral("rdquo"), 0x201D},
            {QStringLiteral("bdquo"), 0x201E},   {QStringLiteral("dagger"), 0x2020},
            {QStringLiteral("Dagger"), 0x2021},  {QStringLiteral("bull"), 0x2022},
            {QStringLiteral("hellip"), 0x2026},  {QStringLiteral("permil"), 0x2030},
            {QStringLiteral("prime"), 0x2032},   {QStringLiteral("Prime"), 0x2033},
            {QStringLiteral("lsaquo"), 0x2039},
            {QStringLiteral("rsaquo"), 0x203A},  {QStringLiteral("euro"), 0x20AC},    {QStringLiteral("trade"), 0x2122},
            {QStringLiteral("larr"), 0x2190},    {QStringLiteral("rarr"), 0x2192},    {QStringLiteral("harr"), 0x2194},
            {QStringLiteral("hearts"), 0x2665},
        };
        // U+00A0 to U+00FF, in order
        static const char latin1[] =
            "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 "
            "acute micro para middot cedil sup1 ordm raquo frac14 frac12 frac34 iquest Agrave Aacute Acirc Atilde "
            "Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve Oacute "
            "Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig agrave aacute acirc atilde "
            "auml aring aelig ccedil egrave eacute ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute "
            "ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml";
        char32_t code = 0xA0;
        for (const QString &name : QString::fromLatin1(latin1).split(u' '))
            t.insert(name, code++);
        return t;
    }();
    return table;
}

QString shortened(const QString &text, qsizetype max)
{
    return text.size() > max ? text.left(max - 1).trimmed() + u'…' : text;
}

// As browsers do, Latin-1 is read as windows-1252: its quotes, dashes, €
// and œ between 0x80 and 0x9F
QString fromWindows1252(const QByteArray &data)
{
    static const char16_t high[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    };
    QString out(data.size(), Qt::Uninitialized);
    for (qsizetype i = 0; i < data.size(); ++i) {
        const uchar b = uchar(data.at(i));
        out[i] = b >= 0x80 && b < 0xA0 ? QChar(high[b - 0x80]) : QChar(b);
    }
    return out;
}

QString decodeText(const QByteArray &data, QByteArray charset)
{
    // A byte order mark says it all
    if (data.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(data.sliced(3));
    if (data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF")) {
        QStringDecoder decoder(data.startsWith("\xFF\xFE") ? QStringConverter::Utf16LE : QStringConverter::Utf16BE);
        return decoder(data.sliced(2));
    }
    charset = charset.trimmed().toLower();
    if (charset.isEmpty() || charset == "utf-8" || charset == "utf8")
        return QString::fromUtf8(data);
    static const QList<QByteArray> western = {"windows-1252", "cp1252",   "x-cp1252", "iso-8859-1", "iso8859-1",
                                              "iso_8859-1",   "latin1",   "l1",       "us-ascii",   "ascii"};
    if (western.contains(charset))
        return fromWindows1252(data);
    // The others, when Qt has ICU
    QStringDecoder decoder(charset.constData());
    if (decoder.isValid())
        return decoder(data);
    return QString::fromUtf8(data);
}

QByteArray charsetOf(const QString &contentType)
{
    static const QRegularExpression re(QStringLiteral(R"(charset\s*=\s*["']?([A-Za-z0-9._:-]+))"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(contentType);
    return match.hasMatch() ? match.captured(1).toLatin1() : QByteArray();
}

// The elements whose text holds no tags
const QStringList &rawText()
{
    static const QStringList names = {
        QStringLiteral("title"),    QStringLiteral("script"),   QStringLiteral("style"), QStringLiteral("noscript"),
        QStringLiteral("template"), QStringLiteral("textarea"), QStringLiteral("svg"),
    };
    return names;
}

// Whether it is the address of a web page or image: http or https
bool isWeb(const QUrl &url)
{
    const QString scheme = url.scheme().toLower();
    return url.isValid() && (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
           && !url.host().isEmpty();
}

// What makes the preview of a page, as written in its head
struct Head
{
    QHash<QString, QString> meta; // property or name (lowercase): content, the first one
    QString title;
    QString base;
    QByteArray charset; // <meta charset>, <meta http-equiv="Content-Type">
};

// The attributes of a tag from `i`, after its name: returns where the tag
// ends. Names in lowercase, values as written, the first of each name.
qsizetype readAttributes(QStringView s, qsizetype i, QHash<QString, QString> &attributes)
{
    const qsizetype n = s.size();
    while (i < n) {
        while (i < n && (s.at(i).isSpace() || s.at(i) == u'/'))
            ++i;
        if (i >= n)
            break;
        if (s.at(i) == u'>')
            return i + 1;
        const qsizetype nameStart = i;
        while (i < n && !s.at(i).isSpace() && s.at(i) != u'=' && s.at(i) != u'>' && s.at(i) != u'/')
            ++i;
        const QString name = s.sliced(nameStart, i - nameStart).toString().toLower();
        while (i < n && s.at(i).isSpace())
            ++i;
        QString value;
        if (i < n && s.at(i) == u'=') {
            ++i;
            while (i < n && s.at(i).isSpace())
                ++i;
            if (i < n && (s.at(i) == u'"' || s.at(i) == u'\'')) {
                const qsizetype end = s.indexOf(s.at(i), i + 1);
                const qsizetype stop = end < 0 ? n : end;
                value = s.sliced(i + 1, stop - i - 1).toString();
                i = end < 0 ? n : end + 1;
            } else {
                const qsizetype start = i;
                while (i < n && !s.at(i).isSpace() && s.at(i) != u'>')
                    ++i;
                value = s.sliced(start, i - start).toString();
            }
        }
        if (!name.isEmpty() && !attributes.contains(name))
            attributes.insert(name, value);
    }
    return n;
}

Head scanHead(QStringView s)
{
    Head head;
    bool titleSeen = false;
    qsizetype i = 0;
    while ((i = s.indexOf(u'<', i)) >= 0) {
        const QStringView rest = s.sliced(i);
        if (rest.startsWith(u"<!--")) {
            const qsizetype end = s.indexOf(u"-->", i + 4);
            if (end < 0)
                break;
            i = end + 3;
            continue;
        }
        if (rest.startsWith(u"<!") || rest.startsWith(u"<?")) { // <!DOCTYPE>, <?xml?>
            const qsizetype end = s.indexOf(u'>', i);
            if (end < 0)
                break;
            i = end + 1;
            continue;
        }
        const bool closing = rest.startsWith(u"</");
        qsizetype j = i + (closing ? 2 : 1);
        const qsizetype nameStart = j;
        while (j < s.size() && (s.at(j).isLetterOrNumber() || s.at(j) == u'-' || s.at(j) == u':'))
            ++j;
        if (j == nameStart || !s.at(nameStart).isLetter()) { // a "<" in the text
            ++i;
            continue;
        }
        const QString name = s.sliced(nameStart, j - nameStart).toString().toLower();
        if (closing) {
            if (name == QLatin1String("head"))
                break;
            const qsizetype end = s.indexOf(u'>', j);
            if (end < 0)
                break;
            i = end + 1;
            continue;
        }
        if (name == QLatin1String("body"))
            break;
        QHash<QString, QString> attributes;
        i = readAttributes(s, j, attributes);
        if (name == QLatin1String("meta")) {
            const QString content = attributes.value(QStringLiteral("content"));
            if (head.charset.isEmpty())
                head.charset = attributes.value(QStringLiteral("charset")).trimmed().toLatin1();
            const QString equiv = attributes.value(QStringLiteral("http-equiv")).trimmed();
            if (head.charset.isEmpty() && equiv.compare(u"content-type", Qt::CaseInsensitive) == 0)
                head.charset = charsetOf(content);
            QString key = attributes.value(QStringLiteral("property"));
            if (key.isEmpty())
                key = attributes.value(QStringLiteral("name"));
            key = key.trimmed().toLower();
            if (!key.isEmpty() && !head.meta.contains(key))
                head.meta.insert(key, content);
        } else if (name == QLatin1String("base")) {
            if (head.base.isEmpty())
                head.base = attributes.value(QStringLiteral("href"));
        } else if (rawText().contains(name)) {
            // On to their end
            const qsizetype end = s.indexOf(QString(QStringLiteral("</") + name), i, Qt::CaseInsensitive);
            if (name == QLatin1String("title") && !titleSeen) {
                head.title = LinkPreview::htmlText(s.sliced(i, (end < 0 ? s.size() : end) - i));
                titleSeen = true;
            }
            if (end < 0)
                break;
            i = end;
        }
    }
    return head;
}

// Whether the head of the page is in: what is after it is not needed
bool headEnds(const QByteArray &data, qsizetype &scanned)
{
    const QByteArray part = data.sliced(qMax<qsizetype>(0, scanned - 6)).toLower();
    scanned = data.size();
    return part.contains("</head") || part.contains("<body");
}

// ---------------------------------------------------------------------------
// The requests
// ---------------------------------------------------------------------------

// Neither keeps nor gives cookies: nothing follows the user from a preview
// to the next
class NoCookies : public QNetworkCookieJar
{
public:
    QList<QNetworkCookie> cookiesForUrl(const QUrl &) const override { return {}; }
    bool setCookiesFromUrl(const QList<QNetworkCookie> &, const QUrl &) override { return false; }
};

QByteArray userAgent()
{
    const QString version = QCoreApplication::applicationVersion();
    return QStringLiteral("Mozilla/5.0 (compatible; adIRC%1)")
        .arg(version.isEmpty() ? QString() : u'/' + version)
        .toUtf8();
}

QString fileNameOf(const QNetworkReply *reply, const QUrl &url)
{
    static const QRegularExpression extended(QStringLiteral(R"(filename\*\s*=\s*[^']*'[^']*'([^;\s]+))"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression plain(QStringLiteral(R"re(filename\s*=\s*(?:"([^"]*)"|([^;\s]+)))re"),
                                          QRegularExpression::CaseInsensitiveOption);
    const QString disposition = QString::fromUtf8(reply->rawHeader("Content-Disposition"));
    QString name;
    if (const auto match = extended.match(disposition); match.hasMatch())
        name = QUrl::fromPercentEncoding(match.captured(1).toLatin1());
    else if (const auto match = plain.match(disposition); match.hasMatch())
        name = match.captured(1) + match.captured(2);
    if (name.isEmpty())
        name = url.fileName();
    name = name.section(u'/', -1).section(u'\\', -1);
    for (QChar &c : name) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7F)
            c = u' ';
    }
    return shortened(name.simplified(), 120);
}

// The pictures, for the image provider that may read them from its thread
QMutex &pictureLock()
{
    static QMutex lock;
    return lock;
}

QHash<QString, QImage> &pictures()
{
    static QHash<QString, QImage> store;
    return store;
}

QString keepPicture(const QImage &image)
{
    static std::atomic<quint64> serial{0};
    const QString id = QString::number(++serial);
    const QMutexLocker locker(&pictureLock());
    pictures().insert(id, image);
    return id;
}

void dropPicture(const QString &id)
{
    if (id.isEmpty())
        return;
    const QMutexLocker locker(&pictureLock());
    pictures().remove(id);
}

} // namespace

// ---------------------------------------------------------------------------
// LinkPreview
// ---------------------------------------------------------------------------

QString LinkPreview::htmlText(QStringView html)
{
    QString out;
    out.reserve(html.size());
    for (qsizetype i = 0; i < html.size(); ++i) {
        const QChar c = html.at(i);
        if (c == u'&') {
            const qsizetype semi = html.indexOf(u';', i + 1);
            if (semi > i + 1 && semi - i <= 33) {
                const QStringView name = html.sliced(i + 1, semi - i - 1);
                char32_t code = 0;
                if (name.startsWith(u'#')) {
                    const bool hex = name.size() > 1 && (name.at(1) == u'x' || name.at(1) == u'X');
                    bool ok = false;
                    const uint value = name.sliced(hex ? 2 : 1).toUInt(&ok, hex ? 16 : 10);
                    if (ok && value <= 0x10FFFF && (value < 0xD800 || value > 0xDFFF))
                        code = value;
                } else {
                    code = entities().value(name.toString());
                }
                if (code) {
                    if (code < 0x20 || (code >= 0x7F && code < 0xA0))
                        out += u' ';
                    else
                        out += QString::fromUcs4(&code, 1);
                    i = semi;
                    continue;
                }
            }
        }
        out += c.unicode() < 0x20 || c.unicode() == 0x7F ? QChar(u' ') : c;
    }
    return out.simplified();
}

LinkPreview::Page LinkPreview::parsePage(const QByteArray &html, const QByteArray &charset, const QUrl &url)
{
    // The encoding the page names, read in Latin-1 to find it
    const QByteArray encoding = charset.isEmpty() ? scanHead(QString::fromLatin1(html)).charset : charset;
    const Head head = scanHead(decodeText(html, encoding));
    const auto meta = [&head](std::initializer_list<const char *> keys) {
        for (const char *key : keys) {
            const QString value = htmlText(head.meta.value(QLatin1String(key)));
            if (!value.isEmpty())
                return value;
        }
        return QString();
    };

    Page page;
    page.title = meta({"og:title", "twitter:title"});
    if (page.title.isEmpty())
        page.title = head.title;
    page.title = shortened(page.title, 300);
    page.description = shortened(meta({"og:description", "twitter:description", "description"}), 600);
    page.site = meta({"og:site_name", "application-name"});
    if (page.site.isEmpty()) {
        page.site = url.host();
        if (page.site.startsWith(QLatin1String("www.")))
            page.site.remove(0, 4);
    }
    page.site = shortened(page.site, 100);

    const QString image =
        meta({"og:image:secure_url", "og:image:url", "og:image", "twitter:image", "twitter:image:src"});
    if (!image.isEmpty()) {
        const QUrl base = head.base.isEmpty() ? url : url.resolved(QUrl(htmlText(head.base)));
        const QUrl resolved = base.resolved(QUrl(image));
        if (isWeb(resolved))
            page.image = resolved;
    }
    return page;
}

bool LinkPreview::isLocalHost(const QString &name)
{
    QString host = name.trimmed().toLower();
    if (host.startsWith(u'[') && host.endsWith(u']'))
        host = host.mid(1, host.size() - 2);
    if (host.endsWith(u'.'))
        host.chop(1);
    if (host.isEmpty())
        return true;

    QHostAddress address;
    if (address.setAddress(host)) {
        bool mapped = false; // ::ffff:127.0.0.1
        const quint32 ipv4 = address.toIPv4Address(&mapped);
        if (mapped)
            address = QHostAddress(ipv4);
        static const QList<QPair<QHostAddress, int>> local = {
            QHostAddress::parseSubnet(QStringLiteral("0.0.0.0/8")),
            QHostAddress::parseSubnet(QStringLiteral("10.0.0.0/8")),
            QHostAddress::parseSubnet(QStringLiteral("100.64.0.0/10")),
            QHostAddress::parseSubnet(QStringLiteral("127.0.0.0/8")),
            QHostAddress::parseSubnet(QStringLiteral("169.254.0.0/16")),
            QHostAddress::parseSubnet(QStringLiteral("172.16.0.0/12")),
            QHostAddress::parseSubnet(QStringLiteral("192.168.0.0/16")),
            QHostAddress::parseSubnet(QStringLiteral("255.255.255.255/32")),
            QHostAddress::parseSubnet(QStringLiteral("::/128")),
            QHostAddress::parseSubnet(QStringLiteral("::1/128")),
            QHostAddress::parseSubnet(QStringLiteral("fc00::/7")),
            QHostAddress::parseSubnet(QStringLiteral("fe80::/10")),
        };
        for (const auto &subnet : local) {
            if (address.isInSubnet(subnet))
                return true;
        }
        return false;
    }
    // Numbers some systems read as an address: 2130706433, 0x7f.1
    static const QRegularExpression numeric(QStringLiteral(R"(^(?:0x[0-9a-f]*|[0-9]+)(?:\.(?:0x[0-9a-f]*|[0-9]+))*$)"));
    if (numeric.match(host).hasMatch())
        return true;
    if (!host.contains(u'.'))
        return true; // localhost, the computers of the local network
    for (const char *suffix : {".localhost", ".local", ".lan", ".home.arpa", ".internal"}) {
        if (host.endsWith(QLatin1String(suffix)))
            return true;
    }
    return false;
}

bool LinkPreview::follows(const QUrl &from, const QUrl &to)
{
    if (!isWeb(to))
        return false;
    if (to.scheme().compare(u"http", Qt::CaseInsensitive) == 0
        && from.scheme().compare(u"https", Qt::CaseInsensitive) == 0) {
        return false;
    }
    return !isLocalHost(to.host()) || isLocalHost(from.host());
}

QImage LinkPreview::thumbnail(const QByteArray &data, const QSize &bounds, QSize *original, qint64 maxPixels)
{
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format();
    if (format.isEmpty() || format.startsWith("svg"))
        return {};
    const QSize size = reader.size();
    if (!size.isValid() || size.isEmpty() || qint64(size.width()) * size.height() > maxPixels)
        return {};
    if (original)
        *original = size;
    if ((size.width() > bounds.width() || size.height() > bounds.height())
        && reader.supportsOption(QImageIOHandler::ScaledSize)) {
        reader.setScaledSize(size.scaled(bounds, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    }
    QImage image = reader.read();
    if (image.isNull())
        return {};
    if (image.width() > bounds.width() || image.height() > bounds.height())
        image = image.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

// ---------------------------------------------------------------------------
// LinkPreviewer
// ---------------------------------------------------------------------------

LinkPreviewer::LinkPreviewer(QObject *parent)
    : QObject(parent)
{
}

LinkPreviewer::~LinkPreviewer()
{
    for (Entry &e : m_entries) {
        stop(e);
        dropPicture(e.pictureId);
    }
}

void LinkPreviewer::setLimits(int previews, int pictures)
{
    m_maxPreviews = qMax(1, previews);
    m_maxPictures = qMax(0, pictures);
    prune();
    touch();
}

QImage LinkPreviewer::picture(const QString &id)
{
    const QMutexLocker locker(&pictureLock());
    return pictures().value(id);
}

void LinkPreviewer::load(const QStringList &urls)
{
    for (const QString &url : urls) {
        const auto it = m_entries.find(url);
        if (it == m_entries.end() || it->state == State::Failed)
            start(url);
        else
            it->used = ++m_clock;
    }
    prune();
}

void LinkPreviewer::request(const QString &url)
{
    const auto it = m_entries.find(url);
    if (it != m_entries.end()) {
        it->used = ++m_clock;
        return;
    }
    start(url);
    prune();
}

void LinkPreviewer::start(const QString &url)
{
    Entry &e = m_entries[url];
    stop(e);
    dropPicture(e.pictureId);
    e = Entry();
    e.used = ++m_clock;
    e.serial = ++m_serial;
    const QUrl link(url);
    if (!isWeb(link)) {
        e.state = State::Failed;
        e.error = tr("Only web pages and images can be previewed");
        touch();
        return;
    }
    get(url, link);
    touch();
}

void LinkPreviewer::get(const QString &key, const QUrl &url)
{
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
        m_network->setCookieJar(new NoCookies);
    }
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", userAgent());
    const bool page = m_entries.value(key).stage == Stage::Link;
    request.setRawHeader("Accept", page ? "text/html,application/xhtml+xml;q=0.9,image/*;q=0.8,*/*;q=0.5"
                                        : "image/*;q=0.9,*/*;q=0.1");
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(m_timeoutMs);

    QNetworkReply *reply = m_network->get(request);
    Entry &e = m_entries[key];
    e.reply = reply;
    e.url = url;
    e.data.clear();
    e.typeKnown = false;
    e.scanned = 0;
    connect(reply, &QNetworkReply::redirected, this,
            [this, key, reply](const QUrl &to) { onRedirected(key, reply, to); });
    connect(reply, &QNetworkReply::metaDataChanged, this, [this, key, reply] { onHeaders(key, reply); });
    connect(reply, &QIODevice::readyRead, this, [this, key, reply] { onData(key, reply); });
    connect(reply, &QNetworkReply::finished, this, [this, key, reply] { onFinished(key, reply); });
    // A server that sends a little now and then: the whole request has a
    // limit too
    QTimer::singleShot(2 * m_timeoutMs, reply, [this, key, reply] {
        if (loading(key, reply))
            fail(key, tr("The server did not answer"));
    });
}

LinkPreviewer::Entry *LinkPreviewer::loading(const QString &key, const QNetworkReply *reply)
{
    const auto it = m_entries.find(key);
    return it != m_entries.end() && it->reply == reply ? &*it : nullptr;
}

void LinkPreviewer::onRedirected(const QString &key, QNetworkReply *reply, const QUrl &to)
{
    Entry *e = loading(key, reply);
    if (!e)
        return;
    const QUrl target = e->url.resolved(to);
    if (!LinkPreview::follows(e->url, target)) {
        fail(key, tr("Redirected to an unsafe address"));
        return;
    }
    e->url = target;
    e->typeKnown = false;
    emit reply->redirectAllowed();
}

bool LinkPreviewer::onHeaders(const QString &key, QNetworkReply *reply)
{
    Entry *e = loading(key, reply);
    if (!e)
        return false;
    if (e->typeKnown)
        return true;
    const QVariant statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    if (!statusCode.isValid())
        return true; // not yet
    const int status = statusCode.toInt();
    if (status >= 300 && status < 400 && reply->hasRawHeader("Location"))
        return true; // a redirection: followed or refused in onRedirected
    if (status < 200 || status >= 300) {
        fail(key, tr("The server answered %1").arg(status));
        return false;
    }

    e->typeKnown = true;
    const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
    const QString mime = contentType.section(u';', 0, 0).trimmed().toLower();
    const QVariant contentLength = reply->header(QNetworkRequest::ContentLengthHeader);
    const qint64 length = contentLength.isValid() ? contentLength.toLongLong() : -1;
    const bool html = mime == QLatin1String("text/html") || mime == QLatin1String("application/xhtml+xml");
    const bool image = mime.startsWith(u"image/") && !mime.startsWith(u"image/svg");

    if (e->stage == Stage::Picture) {
        if (!image || length > MaxImageBytes) { // the page without a picture
            stop(*e);
            ready(key);
            return false;
        }
        return true;
    }
    e->type = mime;
    e->size = length;
    if (html) {
        e->kind = Kind::Page;
        e->charset = charsetOf(contentType);
        return true;
    }
    e->fileName = fileNameOf(reply, e->url);
    if (image && length <= MaxImageBytes) {
        e->kind = Kind::Image;
        return true;
    }
    // Any other file, or an image too large: its type and size, not its
    // content
    e->kind = Kind::File;
    stop(*e);
    ready(key);
    return false;
}

void LinkPreviewer::onData(const QString &key, QNetworkReply *reply)
{
    if (!onHeaders(key, reply))
        return;
    Entry *e = loading(key, reply);
    if (!e || !e->typeKnown)
        return;
    const bool page = e->stage == Stage::Link && e->kind == Kind::Page;
    const qint64 limit = page ? MaxPageBytes : MaxImageBytes;
    e->data += reply->read(limit + 1 - e->data.size());
    if (page) {
        if (e->data.size() > MaxPageBytes || headEnds(e->data, e->scanned)) {
            stop(*e);
            readPage(key);
        }
        return;
    }
    if (e->data.size() > limit) {
        stop(*e);
        e->data.clear();
        if (e->stage == Stage::Link)
            e->kind = Kind::File; // an image too large to be shown
        ready(key);
    }
}

void LinkPreviewer::onFinished(const QString &key, QNetworkReply *reply)
{
    if (!loading(key, reply))
        return;
    if (reply->error() != QNetworkReply::NoError) {
        fail(key, errorText(reply));
        return;
    }
    onData(key, reply); // what is left, and the headers if they were not read
    Entry *e = loading(key, reply);
    if (!e)
        return; // done with it already
    if (!e->typeKnown) {
        fail(key, tr("The preview could not be loaded"));
        return;
    }
    e->reply = nullptr;
    reply->disconnect(this);
    reply->deleteLater();
    if (e->stage == Stage::Link && e->kind == Kind::Page)
        readPage(key);
    else
        decode(key);
}

void LinkPreviewer::readPage(const QString &key)
{
    Entry &e = m_entries[key];
    const LinkPreview::Page page = LinkPreview::parsePage(e.data, e.charset, e.url);
    e.data.clear();
    e.title = page.title;
    e.description = page.description;
    e.site = page.site;
    if (page.image.isValid() && LinkPreview::follows(e.url, page.image)) {
        e.stage = Stage::Picture;
        get(key, page.image);
        return;
    }
    ready(key);
}

void LinkPreviewer::decode(const QString &key)
{
    Entry &e = m_entries[key];
    const QByteArray data = std::exchange(e.data, {});
    if (e.stage == Stage::Link && e.size < 0)
        e.size = data.size();
    const quint64 serial = e.serial;

    // Off the interface's thread: a large picture takes a while
    auto promise = std::make_shared<QPromise<Decoded>>();
    auto *watcher = new QFutureWatcher<Decoded>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, key, serial] {
        watcher->deleteLater();
        const QList<Decoded> results = watcher->future().results();
        onDecoded(key, serial, results.isEmpty() ? Decoded() : results.constFirst());
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, data] {
        promise->start();
        Decoded result;
        result.image = LinkPreview::thumbnail(data, PictureBounds, &result.original);
        promise->addResult(result);
        promise->finish();
    });
}

void LinkPreviewer::onDecoded(const QString &key, quint64 serial, const Decoded &result)
{
    const auto it = m_entries.find(key);
    if (it == m_entries.end() || it->serial != serial || it->state != State::Loading)
        return;
    if (!result.image.isNull()) {
        it->pictureId = keepPicture(result.image);
        it->pictureSize = result.image.size();
    } else if (it->stage == Stage::Link) {
        it->kind = Kind::File; // not an image that can be shown
    }
    ready(key);
}

void LinkPreviewer::fail(const QString &key, const QString &error)
{
    Entry &e = m_entries[key];
    stop(e);
    e.data.clear();
    if (e.stage == Stage::Picture) { // the page, without its picture
        ready(key);
        return;
    }
    e.state = State::Failed;
    e.error = error;
    touch();
}

void LinkPreviewer::ready(const QString &key)
{
    Entry &e = m_entries[key];
    e.state = State::Ready;
    e.data.clear();
    prune();
    touch();
}

void LinkPreviewer::stop(Entry &e)
{
    if (QNetworkReply *reply = std::exchange(e.reply, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void LinkPreviewer::forget(Entry &e)
{
    stop(e);
    dropPicture(e.pictureId);
    e.pictureId.clear();
}

void LinkPreviewer::prune()
{
    // The least recently asked for, of those loaded
    const auto oldest = [this](bool withPicture) {
        auto found = m_entries.end();
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
            if (it->state == State::Loading || (withPicture && it->pictureId.isEmpty()))
                continue;
            if (found == m_entries.end() || it->used < found->used)
                found = it;
        }
        return found;
    };
    while (m_entries.size() > m_maxPreviews) {
        const auto it = oldest(false);
        if (it == m_entries.end())
            break;
        forget(*it);
        m_entries.erase(it);
    }
    const auto pictureCount = [this] {
        return std::count_if(m_entries.cbegin(), m_entries.cend(),
                             [](const Entry &e) { return !e.pictureId.isEmpty(); });
    };
    while (pictureCount() > m_maxPictures) {
        const auto it = oldest(true);
        if (it == m_entries.end())
            break;
        forget(*it);
        m_entries.erase(it);
    }
}

void LinkPreviewer::touch()
{
    ++m_revision;
    emit changed();
}

QString LinkPreviewer::errorText(const QNetworkReply *reply) const
{
    switch (reply->error()) {
    case QNetworkReply::HostNotFoundError:
        return tr("The server was not found");
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError: // the transfer timeout
        return tr("The server did not answer");
    case QNetworkReply::SslHandshakeFailedError:
        return tr("The server's certificate is not valid");
    case QNetworkReply::TooManyRedirectsError:
        return tr("Too many redirections");
    case QNetworkReply::InsecureRedirectError:
    case QNetworkReply::ProtocolUnknownError: // only http and https are asked for: redirected
        return tr("Redirected to an unsafe address");
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::UnknownNetworkError:
        return tr("The server could not be reached");
    default:
        break;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400)
        return tr("The server answered %1").arg(status);
    return tr("The preview could not be loaded");
}

QVariantMap LinkPreviewer::preview(const QString &url) const
{
    const auto it = m_entries.constFind(url);
    if (it == m_entries.cend())
        return {{QStringLiteral("state"), QStringLiteral("none")}};
    const Entry &e = *it;
    QString host = QUrl(url).host();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    const QString state = e.state == State::Loading ? QStringLiteral("loading")
                          : e.state == State::Ready ? QStringLiteral("ready")
                                                    : QStringLiteral("failed");
    const QString kind = e.kind == Kind::Page    ? QStringLiteral("page")
                         : e.kind == Kind::Image ? QStringLiteral("image")
                                                 : QStringLiteral("file");
    const bool large = e.pictureSize.width() >= 300 && e.pictureSize.width() >= e.pictureSize.height() * 1.3;
    return {
        {QStringLiteral("state"), state},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("host"), host},
        {QStringLiteral("title"), e.title},
        {QStringLiteral("description"), e.description},
        {QStringLiteral("site"), e.site},
        {QStringLiteral("image"), e.pictureId.isEmpty() ? QString() : QStringLiteral("image://preview/") + e.pictureId},
        {QStringLiteral("imageWidth"), e.pictureSize.width()},
        {QStringLiteral("imageHeight"), e.pictureSize.height()},
        {QStringLiteral("largeImage"), large},
        {QStringLiteral("type"), e.type},
        {QStringLiteral("size"), e.size},
        {QStringLiteral("sizeText"), e.size >= 0 ? Dcc::formatSize(e.size) : QString()},
        {QStringLiteral("fileName"), e.fileName},
        {QStringLiteral("error"), e.error},
    };
}

// ---------------------------------------------------------------------------
// PreviewImageProvider
// ---------------------------------------------------------------------------

PreviewImageProvider::PreviewImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage PreviewImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QImage image = LinkPreviewer::picture(id);
    if (!image.isNull() && requestedSize.width() > 0 && requestedSize.height() > 0
        && (image.width() > requestedSize.width() || image.height() > requestedSize.height())) {
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (size)
        *size = image.size();
    return image;
}
