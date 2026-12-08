// SPDX-License-Identifier: GPL-3.0-or-later
#include "textencoding.h"

#include <QStringDecoder>

namespace {

// 0x80 to 0x9F in Windows-1252 (the Unicode Consortium's CP1252.TXT, as
// Python and .NET have it); the five bytes it leaves undefined stay their
// own code point, as Windows and the WHATWG Encoding Standard read them
constexpr char16_t kWindows1252[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

// Where ISO-8859-15 differs from ISO-8859-1: the euro sign, and the French,
// Finnish and Estonian letters that replaced signs nobody used
struct Latin9Change
{
    uchar byte;
    char16_t code;
};
constexpr Latin9Change kLatin9[8] = {
    {0xA4, 0x20AC}, {0xA6, 0x0160}, {0xA8, 0x0161}, {0xB4, 0x017D},
    {0xB8, 0x017E}, {0xBC, 0x0152}, {0xBD, 0x0153}, {0xBE, 0x0178},
};

// A byte read in a single-byte encoding
char16_t charOf(TextEncoding::Id id, uchar byte)
{
    if (byte < 0x80)
        return byte;
    if (byte < 0xA0)
        return kWindows1252[byte - 0x80];
    if (id == TextEncoding::Latin9) {
        for (const Latin9Change &change : kLatin9) {
            if (change.byte == byte)
                return change.code;
        }
    }
    return byte;
}

// The byte for a character in a single-byte encoding, or -1
int byteOf(TextEncoding::Id id, char32_t c)
{
    if (c < 0x80)
        return int(c);
    switch (id) {
    case TextEncoding::Windows1252:
        if (c >= 0xA0 && c <= 0xFF)
            return int(c);
        for (int i = 0; i < 32; ++i) {
            if (kWindows1252[i] == c)
                return 0x80 + i;
        }
        return -1;
    case TextEncoding::Latin9:
        for (const Latin9Change &change : kLatin9) {
            if (change.code == c)
                return change.byte;
            if (change.byte == c)
                return -1; // a sign of Latin-1 it replaced
        }
        return c <= 0xFF ? int(c) : -1;
    case TextEncoding::Latin1:
        return c <= 0xFF ? int(c) : -1;
    case TextEncoding::Utf8:
        break;
    }
    return -1;
}

// Each character of the text: a code point, a pair of surrogates as one
template<typename F>
void forEachChar(QStringView text, F f)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            f(QChar::surrogateToUcs4(c, text.at(i + 1)), text.sliced(i, 2));
            ++i;
        } else {
            f(char32_t(c.unicode()), text.sliced(i, 1));
        }
    }
}

} // namespace

QString TextEncoding::name() const
{
    switch (m_id) {
    case Windows1252:
        return QStringLiteral("Windows-1252");
    case Latin1:
        return QStringLiteral("ISO-8859-1");
    case Latin9:
        return QStringLiteral("ISO-8859-15");
    case Utf8:
        break;
    }
    return QStringLiteral("UTF-8");
}

std::optional<TextEncoding> TextEncoding::named(QStringView name)
{
    QString key = name.trimmed().toString().toLower();
    key.remove(u'-');
    key.remove(u'_');
    key.remove(u' ');
    if (key == QLatin1String("utf8"))
        return TextEncoding(Utf8);
    if (key == QLatin1String("windows1252") || key == QLatin1String("cp1252"))
        return TextEncoding(Windows1252);
    if (key == QLatin1String("iso88591") || key == QLatin1String("latin1"))
        return TextEncoding(Latin1);
    if (key == QLatin1String("iso885915") || key == QLatin1String("latin9"))
        return TextEncoding(Latin9);
    return std::nullopt;
}

QList<TextEncoding> TextEncoding::all()
{
    return {TextEncoding(Utf8), TextEncoding(Windows1252), TextEncoding(Latin1), TextEncoding(Latin9)};
}

QString TextEncoding::decode(QByteArrayView bytes) const
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8.decode(bytes);
    if (!utf8.hasError())
        return text;
    const Id id = m_id == Utf8 ? Windows1252 : m_id;
    text.resize(bytes.size());
    QChar *out = text.data();
    for (const char byte : bytes)
        *out++ = QChar(charOf(id, uchar(byte)));
    return text;
}

QByteArray TextEncoding::encode(QStringView text, bool *lossy) const
{
    if (lossy)
        *lossy = false;
    if (m_id == Utf8)
        return text.toUtf8();
    QByteArray out;
    out.reserve(text.size());
    forEachChar(text, [&](char32_t c, QStringView) {
        const int byte = byteOf(m_id, c);
        if (byte < 0 && lossy)
            *lossy = true;
        out += char(byte < 0 ? '?' : byte);
    });
    return out;
}

QString TextEncoding::writable(QStringView text) const
{
    if (m_id == Utf8)
        return text.toString();
    QString out;
    out.reserve(text.size());
    forEachChar(text, [&](char32_t c, QStringView chars) {
        if (byteOf(m_id, c) < 0)
            out += u'?';
        else
            out += chars;
    });
    return out;
}

bool TextEncoding::canWrite(QStringView text) const
{
    bool lossy = false;
    encode(text, &lossy);
    return !lossy;
}
