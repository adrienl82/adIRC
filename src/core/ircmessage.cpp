// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircmessage.h"

#include <QStringDecoder>

namespace {

// Where the tags of a line end: the space after them, or 0 without tags
// (leading spaces skipped)
qsizetype tagsEnd(QByteArrayView bytes)
{
    qsizetype pos = 0;
    while (pos < bytes.size() && bytes.at(pos) == ' ')
        ++pos;
    if (pos >= bytes.size() || bytes.at(pos) != '@')
        return 0;
    const qsizetype space = bytes.indexOf(' ', pos);
    return space < 0 ? bytes.size() : space;
}

// The tags of a line, "@" and all (UTF-8); a value that is not valid UTF-8
// is dropped
void parseTags(QByteArrayView tags, QMap<QString, QString> &out)
{
    tags = tags.trimmed();
    if (tags.startsWith('@'))
        tags = tags.sliced(1);
    const QList<QByteArray> parts = tags.toByteArray().split(';');
    for (const QByteArray &tag : parts) {
        if (tag.isEmpty())
            continue;
        const qsizetype eq = tag.indexOf('=');
        const QString key = QString::fromUtf8(eq < 0 ? tag : tag.first(eq));
        if (eq < 0) {
            out.insert(key, QString());
            continue;
        }
        QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        const QString value = utf8.decode(tag.sliced(eq + 1));
        out.insert(key, utf8.hasError() ? QString() : IrcMessage::unescapeTagValue(value));
    }
}

} // namespace

IrcMessage IrcMessage::parse(const QByteArray &raw, const TextEncoding &encoding)
{
    IrcMessage msg;
    QByteArrayView bytes(raw);
    while (bytes.endsWith('\n') || bytes.endsWith('\r'))
        bytes.chop(1);

    const qsizetype tagsLength = tagsEnd(bytes);
    if (tagsLength > 0)
        parseTags(bytes.first(tagsLength), msg.tags);
    const QString s = encoding.decode(bytes.sliced(tagsLength));
    const qsizetype n = s.size();
    qsizetype pos = 0;

    auto skipSpaces = [&] {
        while (pos < n && s.at(pos) == u' ')
            ++pos;
    };
    auto token = [&] {
        const qsizetype start = pos;
        while (pos < n && s.at(pos) != u' ')
            ++pos;
        return s.mid(start, pos - start);
    };

    skipSpaces();
    if (pos < n && s.at(pos) == u':') {
        ++pos;
        msg.source = token();
        skipSpaces();
    }

    msg.command = token().toUpper();

    while (true) {
        skipSpaces();
        if (pos >= n)
            break;
        if (s.at(pos) == u':') {
            msg.params << s.mid(pos + 1);
            break;
        }
        msg.params << token();
    }

    return msg;
}

IrcMessage IrcMessage::make(const QString &command, const QStringList &params)
{
    IrcMessage msg;
    msg.command = command.toUpper();
    msg.params = params;
    return msg;
}

QByteArray IrcMessage::serialize(const TextEncoding &encoding, bool *lossy) const
{
    QString out;
    if (!tags.isEmpty()) {
        QStringList parts;
        for (auto it = tags.cbegin(); it != tags.cend(); ++it) {
            if (it.value().isEmpty())
                parts << it.key();
            else
                parts << it.key() + u'=' + escapeTagValue(it.value());
        }
        out += u'@' + parts.join(u';') + u' ';
    }
    if (!source.isEmpty())
        out += u':' + source + u' ';
    out += command;

    for (qsizetype i = 0; i < params.size(); ++i) {
        const QString &p = params.at(i);
        const bool last = i == params.size() - 1;
        out += u' ';
        if (last && (p.isEmpty() || p.contains(u' ') || p.startsWith(u':')))
            out += u':';
        out += p;
    }

    out.remove(u'\r');
    out.remove(u'\n');
    out.remove(QChar(0));
    return encodeLine(out, encoding, lossy) + "\r\n";
}

QByteArray IrcMessage::encodeLine(QStringView line, const TextEncoding &encoding, bool *lossy)
{
    qsizetype tags = 0;
    while (tags < line.size() && line.at(tags) == u' ')
        ++tags;
    if (tags < line.size() && line.at(tags) == u'@') {
        const qsizetype space = line.indexOf(u' ', tags);
        tags = space < 0 ? line.size() : space;
    } else {
        tags = 0;
    }
    return line.first(tags).toUtf8() + encoding.encode(line.sliced(tags), lossy);
}

bool IrcMessage::isNumeric() const
{
    if (command.size() != 3)
        return false;
    for (QChar c : command) {
        if (!c.isDigit())
            return false;
    }
    return true;
}

QString IrcMessage::nick() const
{
    const qsizetype bang = source.indexOf(u'!');
    if (bang >= 0)
        return source.left(bang);
    const qsizetype at = source.indexOf(u'@');
    return at >= 0 ? source.left(at) : source;
}

QString IrcMessage::ident() const
{
    const qsizetype bang = source.indexOf(u'!');
    if (bang < 0)
        return {};
    const qsizetype at = source.indexOf(u'@', bang);
    return at < 0 ? source.mid(bang + 1) : source.mid(bang + 1, at - bang - 1);
}

QString IrcMessage::host() const
{
    const qsizetype at = source.indexOf(u'@');
    return at < 0 ? QString() : source.mid(at + 1);
}

QDateTime IrcMessage::time() const
{
    const QString value = tags.value(QStringLiteral("time"));
    if (!value.isEmpty()) {
        QDateTime t = QDateTime::fromString(value, Qt::ISODateWithMs);
        if (t.isValid())
            return t.toLocalTime();
    }
    return QDateTime::currentDateTime();
}

QString IrcMessage::escapeTagValue(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (QChar c : value) {
        switch (c.unicode()) {
        case ';':  out += QLatin1String("\\:"); break;
        case ' ':  out += QLatin1String("\\s"); break;
        case '\\': out += QLatin1String("\\\\"); break;
        case '\r': out += QLatin1String("\\r"); break;
        case '\n': out += QLatin1String("\\n"); break;
        default:   out += c;
        }
    }
    return out;
}

QString IrcMessage::unescapeTagValue(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar c = value.at(i);
        if (c != u'\\') {
            out += c;
            continue;
        }
        if (++i >= value.size())
            break; // trailing backslash is dropped
        switch (value.at(i).unicode()) {
        case ':':  out += u';'; break;
        case 's':  out += u' '; break;
        case '\\': out += u'\\'; break;
        case 'r':  out += u'\r'; break;
        case 'n':  out += u'\n'; break;
        default:   out += value.at(i); // invalid escape: drop the backslash
        }
    }
    return out;
}
