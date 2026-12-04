// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircmessage.h"

#include <QStringDecoder>

namespace {

// IRC has no declared encoding: UTF-8 is the norm today, but fall back to
// Latin-1 so that legacy clients do not produce replacement characters.
QString decodeLine(const QByteArray &bytes)
{
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = decoder.decode(bytes);
    if (decoder.hasError())
        return QString::fromLatin1(bytes);
    return text;
}

} // namespace

IrcMessage IrcMessage::parse(const QByteArray &raw)
{
    IrcMessage msg;
    QByteArray bytes = raw;
    while (bytes.endsWith('\n') || bytes.endsWith('\r'))
        bytes.chop(1);

    const QString s = decodeLine(bytes);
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
    if (pos < n && s.at(pos) == u'@') {
        ++pos;
        const QString tagString = token();
        const QStringList tagList = tagString.split(u';', Qt::SkipEmptyParts);
        for (const QString &tag : tagList) {
            const qsizetype eq = tag.indexOf(u'=');
            if (eq < 0)
                msg.tags.insert(tag, QString());
            else
                msg.tags.insert(tag.left(eq), unescapeTagValue(tag.mid(eq + 1)));
        }
        skipSpaces();
    }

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

QByteArray IrcMessage::serialize() const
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
    return out.toUtf8() + "\r\n";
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
