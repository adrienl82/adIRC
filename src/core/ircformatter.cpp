// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircformatter.h"

#include <QRegularExpression>
#include <QStringList>

namespace {

const char *const kPalette[16] = {
    "#ffffff", "#000000", "#00007f", "#009300", "#ff0000", "#7f0000", "#9c009c", "#fc7f00",
    "#ffff00", "#00fc00", "#009393", "#00ffff", "#0000fc", "#ff00ff", "#7f7f7f", "#d2d2d2",
};

enum : char16_t {
    Bold = 0x02,
    Color = 0x03,
    HexColor = 0x04,
    Reset = 0x0F,
    Monospace = 0x11,
    Reverse = 0x16,
    Italic = 0x1D,
    Strike = 0x1E,
    Underline = 0x1F,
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

QString IrcFormatter::linkify(const QString &plain, const QString &linkColor)
{
    static const QRegularExpression urlRe(
        QStringLiteral(R"((?:https?|ftp|ircs?)://[^\s<>"]+|www\.[^\s<>"]+)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QString trailing = QStringLiteral(".,;:!?'\")]}>");

    QString out;
    qsizetype last = 0;
    auto it = urlRe.globalMatch(plain);
    while (it.hasNext()) {
        const auto match = it.next();
        QString url = match.captured();
        const qsizetype start = match.capturedStart();
        while (!url.isEmpty() && trailing.contains(url.back())) {
            if (url.back() == u')' && url.count(u'(') >= url.count(u')'))
                break; // keep balanced parentheses (wikipedia links)
            url.chop(1);
        }
        if (url.isEmpty())
            continue;

        out += escape(plain.mid(last, start - last));
        const QString href = url.startsWith(QLatin1String("www."), Qt::CaseInsensitive)
                                 ? QStringLiteral("https://") + url
                                 : url;
        out += QStringLiteral("<a href=\"%1\"><span style=\"color:%2\">%3</span></a>")
                   .arg(href.toHtmlEscaped(), linkColor, url.toHtmlEscaped());
        last = start + url.size();
    }
    out += escape(plain.mid(last));
    return out;
}

QString IrcFormatter::toHtml(const QString &text, const QString &linkColor)
{
    QString out;
    walk(
        text, [](const Style &) {},
        [&](const QString &run, const Style &st) {
            if (st.code) { // as written: no links, no colors
                out += QStringLiteral("<span style=\"%1;background-color:#2b3040;color:#e5c07b\">%2</span>")
                           .arg(kMonoFamilies, escape(run));
                return;
            }
            const QString body = linkify(run, linkColor);
            if (st.isPlain()) {
                out += body;
                return;
            }
            QString fg = st.fg;
            QString bg = st.bg;
            if (st.reverse) {
                fg = st.bg.isEmpty() ? QStringLiteral("#15171c") : st.bg;
                bg = st.fg.isEmpty() ? QStringLiteral("#e6e9ef") : st.fg;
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
    return out;
}

QString IrcFormatter::strip(const QString &text)
{
    QString out;
    walk(text, [](const Style &) {}, [&](const QString &run, const Style &) { out += run; });
    return out;
}
