// SPDX-License-Identifier: GPL-3.0-or-later
#include "spelltext.h"

namespace SpellText {

bool isApostrophe(QChar c)
{
    return c == u'\'' || c == QChar(0x2019);
}

bool isHyphen(QChar c)
{
    return c == u'-' || c == QChar(0x2010);
}

namespace {

// A letter, a mark (an accent apart), a digit or an underscore: part of a word
bool isWordChar(QChar c)
{
    return c.isLetterOrNumber() || c.isMark() || c == u'_';
}

// Written without spaces between the words
bool unspaced(QChar c)
{
    switch (c.script()) {
    case QChar::Script_Han:
    case QChar::Script_Hiragana:
    case QChar::Script_Katakana:
    case QChar::Script_Thai:
    case QChar::Script_Lao:
    case QChar::Script_Khmer:
    case QChar::Script_Myanmar:
    case QChar::Script_Tibetan:
        return true;
    default:
        return false;
    }
}

// After `count` more arguments: where the rest starts, -1 if nothing follows
qsizetype afterArguments(QStringView line, qsizetype from, int count)
{
    qsizetype i = from;
    for (int n = 0; n < count; ++n) {
        while (i < line.size() && line.at(i) == u' ')
            ++i;
        if (i >= line.size())
            return -1;
        while (i < line.size() && line.at(i) != u' ')
            ++i;
    }
    return i;
}

bool channelNext(QStringView line, qsizetype from)
{
    qsizetype i = from;
    while (i < line.size() && line.at(i) == u' ')
        ++i;
    return i < line.size() && (line.at(i) == u'#' || line.at(i) == u'&');
}

// Not words: links, addresses, mentions, channels, paths, domains, files,
// versions and abbreviations (a dot, colon or equals sign inside)
bool skipped(QStringView chunk)
{
    // After an opening parenthesis or quote: "(#adirc)", "«www.example.org»"
    qsizetype first = 0;
    while (first < chunk.size() && chunk.at(first).isPunct()
           && !QStringView(u"#&/\\@").contains(chunk.at(first)))
        ++first;
    const QStringView rest = chunk.mid(first);
    if (rest.isEmpty())
        return true;
    const QChar c = rest.front();
    if (c == u'#' || c == u'&' || c == u'/' || c == u'\\' || c == u'~')
        return true;
    if (chunk.contains(u'@') || chunk.contains(u'\\') || chunk.contains(QLatin1StringView("://"))
        || rest.startsWith(QLatin1StringView("www."), Qt::CaseInsensitive))
        return true;
    for (qsizetype i = 1; i + 1 < chunk.size(); ++i) {
        const QChar s = chunk.at(i);
        if ((s == u'.' || s == u':' || s == u'=') && chunk.at(i - 1).isLetterOrNumber()
            && chunk.at(i + 1).isLetterOrNumber())
            return true;
    }
    return false;
}

// Two letters at least, no digit nor underscore; no part (between the
// apostrophes and hyphens) in capitals (IRC, l'IRC) or with a capital after a
// small letter (adIRC, WeeChat)
bool checkable(QStringView word)
{
    int letters = 0;
    for (QChar c : word) {
        if (c.isNumber() || c == u'_' || unspaced(c))
            return false;
        if (c.isLetter())
            ++letters;
    }
    if (letters < 2)
        return false;
    int upper = 0;
    int lower = 0;
    for (qsizetype i = 0; i <= word.size(); ++i) {
        if (i == word.size() || isApostrophe(word.at(i)) || isHyphen(word.at(i))) {
            if (upper >= 2 && lower == 0)
                return false;
            upper = lower = 0;
            continue;
        }
        const QChar c = word.at(i);
        if (c.isUpper()) {
            if (lower > 0)
                return false;
            ++upper;
        } else if (c.isLower()) {
            ++lower;
        }
    }
    return true;
}

bool isHexDigit(QChar c)
{
    return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F');
}

// After a color as the input shows it (IrcFormatter's markers): ␃ and one or
// two digits, a comma and one or two more; ␄ and six hexadecimal digits, a
// comma and six more
qsizetype afterColor(const QString &text, qsizetype i, qsizetype to)
{
    const bool hex = text.at(i) == QChar(0x2404);
    ++i;
    const auto digits = [&](qsizetype at) {
        qsizetype n = 0;
        const qsizetype most = hex ? 6 : 2;
        while (at + n < to && n < most && (hex ? isHexDigit(text.at(at + n)) : text.at(at + n).isDigit()))
            ++n;
        return hex && n < 6 ? 0 : n;
    };
    const qsizetype first = digits(i);
    if (first == 0)
        return i;
    i += first;
    if (i < to && text.at(i) == u',') {
        const qsizetype second = digits(i + 1);
        if (second > 0)
            i += 1 + second;
    }
    return i;
}

// The words of a chunk of text between spaces
void readChunk(const QString &text, qsizetype from, qsizetype to, QList<Word> &out)
{
    if (skipped(QStringView(text).mid(from, to - from)))
        return;
    qsizetype i = from;
    while (i < to) {
        if (text.at(i) == QChar(0x2403) || text.at(i) == QChar(0x2404)) {
            i = afterColor(text, i, to);
            continue;
        }
        if (!isWordChar(text.at(i))) {
            ++i;
            continue;
        }
        const qsizetype start = i;
        while (i < to) {
            const QChar c = text.at(i);
            // An apostrophe or hyphen between two letters: "aujourd'hui", "peut-être"
            if (isWordChar(c) || ((isApostrophe(c) || isHyphen(c)) && i + 1 < to && isWordChar(text.at(i + 1))))
                ++i;
            else
                break;
        }
        const QStringView word = QStringView(text).mid(start, i - start);
        if (checkable(word))
            out.append(Word{start, i - start, word.toString()});
    }
}

void readText(const QString &text, qsizetype from, qsizetype to, QList<Word> &out)
{
    qsizetype i = from;
    while (i < to) {
        while (i < to && text.at(i).isSpace())
            ++i;
        const qsizetype start = i;
        while (i < to && !text.at(i).isSpace())
            ++i;
        if (i > start)
            readChunk(text, start, i, out);
    }
}

// A line from `from`, the code between backticks left out
void readLine(const QString &text, qsizetype from, qsizetype to, QList<Word> &out)
{
    qsizetype i = from;
    while (i < to) {
        const qsizetype open = text.indexOf(u'`', i);
        const qsizetype close = open < 0 || open >= to ? -1 : text.indexOf(u'`', open + 1);
        // No code (an opening backtick alone: not yet)
        if (close < 0 || close >= to) {
            readText(text, i, to, out);
            return;
        }
        readText(text, i, open, out);
        i = close + 1;
    }
}

} // namespace

qsizetype textStart(QStringView line)
{
    if (!line.startsWith(u'/'))
        return 0;
    if (line.startsWith(QLatin1StringView("//")))
        return 1;
    const qsizetype space = line.indexOf(u' ');
    if (space < 0)
        return -1;
    const QString command = line.mid(1, space - 1).toString().toLower();
    const auto is = [&](const char *name) { return command == QLatin1StringView(name); };
    if (is("me") || is("quit") || is("disconnect") || is("away"))
        return space;
    if (is("msg") || is("notice") || is("query") || is("q") || is("kick"))
        return afterArguments(line, space, 1);
    if (is("part") || is("leave") || is("topic"))
        return channelNext(line, space) ? afterArguments(line, space, 1) : space;
    return -1;
}

QList<Word> words(const QString &text)
{
    QList<Word> out;
    qsizetype lineStart = 0;
    while (lineStart <= text.size()) {
        qsizetype lineEnd = text.indexOf(u'\n', lineStart);
        if (lineEnd < 0)
            lineEnd = text.size();
        const qsizetype start = textStart(QStringView(text).mid(lineStart, lineEnd - lineStart));
        if (start >= 0)
            readLine(text, lineStart + start, lineEnd, out);
        lineStart = lineEnd + 1;
    }
    return out;
}

} // namespace SpellText
