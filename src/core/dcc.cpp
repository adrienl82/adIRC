// SPDX-License-Identifier: GPL-3.0-or-later
#include "dcc.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>

namespace Dcc {

namespace {

bool toPort(const QString &text, quint16 &port)
{
    bool ok = false;
    const uint n = text.toUInt(&ok);
    if (!ok || n > 65535)
        return false;
    port = quint16(n);
    return true;
}

bool toCount(const QString &text, qint64 &value)
{
    bool ok = false;
    const qint64 n = text.toLongLong(&ok);
    if (!ok || n < 0)
        return false;
    value = n;
    return true;
}

// What follows the name of an offer: <address> <port> [size] [token]
bool readOffer(const QStringList &words, Request &r, bool chat)
{
    if (words.size() < 2 || words.size() > (chat ? 3 : 4))
        return false;
    if (!toPort(words.at(1), r.port))
        return false;
    r.address = decodeAddress(words.at(0));
    // The address of a passive offer does not matter: it is not used
    if (r.address.isNull() && r.port != 0)
        return false;
    qsizetype next = 2;
    if (!chat && words.size() > next) {
        if (!toCount(words.at(next), r.size))
            return false;
        ++next;
    }
    if (words.size() > next)
        r.token = words.at(next);
    return true;
}

// What follows the name of RESUME and ACCEPT: <port> <position> [token]
bool readResume(const QStringList &words, Request &r)
{
    if (words.size() < 2 || words.size() > 3)
        return false;
    if (!toPort(words.at(0), r.port) || !toCount(words.at(1), r.position))
        return false;
    if (words.size() > 2)
        r.token = words.at(2);
    return true;
}

// A file name, then what `read` accepts. A name with spaces is in double
// quotes, or not: some clients send it as it is. Then all of what follows
// it is there (`complete` words), or the name could take some of it.
template<typename Read>
bool readNamed(const QString &text, Request &r, qsizetype complete, Read read)
{
    if (text.startsWith(u'"')) {
        const qsizetype end = text.indexOf(u'"', 1);
        if (end < 0)
            return false;
        r.fileName = text.mid(1, end - 1);
        return read(text.mid(end + 1).split(u' ', Qt::SkipEmptyParts), r);
    }
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    for (qsizetype n = 1; n < words.size(); ++n) {
        if (n > 1 && words.size() - n < complete)
            break;
        Request attempt = r;
        attempt.fileName = words.mid(0, n).join(u' ');
        if (read(words.mid(n), attempt)) {
            r = attempt;
            return true;
        }
    }
    return false;
}

QString quoted(QString name)
{
    name.replace(u'"', u'\'');
    return name.contains(u' ') ? u'"' + name + u'"' : name;
}

QString withToken(const QString &text, const QString &token)
{
    return token.isEmpty() ? text : text + u' ' + token;
}

} // namespace

Request parse(const QString &arguments)
{
    const QString text = arguments.trimmed();
    const qsizetype space = text.indexOf(u' ');
    const QString type = (space < 0 ? text : text.left(space)).toUpper();
    const QString rest = space < 0 ? QString() : text.mid(space + 1).trimmed();

    Request r;
    bool ok = false;
    if (type == QLatin1String("SEND")) {
        r.type = Request::Send;
        ok = readNamed(rest, r, 3, [](const QStringList &words, Request &out) { return readOffer(words, out, false); });
    } else if (type == QLatin1String("CHAT")) {
        r.type = Request::Chat;
        QStringList words = rest.split(u' ', Qt::SkipEmptyParts);
        if (!words.isEmpty()) {
            r.fileName = words.takeFirst();
            ok = readOffer(words, r, true);
        }
    } else if (type == QLatin1String("RESUME") || type == QLatin1String("ACCEPT")) {
        r.type = type == QLatin1String("RESUME") ? Request::Resume : Request::Accept;
        ok = readNamed(rest, r, 2, readResume);
    } else if (type == QLatin1String("REJECT")) {
        r.type = Request::Reject;
        const qsizetype s = rest.indexOf(u' ');
        const QString what = (s < 0 ? rest : rest.left(s)).toUpper();
        r.fileName = s < 0 ? QString() : rest.mid(s + 1).trimmed();
        if (r.fileName.size() > 1 && r.fileName.startsWith(u'"') && r.fileName.endsWith(u'"'))
            r.fileName = r.fileName.mid(1, r.fileName.size() - 2);
        r.rejected = what == QLatin1String("SEND") ? Request::Send
                     : what == QLatin1String("CHAT") ? Request::Chat
                                                     : Request::Invalid;
        ok = r.rejected != Request::Invalid;
    }
    return ok ? r : Request();
}

QString sendOffer(const QString &fileName, const QHostAddress &address, quint16 port, qint64 size,
                  const QString &token)
{
    return withToken(QStringLiteral("SEND %1 %2 %3 %4")
                         .arg(quoted(fileName), encodeAddress(address), QString::number(port), QString::number(size)),
                     token);
}

QString chatOffer(const QHostAddress &address, quint16 port, const QString &token)
{
    return withToken(QStringLiteral("CHAT chat %1 %2").arg(encodeAddress(address), QString::number(port)), token);
}

QString resume(const QString &fileName, quint16 port, qint64 position, const QString &token)
{
    return withToken(
        QStringLiteral("RESUME %1 %2 %3").arg(quoted(fileName), QString::number(port), QString::number(position)), token);
}

QString accept(const QString &fileName, quint16 port, qint64 position, const QString &token)
{
    return withToken(
        QStringLiteral("ACCEPT %1 %2 %3").arg(quoted(fileName), QString::number(port), QString::number(position)), token);
}

QString reject(Request::Type type, const QString &fileName)
{
    return type == Request::Chat ? QStringLiteral("REJECT CHAT chat") : QStringLiteral("REJECT SEND ") + quoted(fileName);
}

QString encodeAddress(const QHostAddress &address)
{
    if (address.isNull())
        return QStringLiteral("0");
    bool ok = false;
    const quint32 v4 = address.toIPv4Address(&ok);
    if (ok)
        return QString::number(v4);
    QHostAddress a = address;
    a.setScopeId(QString());
    return a.toString();
}

QHostAddress decodeAddress(const QString &text)
{
    bool ok = false;
    const qulonglong n = text.toULongLong(&ok);
    if (ok)
        return n <= 0xFFFFFFFFull ? QHostAddress(quint32(n)) : QHostAddress();
    QHostAddress a;
    return a.setAddress(text) ? a : QHostAddress();
}

bool isPublic(const QHostAddress &address)
{
    if (address.isNull() || address.isLoopback() || address.isMulticast() || address.isLinkLocal()
        || address.isBroadcast())
        return false;
    bool ok = false;
    const quint32 v4 = address.toIPv4Address(&ok);
    if (ok) {
        const auto in = [v4](quint32 network, int bits) { return (v4 >> (32 - bits)) == (network >> (32 - bits)); };
        // Private networks, carrier-grade NAT, "this network"
        return !(in(0x0A000000, 8) || in(0xAC100000, 12) || in(0xC0A80000, 16) || in(0x64400000, 10)
                 || in(0x00000000, 8) || v4 == 0xFFFFFFFF);
    }
    // Unique local addresses (fc00::/7)
    const Q_IPV6ADDR v6 = address.toIPv6Address();
    if ((v6[0] & 0xFE) == 0xFC)
        return false;
    return address.isGlobal();
}

QString safeFileName(const QString &offered)
{
    // The last part of a path, whatever its separators
    const qsizetype slash = std::max(offered.lastIndexOf(u'/'), offered.lastIndexOf(u'\\'));
    const QString name = slash >= 0 ? offered.mid(slash + 1) : offered;

    QString out;
    out.reserve(name.size());
    for (qsizetype i = 0; i < name.size(); ++i) {
        const QChar c = name.at(i);
        if (c.isHighSurrogate() && i + 1 < name.size() && name.at(i + 1).isLowSurrogate()) {
            // Tags and the like are invisible too
            if (QChar::category(QChar::surrogateToUcs4(c, name.at(i + 1))) != QChar::Other_Format)
                out.append(name.mid(i, 2));
            ++i;
            continue;
        }
        if (c.isSurrogate())
            continue;
        switch (c.category()) {
        case QChar::Other_Control:       // C0, DEL, C1
        case QChar::Other_Format:        // direction marks and overrides, zero widths, soft hyphen
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            continue;
        default:
            break;
        }
        if (QStringView(u"<>:\"|?*").contains(c))
            out += u'_';
        else if (c.isSpace())
            out += u' ';
        else
            out += c;
    }

    // Not hidden (".name"), and Windows drops the dots and spaces at the end
    qsizetype first = 0;
    while (first < out.size() && (out.at(first) == u'.' || out.at(first) == u' '))
        ++first;
    qsizetype last = out.size();
    while (last > first && (out.at(last - 1) == u'.' || out.at(last - 1) == u' '))
        --last;
    out = out.mid(first, last - first);

    // Room left for " (2)" and ".part" in the 255 characters of a file name
    constexpr qsizetype Max = 180;
    if (out.size() > Max) {
        const qsizetype dot = out.lastIndexOf(u'.');
        const QString ext = dot > 0 && out.size() - dot <= 16 ? out.mid(dot) : QString();
        qsizetype keep = Max - ext.size();
        if (out.at(keep - 1).isHighSurrogate())
            --keep;
        out = out.left(keep).trimmed() + ext;
    }

    static const QRegularExpression reserved(
        QStringLiteral("^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³]|conin\\$|conout\\$)"
                       "\\s*(\\..*)?$"),
        QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(out).hasMatch())
        out.prepend(u'_');
    return out.isEmpty() ? QStringLiteral("file") : out;
}

QString numberedName(const QString &name, int n)
{
    if (n <= 1)
        return name;
    qsizetype dot = name.lastIndexOf(u'.');
    if (dot <= 0 || name.size() - dot > 16)
        dot = name.size();
    else if (dot > 4 && name.left(dot).endsWith(QLatin1String(".tar"), Qt::CaseInsensitive))
        dot -= 4;
    return QStringLiteral("%1 (%2)%3").arg(name.left(dot), QString::number(n), name.mid(dot));
}

QString freePath(const QString &folder, const QString &name, const QStringList &taken)
{
    const QDir dir(folder);
    QString path;
    for (int n = 1; n < 10000; ++n) {
        path = dir.filePath(numberedName(name, n));
        if (!QFileInfo::exists(path) && !QFileInfo::exists(partPath(path))
            && !taken.contains(path, Qt::CaseInsensitive))
            break;
    }
    return path;
}

QString partPath(const QString &path)
{
    return path + QStringLiteral(".part");
}

QString formatSize(qint64 bytes)
{
    if (bytes < 1024) {
        return bytes == 1 ? QCoreApplication::translate("Dcc", "1 byte")
                          : QCoreApplication::translate("Dcc", "%1 bytes").arg(qMax<qint64>(bytes, 0));
    }
    static const char *const units[] = {
        QT_TRANSLATE_NOOP("Dcc", "%1 KB"),
        QT_TRANSLATE_NOOP("Dcc", "%1 MB"),
        QT_TRANSLATE_NOOP("Dcc", "%1 GB"),
        QT_TRANSLATE_NOOP("Dcc", "%1 TB"),
    };
    double value = bytes / 1024.0;
    int unit = 0;
    while (value >= 1024 && unit < 3) {
        value /= 1024;
        ++unit;
    }
    return QCoreApplication::translate("Dcc", units[unit]).arg(QLocale().toString(value, 'f', value < 10 ? 1 : 0));
}

} // namespace Dcc
