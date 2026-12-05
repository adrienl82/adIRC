// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircformatter.h"

#include <QHash>
#include <QTest>

using namespace IrcFormatter;

namespace {

// The tests write the markers in ASCII: * bold, / italic, _ underline,
// ~ strike, = monospace, ^ reverse, % color, # hex color, ! plain; and the
// selection [like this], or the cursor |
const QHash<QChar, char16_t> kSigns = {
    {u'*', Bold},      {u'/', Italic},  {u'_', Underline}, {u'~', Strike}, {u'=', Monospace},
    {u'^', Reverse},   {u'%', Color},   {u'#', HexColor},  {u'!', Reset},
};

struct Input
{
    QString text;
    qsizetype start = -1;
    qsizetype end = -1;
};

Input parse(const QString &written)
{
    Input in;
    for (const QChar c : written) {
        if (c == u'[') {
            in.start = in.text.size();
        } else if (c == u']') {
            in.end = in.text.size();
        } else if (c == u'|') {
            in.start = in.end = in.text.size();
        } else {
            const auto sign = kSigns.constFind(c);
            in.text += sign != kSigns.cend() ? marker(*sign) : c;
        }
    }
    if (in.start < 0)
        in.start = in.end = in.text.size();
    return in;
}

QString written(const Edit &e)
{
    QString out;
    for (qsizetype i = 0; i <= e.text.size(); ++i) {
        if (e.start == e.end && i == e.start)
            out += u'|';
        else if (i == e.start)
            out += u'[';
        else if (i == e.end)
            out += u']';
        if (i == e.text.size())
            break;
        QChar c = e.text.at(i);
        for (auto sign = kSigns.cbegin(); sign != kSigns.cend(); ++sign) {
            if (marker(sign.value()) == c)
                c = sign.key();
        }
        out += c;
    }
    return out;
}

} // namespace

class TestFormatting : public QObject
{
    Q_OBJECT

private slots:
    void markers()
    {
        const QString codes = QStringLiteral("\x02" "b\x02 \x03" "04,01c\x0F \x1D\x1F\x1E\x11\x16\x04" "ff0000");
        const QString shown = toMarkers(codes);
        QCOMPARE(shown, QStringLiteral("␂b␂ ␃04,01c␏ ␝␟␞␑␖␄ff0000"));
        QCOMPARE(fromMarkers(shown), codes);
        // Other control characters are not formatting
        QCOMPARE(toMarkers(QStringLiteral("\x01" "ACTION x\x01\x07")), QStringLiteral("\x01" "ACTION x\x01\x07"));
        QCOMPARE(fromMarkers(QStringLiteral("␀␇ ␂")), QStringLiteral("␀␇ \x02"));
        QVERIFY(isMarker(QChar(u'␂')));
        QVERIFY(!isMarker(QChar(u'␀')));
        QVERIFY(!isMarker(QChar(u'B')));
        QCOMPARE(paletteColor(4), QStringLiteral("#ff0000"));
        QCOMPARE(paletteColor(99), QString());
        // The text on a background with no color of its own
        QCOMPARE(textColorOn(QStringLiteral("#ffff00")), QStringLiteral("#000000"));
        QCOMPARE(textColorOn(QStringLiteral("#00007f")), QStringLiteral("#ffffff"));
        QCOMPARE(textColorOn(QStringLiteral("red")), QString());
        QVERIFY(toHtml(QStringLiteral("\x03" "99,08yellow")).contains(QLatin1String("color:#000000;background-color:#ffff00")));
        QVERIFY(!toHtml(QStringLiteral("\x03" "04,08red")).contains(QLatin1String("#000000")));
    }

