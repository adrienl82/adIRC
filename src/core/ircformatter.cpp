// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircformatter.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <iterator>

using namespace IrcFormatter;

namespace {

const char *const kPalette[16] = {
    "#ffffff", "#000000", "#00007f", "#009300", "#ff0000", "#7f0000", "#9c009c", "#fc7f00",
    "#ffff00", "#00fc00", "#009393", "#00ffff", "#0000fc", "#ff00ff", "#7f7f7f", "#d2d2d2",
};

struct Style
{
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool mono = false;
    bool reverse = false;
    bool code = false; // between backticks
    QString fg;
    QString bg;

    bool isPlain() const
    {
        return !bold && !italic && !underline && !strike && !mono && !reverse && !code && fg.isEmpty()
               && bg.isEmpty();
    }
};

const QString kMonoFamilies = QStringLiteral("font-family:'Cascadia Mono','Consolas','Menlo','DejaVu Sans Mono',monospace");

// `code` and ``code with a ` inside``, as in Markdown: a run of backticks
// opens a code span when a run of the same length closes it later on.
struct CodeSpan
{
    qsizetype open;
    qsizetype close;
    qsizetype length;
};

QList<CodeSpan> codeSpans(const QString &text)
{
    QList<std::pair<qsizetype, qsizetype>> runs; // start, length
    for (qsizetype i = 0; i < text.size();) {
        if (text.at(i) != u'`') {
            ++i;
            continue;
        }
        qsizetype end = i;
        while (end < text.size() && text.at(end) == u'`')
            ++end;
        runs.append({i, end - i});
        i = end;
    }
    QList<CodeSpan> spans;
    for (qsizetype a = 0; a < runs.size(); ++a) {
        for (qsizetype b = a + 1; b < runs.size(); ++b) {
            if (runs.at(b).second == runs.at(a).second) {
                spans.append({runs.at(a).first, runs.at(b).first, runs.at(a).second});
                a = b; // on after the closing run
                break;
            }
        }
    }
    return spans;
}

QString colorFor(int index)
{
    if (index >= 0 && index < 16)
        return QLatin1String(kPalette[index]);
    return {}; // 99 = default, extended colors not supported yet
}

int readDigits(const QString &s, qsizetype &i)
{
    int value = -1;
    for (int count = 0; count < 2 && i < s.size() && s.at(i).isDigit(); ++count, ++i)
        value = (value < 0 ? 0 : value * 10) + s.at(i).digitValue();
    return value;
}

QString readHex(const QString &s, qsizetype &i)
{
    if (i + 6 > s.size())
        return {};
    for (qsizetype k = i; k < i + 6; ++k) {
        const QChar c = s.at(k);
        if (!c.isDigit() && !(c.toLower() >= u'a' && c.toLower() <= u'f'))
            return {};
    }
    const QString hex = u'#' + s.mid(i, 6);
    i += 6;
    return hex;
}

QString escape(const QString &s)
{
    QString out = s.toHtmlEscaped();
    // Keep runs of spaces (ASCII art, alignment)
    out.replace(QLatin1String("  "), QLatin1String(" &nbsp;"));
    return out;
}

// Walks the text, calling onStyle(style) whenever the style changes and
// onText(QString) for every run of printable text. With `withCode`, the
// backticks of code spans are left out and their text has Style::code.
// A message of several lines (draft/multiline) has its line breaks: each
// starts a run, each line plain as it was sent (a code span goes on).
template <typename StyleFn, typename TextFn>
void walk(const QString &text, StyleFn onStyle, TextFn onText, bool withCode = false)
{
    Style st;
    QString run;
    auto flush = [&] {
        if (!run.isEmpty()) {
            onText(run, st);
            run.clear();
        }
    };

    const QList<CodeSpan> spans = withCode ? codeSpans(text) : QList<CodeSpan>();
    qsizetype span = 0;
    for (qsizetype i = 0; i < text.size();) {
        if (span < spans.size()) {
            const CodeSpan &cs = spans.at(span);
            if (i == cs.open || i == cs.close) {
                flush();
                st.code = i == cs.open;
                i += cs.length;
                if (i > cs.close)
                    ++span;
                continue;
            }
        }
        const char16_t c = text.at(i).unicode();
        switch (c) {
        case Bold:      flush(); st.bold = !st.bold; ++i; break;
        case Italic:    flush(); st.italic = !st.italic; ++i; break;
        case Underline: flush(); st.underline = !st.underline; ++i; break;
        case Strike:    flush(); st.strike = !st.strike; ++i; break;
        case Monospace: flush(); st.mono = !st.mono; ++i; break;
        case Reverse:   flush(); st.reverse = !st.reverse; ++i; break;
        case Reset:     flush(); st = Style(); ++i; break;
        case Color: {
            flush();
            ++i;
            const int fg = readDigits(text, i);
            if (fg < 0) {
                st.fg.clear();
                st.bg.clear();
                break;
            }
            st.fg = colorFor(fg);
            if (i + 1 < text.size() && text.at(i) == u',' && text.at(i + 1).isDigit()) {
                ++i;
                st.bg = colorFor(readDigits(text, i));
            }
            break;
        }
        case HexColor: {
            flush();
            ++i;
            const QString fg = readHex(text, i);
            if (fg.isEmpty()) {
                st.fg.clear();
                st.bg.clear();
                break;
            }
            st.fg = fg;
            if (i < text.size() && text.at(i) == u',') {
                qsizetype j = i + 1;
                const QString bg = readHex(text, j);
                if (!bg.isEmpty()) {
                    st.bg = bg;
                    i = j;
                }
            }
            break;
        }
        case u'\n': {
            flush();
            const bool code = st.code;
            st = Style();
            st.code = code;
            run += text.at(i);
            ++i;
            break;
        }
        default:
            if (c < 0x20) { // other control characters are dropped
                ++i;
                break;
            }
            run += text.at(i);
            ++i;
        }
    }
    flush();
    onStyle(st);
}

} // namespace

