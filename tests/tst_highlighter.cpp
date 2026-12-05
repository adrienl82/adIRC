// SPDX-License-Identifier: GPL-3.0-or-later
#include "highlighter.h"

#include <QtTest>

class TestHighlighter : public QObject
{
    Q_OBJECT

private slots:
    void wholeWords_data()
    {
        QTest::addColumn<QStringList>("words");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("highlight");

        const QStringList adirc{QStringLiteral("adIRC")};
        QTest::newRow("alone") << adirc << "adirc" << true;
        QTest::newRow("any case") << adirc << "I use ADIRC now" << true;
        QTest::newRow("punctuation") << adirc << "about adIRC's colors, (adIRC)!" << true;
        QTest::newRow("part of a word") << adirc << "adircd is a server" << false;
        QTest::newRow("after a letter") << adirc << "myadirc" << false;
        QTest::newRow("after a digit") << adirc << "2adirc" << false;
        QTest::newRow("accented letter after") << adirc << "adircé" << false;
        QTest::newRow("not there") << adirc << "nothing to see" << false;

        const QStringList star{QStringLiteral("release*")};
        QTest::newRow("* nothing") << star << "the release is out" << true;
        QTest::newRow("* more") << star << "releases are out" << true;
        QTest::newRow("* not before") << star << "prerelease" << false;
        QTest::newRow("* not across words") << QStringList{QStringLiteral("re*out")} << "release is out" << false;

        const QStringList question{QStringLiteral("v?")};
        QTest::newRow("? one") << question << "v2 is out" << true;
        QTest::newRow("? exactly one") << question << "v20 is out" << false;
        QTest::newRow("? not none") << question << "v is out" << false;

        const QStringList phrase{QStringLiteral("good   morning")};
        QTest::newRow("phrase") << phrase << "Good morning all" << true;
        QTest::newRow("phrase, other spaces") << phrase << "good  morning" << true;
        QTest::newRow("phrase cut") << phrase << "good mornings" << false;

        QTest::newRow("special characters") << QStringList{QStringLiteral("c++")} << "I like c++ a lot" << true;
        QTest::newRow("brackets") << QStringList{QStringLiteral("[adm]")} << "ping [adm] please" << true;
        QTest::newRow("dot is a dot") << QStringList{QStringLiteral("a.c")} << "abc" << false;
        QTest::newRow("several words") << QStringList{QStringLiteral("foo"), QStringLiteral("bar")} << "a bar"
                                       << true;
        QTest::newRow("blank lines") << QStringList{QString(), QStringLiteral("  ")} << "anything" << false;
    }

    void wholeWords()
    {
        QFETCH(QStringList, words);
        QFETCH(QString, text);
        QFETCH(bool, highlight);
        Highlighter h;
        h.setWords(words);
        QCOMPARE(h.matches(text), highlight);
        QVERIFY(h.errors().isEmpty());
    }

    void patterns()
    {
        Highlighter h;
        h.setWords({QStringLiteral("/build (failed|broken)/"), QStringLiteral("/^!deploy\\b/")});
        QVERIFY(h.errors().isEmpty());
        QVERIFY(h.matches(QStringLiteral("the BUILD FAILED again")));
        QVERIFY(h.matches(QStringLiteral("rebuild broken"))); // anywhere, not whole words
        QVERIFY(h.matches(QStringLiteral("!deploy now")));
        QVERIFY(!h.matches(QStringLiteral("please !deploy")));
        QVERIFY(!h.matches(QStringLiteral("the build passed")));
        QCOMPARE(h.words().size(), 2);
    }

    void invalidPatterns()
    {
        Highlighter h;
        h.setWords({QStringLiteral("/[oops/"), QStringLiteral("fine"), QStringLiteral("//")});
        QCOMPARE(h.errors().size(), 2);
        QVERIFY(h.errors().at(0).startsWith(QStringLiteral("/[oops/: ")));
        QVERIFY(h.errors().at(1).startsWith(QStringLiteral("//: ")));
        // The others still work
        QVERIFY(h.matches(QStringLiteral("all fine")));
        QVERIFY(!h.matches(QStringLiteral("[oops")));
        // Kept as written, to be corrected
        QCOMPARE(h.words(), (QStringList{QStringLiteral("/[oops/"), QStringLiteral("fine"), QStringLiteral("//")}));

        h.setWords({QStringLiteral("fine")});
        QVERIFY(h.errors().isEmpty());
    }

    void notPatterns()
    {
        // A slash at one end only: a word
        Highlighter h;
        h.setWords({QStringLiteral("/me"), QStringLiteral("and/or")});
        QVERIFY(h.errors().isEmpty());
        QVERIFY(h.matches(QStringLiteral("type /me waves")));
        QVERIFY(h.matches(QStringLiteral("this and/or that")));
        QVERIFY(Highlighter::isPattern(QStringLiteral("/a/")));
        QVERIFY(!Highlighter::isPattern(QStringLiteral("/")));
        QVERIFY(!Highlighter::isPattern(QStringLiteral("//")));
        QVERIFY(!Highlighter::isPattern(QStringLiteral("/me")));
    }

    void nothing()
    {
        Highlighter h;
        QVERIFY(!h.matches(QStringLiteral("anything")));
        QVERIFY(!h.matches(QString()));
        QVERIFY(!h.isExempt(QStringLiteral("bot!b@host")));
    }

    void exceptions()
    {
        Highlighter h;
        h.setExceptions({QStringLiteral("ChanServ"), QStringLiteral("*!*@bots.example"), QString(),
                         QStringLiteral("rss* (the feeds)")});
        QCOMPARE(h.exceptions().size(), 3);
        QVERIFY(h.isExempt(QStringLiteral("chanserv!ChanServ@services.")));
        QVERIFY(h.isExempt(QStringLiteral("anyone!x@bots.example")));
        QVERIFY(h.isExempt(QStringLiteral("rssfeed!r@host")));
        QVERIFY(!h.isExempt(QStringLiteral("alice!a@home.example")));
        // IRC case folding: {} are the lower case of []
        h.setExceptions({QStringLiteral("[bot]")});
        QVERIFY(h.isExempt(QStringLiteral("{BOT}!b@host")));
    }
};

QTEST_GUILESS_MAIN(TestHighlighter)
#include "tst_highlighter.moc"