    void runs()
    {
        const QList<Run> runs = markerRuns(QStringLiteral("a␂b␃04,08c␏d"));
        QCOMPARE(runs.size(), 10);
        auto text = [&](int i, qsizetype start, bool bold, const char *fg, const char *bg) {
            const Run &r = runs.at(i);
            QVERIFY2(!r.code && r.start == start && r.length == 1, qPrintable(QString::number(i)));
            QCOMPARE(r.bold, bold);
            QCOMPARE(r.fg, QLatin1String(fg));
            QCOMPARE(r.bg, QLatin1String(bg));
        };
        auto code = [&](int i, qsizetype start, qsizetype length, const char *swatch) {
            const Run &r = runs.at(i);
            QVERIFY2(r.code && r.start == start && r.length == length, qPrintable(QString::number(i)));
            QCOMPARE(r.swatch, QLatin1String(swatch));
        };
        text(0, 0, false, "", "");
        code(1, 1, 1, "");
        text(2, 2, true, "", "");
        code(3, 3, 1, "");
        code(4, 4, 2, "#ff0000");
        code(5, 6, 1, ""); // the comma
        code(6, 7, 2, "#ffff00");
        text(7, 9, true, "#ff0000", "#ffff00");
        code(8, 10, 1, "");
        text(9, 11, false, "", "");

        // 99 is the default: no swatch; a hex color has one
        const QList<Run> others = markerRuns(QStringLiteral("␃99x␄00ff00y"));
        QCOMPARE(others.at(1).swatch, QString());
        QCOMPARE(others.at(2).fg, QString());
        QCOMPARE(others.at(4).swatch, QStringLiteral("#00ff00"));
        QCOMPARE(others.at(5).fg, QStringLiteral("#00ff00"));
    }

    void toggles_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("code");
        QTest::addColumn<QString>("expected");