namespace {

IrcFormatter::ThemeColors &theme()
{
    static IrcFormatter::ThemeColors colors;
    return colors;
}

} // namespace

void IrcFormatter::setThemeColors(const ThemeColors &colors)
{
    theme() = colors;
}

const IrcFormatter::ThemeColors &IrcFormatter::themeColors()
{
    return theme();
}

namespace {

// A URL in plain text: where it is, and where it leads
struct UrlMatch
{
    qsizetype start = 0;
    QString text;
    QString href;
};

QList<UrlMatch> findUrls(const QString &plain)
{
    static const QRegularExpression urlRe(
        QStringLiteral(R"((?:https?|ftp|ircs?)://[^\s<>"]+|www\.[^\s<>"]+)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QString trailing = QStringLiteral(".,;:!?'\")]}>");

    QList<UrlMatch> urls;
    auto it = urlRe.globalMatch(plain);
    while (it.hasNext()) {
        const auto match = it.next();
        QString url = match.captured();
        while (!url.isEmpty() && trailing.contains(url.back())) {
            if (url.back() == u')' && url.count(u'(') >= url.count(u')'))
                break; // keep balanced parentheses (wikipedia links)
            url.chop(1);
        }
        if (url.isEmpty())
            continue;
        const QString href = url.startsWith(QLatin1String("www."), Qt::CaseInsensitive)
                                 ? QStringLiteral("https://") + url
                                 : url;
        urls.append({match.capturedStart(), url, href});
    }
    return urls;
}

} // namespace

QString IrcFormatter::linkify(const QString &plain, const QString &linkColor)
{
    QString out;
    qsizetype last = 0;
    for (const UrlMatch &url : findUrls(plain)) {
        out += escape(plain.mid(last, url.start - last));
        out += QStringLiteral("<a href=\"%1\"><span style=\"color:%2\">%3</span></a>")
                   .arg(url.href.toHtmlEscaped(), linkColor.isEmpty() ? theme().link : linkColor,
                        url.text.toHtmlEscaped());
        last = url.start + url.text.size();
    }
    out += escape(plain.mid(last));
    return out;
}

namespace {

// The addresses of the text that toHtml links, each once, in order; those
// of the web only when `webOnly`
QStringList linksOf(const QString &text, bool webOnly)
{
    QStringList out;
    walk(
        text, [](const Style &) {},
        [&](const QString &run, const Style &st) {
            if (st.code)
                return;
            for (const UrlMatch &url : findUrls(run)) {
                const bool web = url.href.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
                                 || url.href.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
                if ((web || !webOnly) && !out.contains(url.href))
                    out << url.href;
            }
        },
        true);
    return out;
}

} // namespace

QStringList IrcFormatter::links(const QString &text)
{
    return linksOf(text, true);
}

QStringList IrcFormatter::allLinks(const QString &text)
{
    return linksOf(text, false);
}

namespace {

// toHtml in these colors, its links in `linkColor`
QString html(const QString &text, const IrcFormatter::ThemeColors &colors, const QString &linkColor)
{
    QString out;
    walk(
        text, [](const Style &) {},
        [&](const QString &run, const Style &st) {
            if (st.code) { // as written: no links, no colors
                out += QStringLiteral("<span style=\"%1;background-color:%2;color:%3\">%4</span>")
                           .arg(kMonoFamilies, colors.codeBackground, colors.code, escape(run));
                return;
            }
            const QString body = IrcFormatter::linkify(run, linkColor);
            if (st.isPlain()) {
                out += body;
                return;
            }
            QString fg = st.fg;
            QString bg = st.bg;
            if (st.reverse) {
                fg = st.bg.isEmpty() ? colors.background : st.bg;
                bg = st.fg.isEmpty() ? colors.text : st.fg;
            } else if (fg.isEmpty() && !bg.isEmpty()) {
                fg = textColorOn(bg); // the color of the theme may not show on it
            }
            QStringList css;
            if (!fg.isEmpty())
                css << QStringLiteral("color:") + fg;
            if (!bg.isEmpty())
                css << QStringLiteral("background-color:") + bg;
            if (st.bold)
                css << QStringLiteral("font-weight:600");
            if (st.italic)
                css << QStringLiteral("font-style:italic");
            if (st.underline || st.strike) {
                QStringList deco;
                if (st.underline)
                    deco << QStringLiteral("underline");
                if (st.strike)
                    deco << QStringLiteral("line-through");
                css << QStringLiteral("text-decoration:") + deco.join(u' ');
            }
            if (st.mono)
                css << kMonoFamilies;
            out += QStringLiteral("<span style=\"%1\">%2</span>").arg(css.join(u';'), body);
        },
        true);
    // The lines of a message of several lines, their indent kept
    out.replace(QLatin1String("\n "), QLatin1String("<br>&nbsp;"));
    out.replace(u'\n', QLatin1String("<br>"));
    return out;
}

} // namespace

QString IrcFormatter::toHtml(const QString &text, const QString &linkColor)
{
    return html(text, theme(), linkColor.isEmpty() ? theme().link : linkColor);
}

QString IrcFormatter::toHtml(const QString &text, const ThemeColors &colors)
{
    return html(text, colors, colors.link);
}

QString IrcFormatter::strip(const QString &text)
{
    QString out;
    walk(text, [](const Style &) {}, [&](const QString &run, const Style &) { out += run; });
    return out;
}

QString IrcFormatter::paletteColor(int index)
{
    return colorFor(index);
}

QString IrcFormatter::textColorOn(const QString &background)
{
    bool ok = false;
    const uint rgb = QStringView(background).mid(1).toUInt(&ok, 16);
    if (!ok || background.size() != 7)
        return {};
    const double luminance = (0.299 * ((rgb >> 16) & 0xff) + 0.587 * ((rgb >> 8) & 0xff) + 0.114 * (rgb & 0xff)) / 255;
    return luminance > 0.55 ? QStringLiteral("#000000") : QStringLiteral("#ffffff");
}

// ---------------------------------------------------------------------------
// The input: the codes written as markers
// ---------------------------------------------------------------------------

namespace {

constexpr char16_t kMarkerBase = 0x2400;

constexpr char16_t kToggles[] = {Bold, Italic, Underline, Strike, Monospace, Reverse};

bool isToggle(char16_t code)
{
    return std::find(std::begin(kToggles), std::end(kToggles), code) != std::end(kToggles);
}

// A piece of a line written with markers: a code (its marker, and the
// numbers of a color after it), or text
struct Token
{
    qsizetype start = 0;
    qsizetype end = 0;
    char16_t code = 0; // 0: text
    int fg = -1;       // Color: the numbers written, -1 when there are none
    int bg = -1;
    QString fgHex;     // HexColor, "#rrggbb"
    QString bgHex;
    qsizetype fgAt = -1; // where the numbers are
    qsizetype fgLength = 0;
    qsizetype bgAt = -1;
    qsizetype bgLength = 0;

    bool isCode() const { return code != 0; }
    bool isColor() const { return code == Color || code == HexColor; }
    // Both colors (or none): the colors before it no longer show
    bool setsBothColors() const
    {
        return (code == Color && (fg < 0 || bg >= 0)) || (code == HexColor && (fgHex.isEmpty() || !bgHex.isEmpty()));
    }
};

QList<Token> tokenize(const QString &line)
{
    QList<Token> tokens;
    qsizetype i = 0;
    while (i < line.size()) {
        Token t;
        t.start = i;
        if (isMarker(line.at(i))) {
            t.code = char16_t(line.at(i).unicode() - kMarkerBase);
            ++i;
            if (t.code == Color) {
                const qsizetype at = i;
                t.fg = readDigits(line, i);
                if (t.fg >= 0) {
                    t.fgAt = at;
                    t.fgLength = i - at;
                    if (i + 1 < line.size() && line.at(i) == u',' && line.at(i + 1).isDigit()) {
                        t.bgAt = ++i;
                        t.bg = readDigits(line, i);
                        t.bgLength = i - t.bgAt;
                    }
                }
            } else if (t.code == HexColor) {
                const qsizetype at = i;
                t.fgHex = readHex(line, i);
                if (!t.fgHex.isEmpty()) {
                    t.fgAt = at;
                    t.fgLength = 6;
                    if (i < line.size() && line.at(i) == u',') {
                        qsizetype j = i + 1;
                        t.bgHex = readHex(line, j);
                        if (!t.bgHex.isEmpty()) {
                            t.bgAt = i + 1;
                            t.bgLength = 6;
                            i = j;
                        }
                    }
                }
            }
        } else {
            while (i < line.size() && !isMarker(line.at(i)))
                ++i;
        }
        t.end = i;
        tokens.append(t);
    }
    return tokens;
}

// The styles and colors at a point of a line
struct State
{
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool mono = false;
    bool reverse = false;
    int fg = -1; // a color number, -1 for the default
    int bg = -1;
    QString fgHex; // the color shown, also from a HexColor code
    QString bgHex;

    bool has(char16_t code) const
    {
        switch (code) {
        case Bold: return bold;
        case Italic: return italic;
        case Underline: return underline;
        case Strike: return strike;
        case Monospace: return mono;
        case Reverse: return reverse;
        default: return false;
        }
    }

    void flip(char16_t code)
    {
        switch (code) {
        case Bold: bold = !bold; break;
        case Italic: italic = !italic; break;
        case Underline: underline = !underline; break;
        case Strike: strike = !strike; break;
        case Monospace: mono = !mono; break;
        case Reverse: reverse = !reverse; break;
        default: break;
        }
    }

    bool hasBackground() const { return bg >= 0 || !bgHex.isEmpty(); }
    bool hasColor() const { return fg >= 0 || !fgHex.isEmpty() || hasBackground(); }
    bool isPlain() const { return !bold && !italic && !underline && !strike && !mono && !reverse && !hasColor(); }
    bool sameBackground(const State &other) const { return bg == other.bg && bgHex == other.bgHex; }

    void clearColors()
    {
        fg = bg = -1;
        fgHex.clear();
        bgHex.clear();
    }

    void apply(const Token &t)
    {
        switch (t.code) {
        case 0:
            break;
        case Reset:
            *this = State();
            break;
        case Color:
            if (t.fg < 0) {
                clearColors();
                break;
            }
            fg = t.fg == 99 ? -1 : t.fg;
            fgHex = colorFor(t.fg);
            if (t.bg >= 0) {
                bg = t.bg == 99 ? -1 : t.bg;
                bgHex = colorFor(t.bg);
            }
            break;
        case HexColor:
            if (t.fgHex.isEmpty()) {
                clearColors();
                break;
            }
            fg = -1;
            fgHex = t.fgHex;
            if (!t.bgHex.isEmpty()) {
                bg = -1;
                bgHex = t.bgHex;
            }
            break;
        default:
            flip(t.code);
        }
    }
};

QString number(int n)
{
    return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0'));
}

// A color code: the text color (-1: the default) and, when >= 0, the background
QString colorCode(int fg, int bg)
{
    QString code = marker(Color) + number(fg < 0 ? 99 : fg);
    if (bg >= 0)
        code += u',' + number(bg);
    return code;
}

QString toggleMarkers(const State &st)
{
    QString markers;
    for (const char16_t code : kToggles) {
        if (st.has(code))
            markers += marker(code);
    }
    return markers;
}

// The code that gives the colors of `st` again, from other colors (or
// none); `clearBackground` when a background there must go
QString colorsAgain(const State &st, bool clearBackground)
{
    if (!st.hasColor())
        return QString(marker(Color));
    if ((st.fg < 0 && !st.fgHex.isEmpty()) || (st.bg < 0 && !st.bgHex.isEmpty())) {
        // From a hex code: after the colors are reset
        QString code(marker(Color));
        if (!st.fgHex.isEmpty()) {
            code += marker(HexColor) + st.fgHex.mid(1);
            if (!st.bgHex.isEmpty())
                code += u',' + st.bgHex.mid(1);
        }
        return code;
    }
    if (st.bg < 0 && clearBackground)
        return marker(Color) + colorCode(st.fg, -1);
    return colorCode(st.fg, st.bg);
}

bool startsWithDigit(const QString &s)
{
    return !s.isEmpty() && s.at(0).isDigit();
}

bool startsWithCommaDigit(const QString &s)
{
    return s.size() > 1 && s.at(0) == u',' && s.at(1).isDigit();
}

// Codes that end with a color code and its text color only: a comma and a
// digit after them would be read as its background
bool endsWithTextColor(const QString &codes)
{
    const QList<Token> tokens = tokenize(codes);
    return !tokens.isEmpty() && tokens.last().code == Color && tokens.last().fg >= 0 && tokens.last().bg < 0;
}

// The line where a formatting command applies, in tokens cut at the selection
struct Segment
{
    qsizetype offset = 0; // of the line in the text
    QString line;
    QList<Token> tokens;
    qsizetype first = 0; // the tokens of the selection: [first, last)
    qsizetype last = 0;
};

Segment segmentOf(const QString &text, qsizetype start, qsizetype end)
{
    Segment seg;
    seg.offset = start > 0 ? text.lastIndexOf(u'\n', start - 1) + 1 : 0;
    qsizetype lineEnd = text.indexOf(u'\n', start);
    if (lineEnd < 0)
        lineEnd = text.size();
    seg.line = text.mid(seg.offset, lineEnd - seg.offset);
    qsizetype from = start - seg.offset;
    qsizetype to = qMin(end, lineEnd) - seg.offset;
    const QList<Token> tokens = tokenize(seg.line);
    // A position in a code goes after it
    for (const Token &t : tokens) {
        if (t.isCode() && t.start < from && from < t.end)
            from = t.end;
        if (t.isCode() && t.start < to && to < t.end)
            to = t.end;
    }
    to = qMax(from, to);
    for (Token t : tokens) {
        for (const qsizetype at : {from, to}) {
            if (!t.isCode() && t.start < at && at < t.end) {
                Token head = t;
                head.end = at;
                seg.tokens.append(head);
                t.start = at;
            }
        }
        seg.tokens.append(t);
    }
    seg.first = seg.tokens.size();
    seg.last = seg.tokens.size();
    for (qsizetype k = seg.tokens.size() - 1; k >= 0; --k) {
        if (seg.tokens.at(k).start >= from)
            seg.first = k;
        if (seg.tokens.at(k).start >= to)
            seg.last = k;
    }
    return seg;
}

State stateAt(const Segment &seg, qsizetype k, const QSet<qsizetype> &removed = {})
{
    State st;
    for (qsizetype i = 0; i < k; ++i) {
        if (!removed.contains(i))
            st.apply(seg.tokens.at(i));
    }
    return st;
}

// The codes right before token k, with no text in between, up to a Reset
// (left out): the first of them
qsizetype codesBefore(const Segment &seg, qsizetype k)
{
    while (k > 0 && seg.tokens.at(k - 1).isCode() && seg.tokens.at(k - 1).code != Reset)
        --k;
    return k;
}

// The codes from token k on, before any text, up to a Reset (left out) and
// not past `limit`: the token after them
qsizetype codesAfter(const Segment &seg, qsizetype k, qsizetype limit)
{
    while (k < limit && seg.tokens.at(k).isCode() && seg.tokens.at(k).code != Reset)
        ++k;
    return k;
}

bool resetFollows(const Segment &seg, qsizetype k)
{
    for (; k < seg.tokens.size() && seg.tokens.at(k).isCode(); ++k) {
        if (seg.tokens.at(k).code == Reset)
            return true;
    }
    return false;
}

bool textAfter(const Segment &seg, qsizetype k)
{
    for (; k < seg.tokens.size(); ++k) {
        if (!seg.tokens.at(k).isCode())
            return true;
    }
    return false;
}

// Whether the colors are set again after token k, before any text: then the
// colors there now (`now`) do not show, where `wanted` should
bool colorsSetAfter(const Segment &seg, qsizetype k, const State &now, const State &wanted)
{
    for (; k < seg.tokens.size() && seg.tokens.at(k).isCode(); ++k) {
        const Token &t = seg.tokens.at(k);
        if (t.code == Reset || (t.isColor() && t.setsBothColors()))
            return true;
        if (t.isColor())
            return now.sameBackground(wanted);
    }
    return false;
}

// The line without the tokens removed: before the selection, in it, after it
struct Pieces
{
    QString head;
    QString inner;
    QString tail;
};

Pieces piecesOf(const Segment &seg, const QSet<qsizetype> &removed)
{
    Pieces p;
    for (qsizetype k = 0; k < seg.tokens.size(); ++k) {
        if (removed.contains(k))
            continue;
        const Token &t = seg.tokens.at(k);
        QString &piece = k < seg.first ? p.head : k < seg.last ? p.inner : p.tail;
        piece += QStringView(seg.line).mid(t.start, t.end - t.start);
    }
    return p;
}

// The text with the line put together again, codes added around the selection
IrcFormatter::Edit join(const QString &text, const Segment &seg, const Pieces &p, const QString &open,
                        const QString &close)
{
    QString out = text;
    out.replace(seg.offset, seg.line.size(), p.head + open + p.inner + close + p.tail);
    const qsizetype start = seg.offset + p.head.size() + open.size();
    return {out, start, start + p.inner.size()};
}

IrcFormatter::Edit toggleIn(const QString &text, qsizetype start, qsizetype end, char16_t code)
{
    const Segment seg = segmentOf(text, start, end);
    QSet<qsizetype> removed;
    // The same code with no text in between: the two go instead
    auto find = [&](qsizetype from, qsizetype to, bool backward) {
        for (qsizetype i = 0; i < to - from; ++i) {
            const qsizetype k = backward ? to - 1 - i : from + i;
            if (seg.tokens.at(k).code == code && !removed.contains(k))
                return k;
        }
        return qsizetype(-1);
    };
    const QString m(marker(code));
    QString open;
    QString close;
    if (seg.first == seg.last) {
        // What is typed next, without changing the text after it
        const qsizetype before = find(codesBefore(seg, seg.first), seg.first, true);
        if (!textAfter(seg, seg.last)) {
            if (before >= 0)
                removed << before;
            else
                open = m;
        } else {
            const qsizetype after = find(seg.first, codesAfter(seg, seg.first, seg.tokens.size()), false);
            if (before >= 0)
                removed << before;
            else
                open = m;
            if (after >= 0)
                removed << after;
            else
                close = m;
        }
        return join(text, seg, piecesOf(seg, removed), open, close);
    }
    // Where the selection starts: a code right before it, or at its start
    qsizetype k = find(codesBefore(seg, seg.first), seg.first, true);
    if (k < 0)
        k = find(seg.first, codesAfter(seg, seg.first, seg.last), false);
    if (k >= 0)
        removed << k;
    else
        open = m;
    // Where it ends: a code right after it, or at its end
    k = find(seg.last, codesAfter(seg, seg.last, seg.tokens.size()), false);
    if (k < 0)
        k = find(qMax(seg.first, codesBefore(seg, seg.last)), seg.last, true);
    if (k >= 0)
        removed << k;
    else
        close = m;
    return join(text, seg, piecesOf(seg, removed), open, close);
}

IrcFormatter::Edit setColorIn(const QString &text, qsizetype start, qsizetype end, int fg, int bg)
{
    const Segment seg = segmentOf(text, start, end);
    // The colors right before and in the selection give way to the new ones
    QSet<qsizetype> removed;
    for (qsizetype k = codesBefore(seg, seg.first); k < seg.last; ++k) {
        if (seg.tokens.at(k).isColor())
            removed << k;
    }
    const State atStart = stateAt(seg, seg.first);
    const State atEnd = stateAt(seg, seg.last);
    const State without = stateAt(seg, seg.first, removed);

    const int textColor = fg >= 0 ? fg : atStart.fg >= 0 ? atStart.fg : 99;
    int background = bg >= 0 ? bg : atStart.bg;
    if (background < 0 && without.hasBackground())
        background = 99; // that of the codes replaced goes
    QString open = textColor == 99 && (background < 0 || background == 99) ? QString(marker(Color))
                                                                             : colorCode(textColor, background);
    State now = without;
    for (const Token &t : tokenize(open))
        now.apply(t);

    QString close;
    if ((seg.first != seg.last || textAfter(seg, seg.last)) && !colorsSetAfter(seg, seg.last, now, atEnd))
        close = colorsAgain(atEnd, !now.sameBackground(atEnd));

    const Pieces p = piecesOf(seg, removed);
    // Digits after a code would be read as its numbers
    if (close == QString(marker(Color)) && startsWithDigit(p.tail))
        close = marker(Reset) + toggleMarkers(atEnd);
    else if (endsWithTextColor(close) && startsWithCommaDigit(p.tail))
        close += u',' + number(atEnd.bg >= 0 ? atEnd.bg : 99);
    const QString next = p.inner + close + p.tail;
    if (open == QString(marker(Color)) && startsWithDigit(next))
        open = colorCode(99, background == 99 ? 99 : -1);
    else if (endsWithTextColor(open) && startsWithCommaDigit(next))
        open += QStringLiteral(",99");
    return join(text, seg, p, open, close);
}

IrcFormatter::Edit clearIn(const QString &text, qsizetype start, qsizetype end)
{
    const Segment seg = segmentOf(text, start, end);
    QSet<qsizetype> removed;
    const bool after = textAfter(seg, seg.last);
    if (seg.first == seg.last && after) {
        // What is typed next: plain, then the formatting of the text after
        const State st = stateAt(seg, seg.first);
        if (st.isPlain()) {
            const qsizetype cursor = seg.offset + seg.tokens.at(seg.first).start;
            return {text, cursor, cursor};
        }
        QString close = toggleMarkers(st);
        if (st.hasColor())
            close.prepend(colorsAgain(st, false));
        return join(text, seg, piecesOf(seg, removed), QString(marker(Reset)), close);
    }
    // The codes right before and in the selection go
    for (qsizetype k = codesBefore(seg, seg.first); k < seg.last; ++k) {
        if (seg.tokens.at(k).isCode())
            removed << k;
    }
    const State without = stateAt(seg, seg.first, removed);
    const QString open = without.isPlain() ? QString() : QString(marker(Reset));
    QString close;
    if (after && !resetFollows(seg, seg.last)) {
        // The text after keeps its formatting
        const State atEnd = stateAt(seg, seg.last);
        if (atEnd.hasColor() && !colorsSetAfter(seg, seg.last, State(), atEnd))
            close = colorsAgain(atEnd, false);
        const qsizetype codes = codesAfter(seg, seg.last, seg.tokens.size());
        for (const char16_t code : kToggles) {
            if (!atEnd.has(code))
                continue;
            qsizetype found = -1;
            for (qsizetype k = seg.last; k < codes && found < 0; ++k) {
                if (seg.tokens.at(k).code == code && !removed.contains(k))
                    found = k;
            }
            if (found >= 0)
                removed << found; // toggled twice
            else
                close += marker(code);
        }
    }
    const Pieces p = piecesOf(seg, removed);
    if (endsWithTextColor(close) && startsWithCommaDigit(p.tail))
        close += QStringLiteral(",99");
    return join(text, seg, p, open, close);
}

// An edit on each line of the selection, the last one first: the positions
// before it do not move
template <typename EditFn>
IrcFormatter::Edit eachLine(const QString &text, qsizetype start, qsizetype end, EditFn edit)
{
    start = qBound<qsizetype>(0, start, text.size());
    end = qBound(start, end, text.size());
    if (start == end)
        return edit(text, start, end);
    QList<std::pair<qsizetype, qsizetype>> parts;
    for (qsizetype from = start; from < end;) {
        qsizetype lineEnd = text.indexOf(u'\n', from);
        if (lineEnd < 0 || lineEnd > end)
            lineEnd = end;
        if (lineEnd > from)
            parts.append({from, lineEnd});
        from = lineEnd + 1;
    }
    IrcFormatter::Edit result{text, start, end};
    for (qsizetype i = parts.size() - 1; i >= 0; --i) {
        const qsizetype size = result.text.size();
        const IrcFormatter::Edit e = edit(result.text, parts.at(i).first, parts.at(i).second);
        if (i == parts.size() - 1)
            result.end = e.end;
        else
            result.end += e.text.size() - size;
        result.start = e.start;
        result.text = e.text;
    }
    return result;
}

} // namespace

bool IrcFormatter::isFormattingCode(QChar c)
{
    switch (c.unicode()) {
    case Bold:
    case Color:
    case HexColor:
    case Reset:
    case Monospace:
    case Reverse:
    case Italic:
    case Strike:
    case Underline:
        return true;
    default:
        return false;
    }
}

QChar IrcFormatter::marker(char16_t code)
{
    return QChar(char16_t(kMarkerBase + code));
}

bool IrcFormatter::isMarker(QChar c)
{
    const char16_t u = c.unicode();
    return u >= kMarkerBase && u < kMarkerBase + 0x20 && isFormattingCode(QChar(char16_t(u - kMarkerBase)));
}

QString IrcFormatter::toMarkers(const QString &text)
{
    QString out = text;
    for (QChar &c : out) {
        if (isFormattingCode(c))
            c = marker(c.unicode());
    }
    return out;
}

QString IrcFormatter::fromMarkers(const QString &text)
{
    QString out = text;
    for (QChar &c : out) {
        if (isMarker(c))
            c = QChar(char16_t(c.unicode() - kMarkerBase));
    }
    return out;
}

QList<IrcFormatter::Run> IrcFormatter::markerRuns(const QString &line)
{
    QList<Run> runs;
    State st;
    for (const Token &t : tokenize(line)) {
        if (!t.isCode()) {
            Run r;
            r.start = t.start;
            r.length = t.end - t.start;
            r.bold = st.bold;
            r.italic = st.italic;
            r.underline = st.underline;
            r.strike = st.strike;
            r.mono = st.mono;
            r.reverse = st.reverse;
            r.fg = st.fgHex;
            r.bg = st.bgHex;
            runs.append(r);
            continue;
        }
        auto code = [&](qsizetype start, qsizetype length, const QString &swatch) {
            Run r;
            r.start = start;
            r.length = length;
            r.code = true;
            r.swatch = swatch;
            runs.append(r);
        };
        code(t.start, 1, {});
        if (t.fgAt >= 0) {
            code(t.fgAt, t.fgLength, t.code == Color ? colorFor(t.fg) : t.fgHex);
            if (t.bgAt >= 0) {
                code(t.bgAt - 1, 1, {}); // the comma
                code(t.bgAt, t.bgLength, t.code == Color ? colorFor(t.bg) : t.bgHex);
            }
        }
        st.apply(t);
    }
    return runs;
}

IrcFormatter::Edit IrcFormatter::toggle(const QString &text, qsizetype start, qsizetype end, char16_t code)
{
    if (!isToggle(code))
        return {text, start, end};
    return eachLine(text, start, end,
                    [code](const QString &t, qsizetype s, qsizetype e) { return toggleIn(t, s, e, code); });
}

IrcFormatter::Edit IrcFormatter::setColor(const QString &text, qsizetype start, qsizetype end, int fg, int bg)
{
    if (fg > 99 || bg > 99 || (fg < 0 && bg < 0))
        return {text, start, end};
    return eachLine(text, start, end,
                    [fg, bg](const QString &t, qsizetype s, qsizetype e) { return setColorIn(t, s, e, fg, bg); });
}

IrcFormatter::Edit IrcFormatter::clear(const QString &text, qsizetype start, qsizetype end)
{
    return eachLine(text, start, end, [](const QString &t, qsizetype s, qsizetype e) { return clearIn(t, s, e); });
}
