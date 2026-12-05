// SPDX-License-Identifier: GPL-3.0-or-later
#include "ircformatter.h"
#include "ircmessage.h"

#include <QTest>
#include <QTimeZone>

class TestIrcCore : public QObject
{
    Q_OBJECT

private slots:
    void parseSimple()
    {
        const auto m = IrcMessage::parse("PING :irc.example.org\r\n");
        QCOMPARE(m.command, QStringLiteral("PING"));
        QCOMPARE(m.params, QStringList{QStringLiteral("irc.example.org")});
        QVERIFY(m.source.isEmpty());
    }

    void parseFull()
    {
        const auto m = IrcMessage::parse(
            "@time=2024-01-02T03:04:05.678Z;account=bob :bob!~b@host.example PRIVMSG #chan :hello there");
        QCOMPARE(m.tags.value("account"), QStringLiteral("bob"));
        QCOMPARE(m.nick(), QStringLiteral("bob"));
        QCOMPARE(m.ident(), QStringLiteral("~b"));
        QCOMPARE(m.host(), QStringLiteral("host.example"));
        QCOMPARE(m.command, QStringLiteral("PRIVMSG"));
        QCOMPARE(m.params, (QStringList{QStringLiteral("#chan"), QStringLiteral("hello there")}));
        QCOMPARE(m.time().toUTC(), QDateTime(QDate(2024, 1, 2), QTime(3, 4, 5, 678), QTimeZone::UTC));
    }

    void parseMiddleParamsAndExtraSpaces()
    {
        const auto m = IrcMessage::parse(":srv 005  me  NETWORK=Libera   PREFIX=(ov)@+ :are supported");
        QCOMPARE(m.params.size(), 4);
        QCOMPARE(m.param(1), QStringLiteral("NETWORK=Libera"));
        QCOMPARE(m.param(3), QStringLiteral("are supported"));
        QVERIFY(m.isNumeric());
    }

    void parseEmptyTrailing()
    {
        const auto m = IrcMessage::parse(":a!b@c TOPIC #x :");
        QCOMPARE(m.params, (QStringList{QStringLiteral("#x"), QString()}));
    }

    void parseLatin1Fallback()
    {
        const auto m = IrcMessage::parse(":a!b@c PRIVMSG #x :caf\xe9");
        QCOMPARE(m.param(1), QStringLiteral("café"));
    }

    void tagEscaping_data()
    {
        QTest::addColumn<QString>("raw");
        QTest::addColumn<QString>("value");
        QTest::newRow("semicolon") << "a\\:b" << "a;b";
        QTest::newRow("space") << "a\\sb" << "a b";
        QTest::newRow("backslash") << "a\\\\b" << "a\\b";
        QTest::newRow("crlf") << "\\r\\n" << "\r\n";
        QTest::newRow("invalid") << "\\b" << "b";
        QTest::newRow("trailing") << "ab\\" << "ab";
    }

    void tagEscaping()
    {
        QFETCH(QString, raw);
        QFETCH(QString, value);
        QCOMPARE(IrcMessage::unescapeTagValue(raw), value);
    }

    void serialize()
    {
        QCOMPARE(IrcMessage::make("privmsg", {"#chan", "hello world"}).serialize(),
                 QByteArray("PRIVMSG #chan :hello world\r\n"));
        QCOMPARE(IrcMessage::make("NICK", {"bob"}).serialize(), QByteArray("NICK bob\r\n"));
        QCOMPARE(IrcMessage::make("PRIVMSG", {"#c", ":)"}).serialize(), QByteArray("PRIVMSG #c ::)\r\n"));
        QCOMPARE(IrcMessage::make("PRIVMSG", {"#c", "a\r\nQUIT"}).serialize(), QByteArray("PRIVMSG #c aQUIT\r\n"));

        IrcMessage tagged = IrcMessage::make("TAGMSG", {"#c"});
        tagged.tags.insert("+typing", "active");
        tagged.tags.insert("label", "a b;c");
        QCOMPARE(tagged.serialize(), QByteArray("@+typing=active;label=a\\sb\\:c TAGMSG #c\r\n"));
    }

    void roundTrip()
    {
        const QByteArray line = "@id=123 :nick!u@h PRIVMSG #chan :some text: with colon";
        QCOMPARE(IrcMessage::parse(line).serialize(), line + "\r\n");
    }

    void formatterStrip()
    {
        QCOMPARE(IrcFormatter::strip(QStringLiteral("\x02" "bold\x02 \x03" "04,01red\x03 \x1Dit\x0F")),
                 QStringLiteral("bold red it"));
        QCOMPARE(IrcFormatter::strip(QStringLiteral("\x03" "12,99x\x04" "ff0000y")), QStringLiteral("xy"));
    }

    void formatterHtml()
    {
        const QString html = IrcFormatter::toHtml(QStringLiteral("\x02" "bold\x02 <b>"));
        QVERIFY(html.contains(QStringLiteral("font-weight:600\">bold</span>")));
        QVERIFY(html.contains(QStringLiteral("&lt;b&gt;")));

        const QString color = IrcFormatter::toHtml(QStringLiteral("\x03" "04red"));
        QVERIFY(color.contains(QStringLiteral("color:#ff0000")));
    }

    // `code`, as in Markdown: shown as written, without the backticks
    void formatterCode()
    {
        const QString html = IrcFormatter::toHtml(QStringLiteral("try `(\"!!:1000\")&&{ echo yay ; }` then"));
        QVERIFY(html.startsWith(QStringLiteral("try <span style=\"font-family:")));
        QVERIFY(html.contains(QStringLiteral(">(&quot;!!:1000&quot;)&amp;&amp;{ echo yay ; }</span> then")));
        QVERIFY(!html.contains(u'`'));

        // No links, colors or formatting inside
        const QString link = IrcFormatter::toHtml(QStringLiteral("`https://example.org \x02x\x02`"));
        QVERIFY(!link.contains(QStringLiteral("<a ")));
        QVERIFY(!link.contains(QStringLiteral("font-weight")));

        // Longer runs hold backticks; an unclosed backtick stays as it is
        const QString nested = IrcFormatter::toHtml(QStringLiteral("``a ` b`` and it`s"));
        QVERIFY(nested.contains(QStringLiteral(">a ` b</span> and it`s")));
        QCOMPARE(IrcFormatter::toHtml(QStringLiteral("``` x ``")), QStringLiteral("``` x ``"));

        // The plain text keeps the backticks
        QCOMPARE(IrcFormatter::strip(QStringLiteral("`ls`")), QStringLiteral("`ls`"));
    }

    void formatterLinks()
    {
        const QString html = IrcFormatter::toHtml(QStringLiteral("see https://example.org/a?b=1&c=2."));
        QVERIFY(html.contains(QStringLiteral("href=\"https://example.org/a?b=1&amp;c=2\"")));
        QVERIFY(html.endsWith(QStringLiteral("</a>.")));

        const QString wiki = IrcFormatter::linkify(QStringLiteral("(https://en.wikipedia.org/wiki/Foo_(bar))"));
        QVERIFY(wiki.contains(QStringLiteral("href=\"https://en.wikipedia.org/wiki/Foo_(bar)\"")));

        const QString www = IrcFormatter::linkify(QStringLiteral("www.example.org"));
        QVERIFY(www.contains(QStringLiteral("href=\"https://www.example.org\"")));
    }
};

QTEST_GUILESS_MAIN(TestIrcCore)
#include "tst_irccore.moc"