        // At the cursor: what is typed next
        QTest::newRow("at the end") << "hello |" << int(Bold) << "hello *|";
        QTest::newRow("twice") << "hello *|" << int(Bold) << "hello |";
        QTest::newRow("ends it") << "hello *bold|" << int(Bold) << "hello *bold*|";
        QTest::newRow("in the middle") << "hello |world" << int(Bold) << "hello *|*world";
        QTest::newRow("in the middle twice") << "hello *|*world" << int(Bold) << "hello |world";
        QTest::newRow("before bold text") << "*|hello" << int(Bold) << "|*hello";
        QTest::newRow("before a marker") << "hello |*world" << int(Bold) << "hello *|world";
        // The selection
        QTest::newRow("selection") << "ab [cd]" << int(Italic) << "ab /[cd]/";
        QTest::newRow("off") << "x*[sel]*y" << int(Bold) << "x[sel]y";
        QTest::newRow("off with its markers") << "[*sel*]" << int(Bold) << "[sel]";
        QTest::newRow("end of bold text") << "*hello [world]*" << int(Bold) << "*hello *[world]";
        QTest::newRow("after bold text") << "*hello* [world]" << int(Bold) << "*hello* *[world]*";
        QTest::newRow("joins bold text") << "*hello *[world]" << int(Bold) << "*hello [world]*";
        QTest::newRow("in a color") << "%04[red]%" << int(Underline) << "%04_[red]_%";
        QTest::newRow("in a word") << "un[believ]able" << int(Strike) << "un~[believ]~able";
        QTest::newRow("two lines") << "[one\ntwo]" << int(Bold) << "*[one*\n*two]*";
        QTest::newRow("line break selected") << "one[\n]two" << int(Bold) << "one[\n]two";
        QTest::newRow("not a style") << "a [b]" << int(Color) << "a [b]";
    }

    void toggles()
    {
        QFETCH(QString, input);
        QFETCH(int, code);
        QFETCH(QString, expected);
        const Input in = parse(input);
        QCOMPARE(written(toggle(in.text, in.start, in.end, char16_t(code))), expected);
    }

    void colors_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("fg");
        QTest::addColumn<int>("bg");
        QTest::addColumn<QString>("expected");

        QTest::newRow("at the end") << "hello |" << 4 << -1 << "hello %04|";
        QTest::newRow("then the background") << "hello %04|" << -1 << 8 << "hello %04,08|";
        QTest::newRow("another text color") << "hello %04,08|" << 2 << -1 << "hello %02,08|";
        QTest::newRow("in the middle") << "hello |world" << 4 << -1 << "hello %04|%world";
        QTest::newRow("selection") << "ab [cd] ef" << 4 << -1 << "ab %04[cd]% ef";
        QTest::newRow("selection at the end") << "ab [cd]" << 4 << -1 << "ab %04[cd]%";
        QTest::newRow("another color") << "%04[sel]%" << 2 << -1 << "%02[sel]%";
        QTest::newRow("keeps the background") << "%00,01white [on] black" << 4 << -1
                                              << "%00,01white %04,01[on]%00,01 black";
        QTest::newRow("background only") << "ab [cd]" << -1 << 8 << "ab %99,08[cd]%";
        QTest::newRow("default color") << "%04red |" << 99 << -1 << "%04red %|";
        QTest::newRow("colors in the selection") << "a[b%00,01c]%04d" << 2 << -1 << "a%02[bc]%00,01%04d";
        QTest::newRow("two lines") << "[ab\ncd]" << 4 << -1 << "%04[ab%\n%04cd]%";
        // Numbers after a code would be read as its own
        QTest::newRow("digit after") << "[red]2 apples" << 4 << -1 << "%04[red]!2 apples";
        QTest::newRow("digit after, in bold") << "*[red]2 apples" << 4 << -1 << "*%04[red]!*2 apples";
        QTest::newRow("comma after") << "[x],5" << 4 << -1 << "%04[x]%,5";
        QTest::newRow("comma and digit in") << "[,5] apples" << 4 << -1 << "%04,99[,5]% apples";
        QTest::newRow("comma after a color") << "%02[x],5" << 4 << -1 << "%04[x]%02,99,5";
        QTest::newRow("nothing") << "a [b]" << -1 << -1 << "a [b]";
    }

    void colors()
    {
        QFETCH(QString, input);
        QFETCH(int, fg);
        QFETCH(int, bg);
        QFETCH(QString, expected);
        const Input in = parse(input);
        QCOMPARE(written(setColor(in.text, in.start, in.end, fg, bg)), expected);
    }

    void plain_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");

        QTest::newRow("at the end") << "*hello |" << "*hello !|";
        QTest::newRow("just typed") << "*|" << "|";
        QTest::newRow("already plain") << "hello |" << "hello |";
        QTest::newRow("in the middle") << "*hello |world*" << "*hello !|*world*";
        QTest::newRow("in plain text") << "plain |text" << "plain |text";
        QTest::newRow("selection") << "*bold [text]* more" << "*bold ![text] more";
        QTest::newRow("with its codes") << "*%04[sel]%* x" << "[sel]% x";
        QTest::newRow("markers selected") << "[*a*] b" << "[a] b";
        QTest::newRow("in bold text") << "*a [b] c*" << "*a ![b]* c*";
        QTest::newRow("in a color") << "%04a [b] c" << "%04a ![b]%04 c";
        QTest::newRow("to the end") << "*a [b c]" << "*a ![b c]";
        QTest::newRow("two lines") << "*[ab\n*cd]" << "[ab\ncd]";
    }

    void plain()
    {
        QFETCH(QString, input);
        QFETCH(QString, expected);
        const Input in = parse(input);
        QCOMPARE(written(clear(in.text, in.start, in.end)), expected);
    }

    void sent()
    {
        // What the input holds is sent with the codes
        Edit e = toggle(QStringLiteral("hello "), 6, 6, Bold);
        e.text += QStringLiteral("world");
        e = setColor(e.text, 7, 12, 4, -1);
        QCOMPARE(fromMarkers(e.text), QStringLiteral("hello \x02\x03" "04world\x03"));
        QCOMPARE(strip(fromMarkers(e.text)), QStringLiteral("hello world"));
    }
};

QTEST_GUILESS_MAIN(TestFormatting)
#include "tst_formatting.moc"
