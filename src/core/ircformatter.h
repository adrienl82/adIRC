// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// Converts mIRC-style formatting codes (bold, italic, colors...) to HTML,
// and edits them in the message being written.
// https://modern.ircdocs.horse/formatting.html
namespace IrcFormatter {

enum Code : char16_t {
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

// The colors of the theme in the HTML made here: links, `code`, the text
// and the background that reverse (^R) swaps when it has no colors of its
// own, and the matches of a search
struct ThemeColors
{
    QString link = QStringLiteral("#7aa2f7");
    QString code = QStringLiteral("#e5c07b");
    QString codeBackground = QStringLiteral("#2b3040");
    QString text = QStringLiteral("#e6e9ef");
    QString background = QStringLiteral("#15171c");
    QString match = QStringLiteral("#ffffff");
    QString matchBackground = QStringLiteral("#3d4475");

    bool operator==(const ThemeColors &) const = default;
};

// The colors from now on, the dark theme's at first. From the thread of
// the interface only.
void setThemeColors(const ThemeColors &colors);
const ThemeColors &themeColors();

// Rich text (Qt subset of HTML) with styles and clickable links, in the
// colors of the theme; links in this color when one is given. The lines of
// a message of several lines go under one another.
QString toHtml(const QString &text, const QString &linkColor = {});
// The same in these colors rather than the theme's: from any thread
QString toHtml(const QString &text, const ThemeColors &colors);

// Plain text with every formatting code removed (the line breaks kept).
QString strip(const QString &text);

// Escapes HTML and turns URLs into links. No IRC formatting handling.
QString linkify(const QString &plain, const QString &linkColor = {});

// The web addresses of the text as toHtml makes links of them, http and
// https (www.example.com as https://www.example.com), each once, in order:
// those a preview can be made of. None in `code`.
QStringList links(const QString &text);
// Every address of the text toHtml makes a link of: those of the web, ftp,
// irc and ircs; each once, in order, none in `code`
QStringList allLinks(const QString &text);

// Color 0 to 15 of the mIRC palette, "#rrggbb"; empty for the others (99 is
// the default color).
QString paletteColor(int index);

// Black or white, whichever reads better on this color ("#rrggbb"): the
// text on a background, when it has no color of its own.
QString textColorOn(const QString &background);

// In the input, a formatting code is a visible character, its "control
// picture" U+2400 + code: ␂ bold, ␃ color, ␏ plain... The line sent has the
// codes again.
bool isFormattingCode(QChar c);
QChar marker(char16_t code);
bool isMarker(QChar c);
QString toMarkers(const QString &text);
QString fromMarkers(const QString &text);

// A line written with markers as the input shows it: the codes (a marker,
// and the numbers of a color after it), and the text in its style.
struct Run
{
    qsizetype start = 0;
    qsizetype length = 0;
    bool code = false;
    QString swatch; // the numbers of a color: that color
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool mono = false;
    bool reverse = false;
    QString fg; // "#rrggbb", empty for the default
    QString bg;
};
QList<Run> markerRuns(const QString &line);

// The input after a formatting command: its text and the selection (the
// cursor when start == end). Each line of the input is a message of its
// own, where the formatting starts again.
struct Edit
{
    QString text;
    qsizetype start = 0;
    qsizetype end = 0;
};

// Bold, Italic, Underline, Strike, Monospace or Reverse on the selection,
// or on what is typed next; again to take it off.
Edit toggle(const QString &text, qsizetype start, qsizetype end, char16_t code);

// The color of the text and of its background (0 to 15, 99 the default, -1
// to leave it), on the selection or on what is typed next.
Edit setColor(const QString &text, qsizetype start, qsizetype end, int fg, int bg);

// Plain text: the selection without its formatting, or what is typed next.
Edit clear(const QString &text, qsizetype start, qsizetype end);

} // namespace IrcFormatter
