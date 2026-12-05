// SPDX-License-Identifier: GPL-3.0-or-later
#include "ignorelist.h"

#include <QTest>

using namespace Qt::StringLiterals;

class TestIgnoreList : public QObject
{
    Q_OBJECT

private slots:
    void normalizedMask_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("mask");
        QTest::newRow("nick") << u"  bob "_s << u"bob!*@*"_s;
        QTest::newRow("nick!user") << u"bob!~b"_s << u"bob!~b@*"_s;
        QTest::newRow("user@host") << u"~b@host.example"_s << u"*!~b@host.example"_s;
        QTest::newRow("@host") << u"@host.example"_s << u"*!*@host.example"_s;
        QTest::newRow("full") << u"*!*@*.example"_s << u"*!*@*.example"_s;
        QTest::newRow("empty parts") << u"bob!@"_s << u"bob!*@*"_s;
        QTest::newRow("nothing") << u" "_s << QString();
    }

    void normalizedMask()
    {
        QFETCH(QString, text);
        QFETCH(QString, mask);
        QCOMPARE(IgnoreList::normalizedMask(text), mask);
    }

    void matches_data()
    {
        QTest::addColumn<QString>("mask");
        QTest::addColumn<QString>("address");
        QTest::addColumn<bool>("result");
        QTest::newRow("nick") << u"bob!*@*"_s << u"Bob!~b@host"_s << true;
        QTest::newRow("other nick") << u"bob!*@*"_s << u"bobby!~b@host"_s << false;
        QTest::newRow("host") << u"*!*@spam.example"_s << u"x!y@spam.example"_s << true;
        QTest::newRow("other host") << u"*!*@spam.example"_s << u"x!y@notspam.example"_s << false;
        QTest::newRow("domain") << u"*!*@*.example"_s << u"x!y@a.b.example"_s << true;
        QTest::newRow("question mark") << u"b?b!*@*"_s << u"bob!u@h"_s << true;
        QTest::newRow("question mark needs one") << u"b?b!*@*"_s << u"bb!u@h"_s << false;
        QTest::newRow("brackets are letters") << u"[afk]bob!*@*"_s << u"{AFK}bob!u@h"_s << true;
        QTest::newRow("not a class") << u"[afk]bob!*@*"_s << u"abob!u@h"_s << false;
        QTest::newRow("backtracking") << u"*a*b!*@*"_s << u"xaxaxb!u@h"_s << true;
        QTest::newRow("unknown address") << u"bob!*@*"_s << u"bob!@"_s << true;
        QTest::newRow("unknown address, host mask") << u"*!*@host"_s << u"bob!@"_s << false;
        QTest::newRow("star") << u"*"_s << u"anything"_s << true;
    }

    void matches()
    {
        QFETCH(QString, mask);
        QFETCH(QString, address);
        QFETCH(bool, result);
        QCOMPARE(IgnoreList::matches(mask, address), result);
    }

    void parseAndLines()
    {
        IgnoreList::Entry entry;
        QStringList unknown;
        QVERIFY(IgnoreList::parse(u"bob Private NOTICE sometimes"_s, &entry, &unknown));
        QCOMPARE(entry.mask, u"bob!*@*"_s);
        QCOMPARE(entry.types, IgnoreList::Types(IgnoreList::Private | IgnoreList::Notice));
        QCOMPARE(unknown, QStringList{u"sometimes"_s});
        QVERIFY(IgnoreList::parse(u"*!*@spam.example"_s, &entry));
        QCOMPARE(entry.types, IgnoreList::Types(IgnoreList::All));
        QVERIFY(!IgnoreList::parse(u"   "_s, &entry));

        const IgnoreList list =
            IgnoreList::fromLines({u"*!*@spam.example"_s, u"bob private notice"_s, u""_s, u"BOB ctcp"_s});
        // The same mask twice: the last types win
        QCOMPARE(list.toLines(), (QStringList{u"*!*@spam.example"_s, u"bob!*@* ctcp"_s}));
        QCOMPARE(IgnoreList::describe(IgnoreList::All), u"everything"_s);
        QCOMPARE(IgnoreList::describe(IgnoreList::Channel | IgnoreList::Dcc), u"channel dcc"_s);
    }

    void ignores()
    {
        IgnoreList list;
        QVERIFY(list.add({u"bob"_s, IgnoreList::Private | IgnoreList::Notice}));
        QVERIFY(!list.add({u"BOB!*@*"_s, IgnoreList::Private | IgnoreList::Notice}));
        QVERIFY(list.add({u"*!*@spam.example"_s, IgnoreList::All}));

        QVERIFY(list.ignores(u"bob!~b@host"_s, IgnoreList::Private));
        QVERIFY(!list.ignores(u"bob!~b@host"_s, IgnoreList::Channel));
        QVERIFY(list.ignores(u"eve!x@spam.example"_s, IgnoreList::Channel));
        QVERIFY(list.ignores(u"eve!x@spam.example"_s, IgnoreList::Invite));
        QVERIFY(!list.ignores(u"alice!a@host"_s, IgnoreList::Private));
        QCOMPARE(list.matching(u"bob!x@spam.example"_s), (QStringList{u"bob!*@*"_s, u"*!*@spam.example"_s}));

        // Removed by mask, or by who it matches
        QVERIFY(!list.remove(u"alice"_s));
        QVERIFY(list.remove(u"Bob"_s));
        QVERIFY(!list.ignores(u"bob!~b@host"_s, IgnoreList::Private));
        QCOMPARE(list.removeMatching(u"eve!x@spam.example"_s), QStringList{u"*!*@spam.example"_s});
        QVERIFY(list.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestIgnoreList)
#include "tst_ignorelist.moc"
