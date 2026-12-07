// SPDX-License-Identifier: GPL-3.0-or-later
#include "bouncer.h"
#include "channelmodes.h"
#include "ircformatter.h"
#include "ircmessage.h"
#include "netsplit.h"
#include "scram.h"
#include "whois.h"

#include <QTest>
#include <QTimeZone>

#include <algorithm>

using namespace Qt::StringLiterals;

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

    // A message of several lines (draft/multiline): its lines under one
    // another, each plain as it was sent, their indent kept; a code span
    // goes on from one to the next
    void formatterLines()
    {
        QCOMPARE(IrcFormatter::toHtml(QStringLiteral("one\ntwo\n\nthree")), QStringLiteral("one<br>two<br><br>three"));
        const QString styled = IrcFormatter::toHtml(QStringLiteral("\x02" "bold\nplain"));
        QCOMPARE(styled, QStringLiteral("<span style=\"font-weight:600\">bold</span><br>plain"));
        QCOMPARE(IrcFormatter::toHtml(QStringLiteral("if x:\n    y")), QStringLiteral("if x:<br>&nbsp;&nbsp; &nbsp;y"));
        const QString code = IrcFormatter::toHtml(QStringLiteral("```\nint a;\n```"));
        QVERIFY(code.contains(QStringLiteral("<br>int a;</span>")));
        QVERIFY(!code.contains(u'`'));
        QVERIFY(!code.contains(u'\n'));
        QCOMPARE(IrcFormatter::strip(QStringLiteral("\x02" "a\x02\nb")), QStringLiteral("a\nb"));
        QCOMPARE(IrcFormatter::links(QStringLiteral("https://a.example\nhttps://b.example")),
                 (QStringList{QStringLiteral("https://a.example"), QStringLiteral("https://b.example")}));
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

    // The addresses a preview can be made of: those toHtml links, http and
    // https only, each once, none in `code`
    void formatterWebLinks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QStringList>("links");

        QTest::newRow("none") << u"no link here"_s << QStringList();
        QTest::newRow("one") << u"see https://example.org/a?b=1&c=2."_s
                             << QStringList{u"https://example.org/a?b=1&c=2"_s};
        QTest::newRow("www") << u"www.example.org, then"_s << QStringList{u"https://www.example.org"_s};
        QTest::newRow("parentheses") << u"(https://en.wikipedia.org/wiki/Foo_(bar))"_s
                                     << QStringList{u"https://en.wikipedia.org/wiki/Foo_(bar)"_s};
        QTest::newRow("order, once") << u"http://b.example https://a.example http://b.example"_s
                                     << QStringList{u"http://b.example"_s, u"https://a.example"_s};
        QTest::newRow("not the web") << u"ftp://example.org irc://irc.libera.chat/#adirc ircs://x.org"_s
                                     << QStringList();
        QTest::newRow("case") << u"HTTPS://Example.org/X"_s << QStringList{u"HTTPS://Example.org/X"_s};
        QTest::newRow("code") << u"`https://example.org/code` and https://example.org/text"_s
                              << QStringList{u"https://example.org/text"_s};
        QTest::newRow("formatting") << u"https://example.org/bold " "04https://example.org/red"_s
                                    << QStringList{u"https://example.org/bold"_s, u"https://example.org/red"_s};
    }

    void formatterWebLinks()
    {
        QFETCH(QString, text);
        QFETCH(QStringList, links);
        QCOMPARE(IrcFormatter::links(text), links);
    }

    // Every address toHtml links (the links panel): the web's, ftp, irc and
    // ircs; each once, in order, none in `code`
    void formatterAllLinks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QStringList>("links");

        QTest::newRow("none") << u"no link here, nor a.b"_s << QStringList();
        QTest::newRow("every kind") << u"ftp://example.org/f irc://irc.libera.chat/#adirc ircs://x.org "
                                       "www.example.org https://example.org/a?b=1."_s
                                    << QStringList{u"ftp://example.org/f"_s, u"irc://irc.libera.chat/#adirc"_s,
                                                   u"ircs://x.org"_s, u"https://www.example.org"_s,
                                                   u"https://example.org/a?b=1"_s};
        QTest::newRow("once") << u"irc://a.example irc://a.example http://b.example"_s
                              << QStringList{u"irc://a.example"_s, u"http://b.example"_s};
        QTest::newRow("code") << u"`ftp://example.org/code` and ftp://example.org/text"_s
                              << QStringList{u"ftp://example.org/text"_s};
        QTest::newRow("not linked") << u"mailto:a@example.org file:///etc/passwd gopher://x.org"_s << QStringList();
    }

    void formatterAllLinks()
    {
        QFETCH(QString, text);
        QFETCH(QStringList, links);
        QCOMPARE(IrcFormatter::allLinks(text), links);
    }

    // The changes of a MODE, as the network tells what its modes take
    void modeChanges_data()
    {
        QTest::addColumn<QString>("support"); // PREFIX's modes and CHANMODES; empty: the defaults
        QTest::addColumn<QString>("modes");   // the arguments of the MODE
        QTest::addColumn<QStringList>("changes");

        QTest::newRow("flags") << QString() << u"+nt"_s << QStringList{u"+n"_s, u"+t"_s};
        QTest::newRow("ranks and a key") << QString() << u"+ov-k alice bob secret"_s
                                         << QStringList{u"+o alice"_s, u"+v bob"_s, u"-k secret"_s};
        QTest::newRow("a limit, set and unset") << QString() << u"+l-l+m 50"_s
                                                << QStringList{u"+l 50"_s, u"-l"_s, u"+m"_s};
        QTest::newRow("unset limit before a key") << QString() << u"-l+k key"_s << QStringList{u"-l"_s, u"+k key"_s};
        QTest::newRow("lists") << QString() << u"+b-b+eI *!*@a.example *!*@b.example *!*@c.example $a:bob"_s
                               << QStringList{u"+b *!*@a.example"_s, u"-b *!*@b.example"_s, u"+e *!*@c.example"_s,
                                              u"+I $a:bob"_s};
        QTest::newRow("arguments missing") << QString() << u"+kl key"_s << QStringList{u"+k key"_s, u"+l"_s};
        QTest::newRow("not told") << QString() << u"+X-Y"_s << QStringList{u"+X"_s, u"-Y"_s};
        QTest::newRow("no sign") << QString() << u"b"_s << QStringList{u"+b"_s};
        QTest::newRow("the modes of a channel") << QString() << u"+ntkl secret 50"_s
                                                << QStringList{u"+n"_s, u"+t"_s, u"+k secret"_s, u"+l 50"_s};
        // InspIRCd, UnrealIRCd: q is a rank (owner), f a value when set
        QTest::newRow("owner") << u"qaohv eIbq,k,flj,CFLMPQScgimnprstuz"_s << u"+qf-a alice [5:10] bob"_s
                               << QStringList{u"+q alice"_s, u"+f [5:10]"_s, u"-a bob"_s};
        // Solanum (Libera): q is a list (quiet)
        QTest::newRow("quiet") << u"ov eIbq,k,flj,CFLMPQScgimnprstuz"_s << u"+q-j *!*@spam.example"_s
                               << QStringList{u"+q *!*@spam.example"_s, u"-j"_s};
    }

    void modeChanges()
    {
        QFETCH(QString, support);
        QFETCH(QString, modes);
        QFETCH(QStringList, changes);

        ChannelModeKinds kinds;
        if (!support.isEmpty()) {
            const QStringList groups = support.section(u' ', 1).split(u',');
            kinds = {support.section(u' ', 0, 0), groups.value(0), groups.value(1), groups.value(2), groups.value(3)};
        }
        QStringList found;
        for (const ModeChange &c : parseModeChanges(modes.split(u' '), kinds))
            found << (c.set ? u"+"_s : u"-"_s) + c.mode + (c.argument.isEmpty() ? QString() : u' ' + c.argument);
        QCOMPARE(found, changes);
        QVERIFY(parseModeChanges({}, kinds).isEmpty());
    }

    // The colors of the theme: links, code, reverse without colors
    void formatterTheme()
    {
        const IrcFormatter::ThemeColors dark = IrcFormatter::themeColors();
        const QString text = QStringLiteral("see https://example.org, `code` and \x16reversed");
        const QString before = IrcFormatter::toHtml(text);
        QVERIFY(before.contains(QStringLiteral("color:#7aa2f7")));
        QVERIFY(before.contains(QStringLiteral("background-color:#2b3040;color:#e5c07b")));
        QVERIFY(before.contains(QStringLiteral("color:#15171c;background-color:#e6e9ef")));

        IrcFormatter::ThemeColors light;
        light.link = QStringLiteral("#2f62d6");
        light.code = QStringLiteral("#a0461b");
        light.codeBackground = QStringLiteral("#eef0f4");
        light.text = QStringLiteral("#1f2430");
        light.background = QStringLiteral("#ffffff");
        QVERIFY(!(light == dark));
        IrcFormatter::setThemeColors(light);
        const QString html = IrcFormatter::toHtml(text);
        QVERIFY(html.contains(QStringLiteral("color:#2f62d6")));
        QVERIFY(html.contains(QStringLiteral("background-color:#eef0f4;color:#a0461b")));
        QVERIFY(html.contains(QStringLiteral("color:#ffffff;background-color:#1f2430")));
        QVERIFY(!html.contains(QStringLiteral("#7aa2f7")));
        // Colors of their own, and a link color given, stay
        QVERIFY(IrcFormatter::toHtml(QStringLiteral("\x16\x03" "04,08x")).contains(QStringLiteral("color:#ffff00;background-color:#ff0000")));
        QVERIFY(IrcFormatter::linkify(QStringLiteral("https://a.example"), QStringLiteral("#123456"))
                    .contains(QStringLiteral("color:#123456")));

        IrcFormatter::setThemeColors(dark);
        QCOMPARE(IrcFormatter::toHtml(text), before);
    }

    void whoisReplies()
    {
        WhoisReply w;
        const auto add = [&w](const char *line) { return w.add(IrcMessage::parse(line)); };
        QVERIFY(add(":srv 311 me Bob ~bob host.example * :\x02" "Bob\x02 Smith"));
        QVERIFY(add(":srv 319 me Bob :@#adirc +#help"));
        QVERIFY(add(":srv 319 me Bob :#more"));
        QVERIFY(add(":srv 312 me Bob irc.example.org :Example server"));
        QVERIFY(add(":srv 313 me Bob :is an IRC operator"));
        QVERIFY(add(":srv 301 me Bob :gone \x03" "04fishing"));
        QVERIFY(add(":srv 330 me Bob bobby :is logged in as"));
        QVERIFY(add(":srv 671 me Bob :is using a secure connection"));
        QVERIFY(add(":srv 276 me Bob :has client certificate fingerprint ab12cd"));
        QVERIFY(add(":srv 338 me Bob ~bob@10.0.0.7 10.0.0.7 :actually using host"));
        QVERIFY(add(":srv 379 me Bob :is using modes +iwx"));
        QVERIFY(add(":srv 335 me Bob :is a Bot on Example"));
        QVERIFY(add(":srv 320 me Bob :is a \x02" "VIP"));
        QVERIFY(add(":srv 317 me Bob 300 1700000000 :seconds idle, signon time"));
        // The end, and what is not a reply
        QVERIFY(!add(":srv 318 me Bob :End of /WHOIS list."));
        QVERIFY(!add(":bob!~bob@host PRIVMSG me :hi"));

        QCOMPARE(w.nick, QStringLiteral("Bob"));
        QVERIFY(w.found);
        QCOMPARE(w.user, QStringLiteral("~bob"));
        QCOMPARE(w.host, QStringLiteral("host.example"));
        QCOMPARE(w.realName, QStringLiteral("Bob Smith"));
        QCOMPARE(w.channels, (QStringList{QStringLiteral("@#adirc"), QStringLiteral("+#help"), QStringLiteral("#more")}));
        QCOMPARE(w.server, QStringLiteral("irc.example.org"));
        QCOMPARE(w.serverInfo, QStringLiteral("Example server"));
        QCOMPARE(w.operatorText, QStringLiteral("is an IRC operator"));
        QCOMPARE(w.away, QStringLiteral("gone fishing"));
        QCOMPARE(w.account, QStringLiteral("bobby"));
        QVERIFY(w.secure);
        QCOMPARE(w.fingerprint, QStringLiteral("ab12cd"));
        QCOMPARE(w.actualHost, QStringLiteral("~bob@10.0.0.7 10.0.0.7"));
        QCOMPARE(w.modes, QStringLiteral("+iwx"));
        QVERIFY(w.bot);
        QVERIFY(!w.registered);
        QCOMPARE(w.other, QStringList{QStringLiteral("is a VIP")});
        QCOMPARE(w.idle, qint64(300));
        QCOMPARE(w.signon, qint64(1700000000));
        const QVariantMap map = w.toMap();
        QCOMPARE(map.value(QStringLiteral("channels")).toStringList(), w.channels);
        QCOMPARE(map.value(QStringLiteral("idle")).toLongLong(), qint64(300));
        QCOMPARE(map.value(QStringLiteral("secure")).toBool(), true);

        // Where they connect from (UnrealIRCd, InspIRCd), idle without a
        // signon time, a registered nick
        WhoisReply carol;
        QVERIFY(carol.add(IrcMessage::parse(":srv 378 me carol :is connecting from *@host.example 1.2.3.4")));
        QVERIFY(carol.add(IrcMessage::parse(":srv 317 me carol 42 :seconds idle")));
        QVERIFY(carol.add(IrcMessage::parse(":srv 307 me carol :has identified for this nick")));
        QCOMPARE(carol.nick, QStringLiteral("carol"));
        QCOMPARE(carol.actualHost, QStringLiteral("*@host.example 1.2.3.4"));
        QCOMPARE(carol.idle, qint64(42));
        QCOMPARE(carol.signon, qint64(0));
        QVERIFY(carol.registered);
        QVERIFY(carol.channels.isEmpty());

        // The real address in words, or alone
        WhoisReply dave;
        QVERIFY(dave.add(IrcMessage::parse(":srv 338 me dave :is actually dave@real.host [5.6.7.8]")));
        QCOMPARE(dave.actualHost, QStringLiteral("dave@real.host [5.6.7.8]"));
        QVERIFY(dave.add(IrcMessage::parse(":srv 338 me dave 5.6.7.8 :actually using host")));
        QCOMPARE(dave.actualHost, QStringLiteral("5.6.7.8"));

        // Nobody by that name
        WhoisReply nobody;
        QVERIFY(nobody.add(IrcMessage::parse(":srv 401 me nobody :No such nick/channel")));
        QVERIFY(!nobody.found);
        QCOMPARE(nobody.nick, QStringLiteral("nobody"));
        QCOMPARE(nobody.error, QStringLiteral("No such nick/channel"));
        QCOMPARE(nobody.toMap().value(QStringLiteral("found")).toBool(), false);

        // The channels, without the status prefixes: "&" is one here,
        // a channel type there
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("@#adirc"), u"@+", u"#&"), 1);
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("#adirc"), u"@+", u"#&"), 0);
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("~@#adirc"), u"~&@%+", u"#"), 2);
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("&@#adirc"), u"~&@%+", u"#"), 2);
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("@&local"), u"@+", u"#&"), 1);
        QCOMPARE(WhoisReply::channelStart(QStringLiteral("+"), u"@+", u"#&"), 0);
    }

    // The QUIT reasons of a netsplit: the two servers, and nothing else
    void netsplitReasons_data()
    {
        QTest::addColumn<QString>("reason");
        QTest::addColumn<QString>("server1");
        QTest::addColumn<QString>("server2");

        QTest::newRow("servers") << u"irc.east.example.net hub.example.net"_s << u"irc.east.example.net"_s
                                 << u"hub.example.net"_s;
        QTest::newRow("hidden") << u"*.net *.split"_s << u"*.net"_s << u"*.split"_s;
        QTest::newRow("dashes, digits") << u"irc-2.eu.example.org hub_1.example.org"_s << u"irc-2.eu.example.org"_s
                                        << u"hub_1.example.org"_s;
        QTest::newRow("upper case") << u"IRC.Example.NET Hub.Example.NET"_s << u"IRC.Example.NET"_s
                                    << u"Hub.Example.NET"_s;

        const QString none;
        QTest::newRow("empty") << QString() << none << none;
        QTest::newRow("a quit") << u"Quit: see you"_s << none << none;
        QTest::newRow("a quit of two words") << u"Quit: irc.a.net"_s << none << none;
        QTest::newRow("ping timeout") << u"Ping timeout: 240 seconds"_s << none << none;
        QTest::newRow("one server") << u"irc.example.net"_s << none << none;
        QTest::newRow("three words") << u"irc.a.net irc.b.net now"_s << none << none;
        QTest::newRow("two spaces") << u"irc.a.net  irc.b.net"_s << none << none;
        QTest::newRow("leading space") << u" irc.a.net irc.b.net"_s << none << none;
        QTest::newRow("the same twice") << u"irc.a.net IRC.A.NET"_s << none << none;
        QTest::newRow("no dot") << u"localhost irc.b.net"_s << none << none;
        QTest::newRow("short top") << u"irc.a.n irc.b.net"_s << none << none;
        QTest::newRow("digits on top") << u"10.0.0.1 irc.b.net"_s << none << none;
        QTest::newRow("dot first") << u".irc.a.net irc.b.net"_s << none << none;
        QTest::newRow("dot last") << u"irc.a.net. irc.b.net"_s << none << none;
        QTest::newRow("two dots") << u"irc..a.net irc.b.net"_s << none << none;
        QTest::newRow("an address") << u"https://a.example b.example"_s << none << none;
        QTest::newRow("a colon") << u"a.example:6667 b.example"_s << none << none;
        QTest::newRow("not ascii") << u"irc.é.net irc.b.net"_s << none << none;
    }

    void netsplitReasons()
    {
        QFETCH(QString, reason);
        QFETCH(QString, server1);
        QFETCH(QString, server2);
        const Netsplit split = Netsplit::fromQuitReason(reason);
        QCOMPARE(split.isValid(), !server1.isEmpty());
        QCOMPARE(split.server1, server1);
        QCOMPARE(split.server2, server2);
    }

    void scramMechanisms()
    {
        QCOMPARE(Scram::algorithmOf(u"SCRAM-SHA-256"_s).value(), QCryptographicHash::Sha256);
        QCOMPARE(Scram::algorithmOf(u"scram-sha-512"_s).value(), QCryptographicHash::Sha512);
        QCOMPARE(Scram::algorithmOf(u"SCRAM-SHA-1"_s).value(), QCryptographicHash::Sha1);
        QVERIFY(!Scram::algorithmOf(u"SCRAM-SHA-256-PLUS"_s));
        QVERIFY(!Scram::algorithmOf(u"PLAIN"_s));
        QVERIFY(!Scram::algorithmOf(QString()));
    }

    // The examples of RFC 5802 (SCRAM-SHA-1) and RFC 7677 (SCRAM-SHA-256),
    // whose password is "pencil"
    void scramExamples_data()
    {
        QTest::addColumn<QString>("mechanism");
        QTest::addColumn<QByteArray>("nonce");
        QTest::addColumn<QByteArray>("serverFirst");
        QTest::addColumn<QByteArray>("clientFinal");
        QTest::addColumn<QByteArray>("serverFinal");

        QTest::newRow("RFC 5802") << u"SCRAM-SHA-1"_s << QByteArray("fyko+d2lbbFgONRv9qkxdawL")
                                  << QByteArray("r=fyko+d2lbbFgONRv9qkxdawL3rfcNHYJY1ZVvWVs7j,s=QSXCR+Q6sek8bf92,i=4096")
                                  << QByteArray("c=biws,r=fyko+d2lbbFgONRv9qkxdawL3rfcNHYJY1ZVvWVs7j,"
                                                "p=v0X8v3Bz2T0CJGbJQyF0X+HI4Ts=")
                                  << QByteArray("v=rmF9pqV8S7suAoZWja4dJRkFsKQ=");
        QTest::newRow("RFC 7677") << u"SCRAM-SHA-256"_s << QByteArray("rOprNGfwEbeRWgbNEkqO")
                                  << QByteArray("r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
                                                "s=W22ZaJ0SNY7soEsUEjb6gQ==,i=4096")
                                  << QByteArray("c=biws,r=rOprNGfwEbeRWgbNEkqO%hvYDpWUa2RaTCAfuxFIlj)hNlF$k0,"
                                                "p=dHzbZapWIk4jUhN+Ute9ytag9zjfMHgsqmmiz7AndVQ=")
                                  << QByteArray("v=6rriTRBi23WpRR/wtup+mMhUZUn/dB5nLTJRsjl95G4=");
    }

    void scramExamples()
    {
        QFETCH(QString, mechanism);
        QFETCH(QByteArray, nonce);
        QFETCH(QByteArray, serverFirst);
        QFETCH(QByteArray, clientFinal);
        QFETCH(QByteArray, serverFinal);

        const QCryptographicHash::Algorithm algorithm = Scram::algorithmOf(mechanism).value();
        Scram scram(algorithm, u"user"_s, nonce);
        QCOMPARE(scram.clientFirst(), "n,,n=user,r=" + nonce);
        QString error;
        QVERIFY2(scram.readServerFirst(serverFirst, &error), qPrintable(error));
        QVERIFY(scram.hasServerFirst());
        QCOMPARE(scram.iterations(), 4096);
        QVERIFY(!scram.hasClientFinal());
        const QByteArray salted = Scram::saltedPassword(algorithm, u"pencil"_s, scram.salt(), scram.iterations());
        QCOMPARE(scram.clientFinal(salted), clientFinal);
        QVERIFY(scram.hasClientFinal());
        QVERIFY2(scram.readServerFinal(serverFinal, &error), qPrintable(error));

        // Another signature: a server that does not know the password
        QVERIFY(!scram.readServerFinal("v=" + QByteArray(32, 'x').toBase64(), &error));
        QCOMPARE(error, u"the server could not prove that it knows the password"_s);
        // A wrong password: another proof
        Scram again(algorithm, u"user"_s, nonce);
        QVERIFY(again.readServerFirst(serverFirst, &error));
        QVERIFY(again.clientFinal(Scram::saltedPassword(algorithm, u"pencils"_s, again.salt(), 4096)) != clientFinal);
        QVERIFY(!again.readServerFinal(serverFinal, &error));
    }

    // The server's first message, and why it is refused (our nonce: abc)
    void scramServerFirst_data()
    {
        QTest::addColumn<QByteArray>("message");
        QTest::addColumn<QString>("error");

        const QString notUnderstood = u"the server's message is not understood"_s;
        const QString otherNonce = u"the server's nonce does not continue adIRC's"_s;
        QTest::newRow("extensions after") << QByteArray("r=abcdef,s=c2FsdA==,i=4096,x=more") << QString();
        QTest::newRow("a mandatory extension") << QByteArray("m=ext,r=abcdef,s=c2FsdA==,i=4096")
                                               << u"the server asks for an extension of SCRAM that adIRC does not know"_s;
        QTest::newRow("another nonce") << QByteArray("r=zzzdef,s=c2FsdA==,i=4096") << otherNonce;
        QTest::newRow("ours alone") << QByteArray("r=abc,s=c2FsdA==,i=4096") << otherNonce;
        QTest::newRow("no salt") << QByteArray("r=abcdef,s=,i=4096") << notUnderstood;
        QTest::newRow("salt not in base64") << QByteArray("r=abcdef,s=!!!,i=4096") << notUnderstood;
        QTest::newRow("no count") << QByteArray("r=abcdef,s=c2FsdA==") << notUnderstood;
        QTest::newRow("no rounds") << QByteArray("r=abcdef,s=c2FsdA==,i=0") << notUnderstood;
        QTest::newRow("not a count") << QByteArray("r=abcdef,s=c2FsdA==,i=many") << notUnderstood;
        QTest::newRow("out of order") << QByteArray("s=c2FsdA==,r=abcdef,i=4096") << notUnderstood;
        QTest::newRow("too many rounds") << QByteArray("r=abcdef,s=c2FsdA==,i=5000001")
                                         << u"the server asks for 5000001 rounds, more than 5000000"_s;
        QTest::newRow("empty") << QByteArray() << notUnderstood;
    }

    void scramServerFirst()
    {
        QFETCH(QByteArray, message);
        QFETCH(QString, error);
        Scram scram(QCryptographicHash::Sha256, u"user"_s, "abc");
        QString why;
        QCOMPARE(scram.readServerFirst(message, &why), error.isEmpty());
        QCOMPARE(why, error);
        QCOMPARE(scram.hasServerFirst(), error.isEmpty());
    }

    void scramServerFinal()
    {
        Scram scram(QCryptographicHash::Sha256, u"user"_s, "abc");
        QString error;
        QVERIFY(scram.readServerFirst("r=abcdef,s=c2FsdA==,i=1", &error));
        // Its proof before ours: none can be right
        QVERIFY(!scram.readServerFinal("v=" + QByteArray(32, 'x').toBase64(), &error));
        QCOMPARE(error, u"the server could not prove that it knows the password"_s);
        scram.clientFinal(Scram::saltedPassword(QCryptographicHash::Sha256, u"pencil"_s, scram.salt(), 1));
        QVERIFY(!scram.readServerFinal("e=invalid-proof", &error));
        QCOMPARE(error, u"the server refuses it (invalid-proof)"_s);
        for (const QByteArray &message : {QByteArray("v=!!!"), QByteArray("x=1"), QByteArray()}) {
            QVERIFY(!scram.readServerFinal(message, &error));
            QCOMPARE(error, u"the server's message is not understood"_s);
        }
    }

    // SASLprep: RFC 4013's examples, and the spaces and joiners it changes
    void saslPrep_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("prepared");

        QTest::newRow("soft hyphen") << u"I­X"_s << u"IX"_s;
        QTest::newRow("as is") << u"user"_s << u"user"_s;
        QTest::newRow("case kept") << u"USER"_s << u"USER"_s;
        QTest::newRow("ordinal indicator") << u"ª"_s << u"a"_s;
        QTest::newRow("roman numeral") << u"Ⅸ"_s << u"IX"_s;
        QTest::newRow("no-break space") << u"pass word"_s << u"pass word"_s;
        QTest::newRow("ideographic space") << u"a　b"_s << u"a b"_s;
        QTest::newRow("zero width space") << u"a​b"_s << u"ab"_s;
        QTest::newRow("combining accent") << u"café"_s << u"café"_s;
        QTest::newRow("emoji") << u"pass😀"_s << u"pass😀"_s;
    }

    void saslPrep()
    {
        QFETCH(QString, text);
        QFETCH(QString, prepared);
        QCOMPARE(Scram::saslPrep(text), prepared);
    }

    // The attributes of soju's networks: escaped as message tags, a key
    // without a value removed
    void bouncerAttributes()
    {
        const QList<Bouncer::Change> changes = Bouncer::parseAttributes(
            u"name=Libera\\sChat;host=irc.libera.chat;port=6697;tls=1;error=a\\:b\\\\c;realname;nickname=;;=x"_s);
        QCOMPARE(changes.size(), 7);
        const auto valueOf = [&changes](qsizetype i) { return changes.at(i).second.value_or(u"<none>"_s); };
        QCOMPARE(changes.at(0).first, u"name"_s);
        QCOMPARE(valueOf(0), u"Libera Chat"_s);
        QCOMPARE(valueOf(3), u"1"_s);
        QCOMPARE(valueOf(4), u"a;b\\c"_s);
        QCOMPARE(changes.at(5).first, u"realname"_s);
        QVERIFY(!changes.at(5).second);
        // An empty value is no value
        QCOMPARE(changes.at(6).first, u"nickname"_s);
        QVERIFY(!changes.at(6).second);

        QHash<QString, QString> network{{u"realname"_s, u"Maya"_s}, {u"nickname"_s, u"maya"_s}};
        Bouncer::apply(network, changes);
        QCOMPARE(network.value(u"name"_s), u"Libera Chat"_s);
        QCOMPARE(network.value(u"error"_s), u"a;b\\c"_s);
        QVERIFY(!network.contains(u"realname"_s));
        QVERIFY(!network.contains(u"nickname"_s));
        // Shown by its name, else its host
        QCOMPARE(Bouncer::nameOf(network), u"Libera Chat"_s);
        network.insert(u"name"_s, u" "_s);
        QCOMPARE(Bouncer::nameOf(network), u"irc.libera.chat"_s);

        // Written so: an empty value as the key alone, to remove it
        QCOMPARE(Bouncer::formatAttributes({{u"name"_s, u"My net;1"_s},
                                            {u"host"_s, u"irc.example.org"_s},
                                            {u"realname"_s, QString()}}),
                 u"name=My\\snet\\:1;host=irc.example.org;realname"_s);
        const QString written = Bouncer::formatAttributes({{u"pass"_s, u"a b;c\\d="_s}});
        QCOMPARE(Bouncer::parseAttributes(written).value(0).second.value_or(QString()), u"a b;c\\d="_s);
    }

    void scramUser()
    {
        // Prepared, then '=' and ',' escaped
        QCOMPARE(Scram(QCryptographicHash::Sha256, u"a=b,c­"_s, "n").clientFirst(), QByteArray("n,,n=a=3Db=2Cc,r=n"));
        // Random nonces: printable, without a comma, each its own
        const QByteArray a = Scram(QCryptographicHash::Sha256, u"u"_s).clientFirst();
        const QByteArray b = Scram(QCryptographicHash::Sha256, u"u"_s).clientFirst();
        QVERIFY(a != b);
        QVERIFY(a.startsWith("n,,n=u,r="));
        const QByteArray nonce = a.mid(9);
        QCOMPARE(nonce.size(), 32);
        QVERIFY(std::all_of(nonce.cbegin(), nonce.cend(), [](char c) { return c > ' ' && c < 127 && c != ','; }));
    }
};

QTEST_GUILESS_MAIN(TestIrcCore)
#include "tst_irccore.moc"
