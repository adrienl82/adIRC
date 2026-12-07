// SPDX-License-Identifier: GPL-3.0-or-later
// IRCv3 typing notifications: what the user's typing tells a conversation,
// and when; who writes, from what the others tell
#include "typing.h"

#include <QTest>

using namespace Qt::StringLiterals;
using Typing::Outgoing;
using Typing::People;

class TestTyping : public QObject
{
    Q_OBJECT

private slots:
    void names()
    {
        for (Typing::State state : {Typing::Active, Typing::Paused, Typing::Done})
            QCOMPARE(Typing::fromName(Typing::name(state)), state);
        QCOMPARE(Typing::name(Typing::Active), u"active"_s);
        QCOMPARE(Typing::fromName(u"Active"_s), Typing::None);
        QCOMPARE(Typing::fromName(u"typing"_s), Typing::None);
        QCOMPARE(Typing::fromName(QString()), Typing::None);
        QVERIFY(Typing::name(Typing::None).isEmpty());
        const qint64 t = Typing::now();
        QVERIFY(t >= 0);
        QVERIFY(Typing::now() >= t);
    }

    // "active" at once, again every 3 s while it changes, "paused" once it
    // no longer does, "done" once cleared; never two within 3 s
    void outgoing()
    {
        Outgoing out;
        QCOMPARE(out.due(0), Typing::None);
        QCOMPARE(out.next(0), -1);
        QVERIFY(out.idle(0));

        out.input(true, 0);
        QVERIFY(!out.idle(0));
        QCOMPARE(out.next(0), 0);
        QCOMPARE(out.due(0), Typing::Active);
        out.markSent(Typing::Active, 0);
        QCOMPARE(out.due(0), Typing::None);

        // Still writing: again, 3 s after
        out.input(true, 1000);
        out.input(true, 2500);
        QCOMPARE(out.due(2999), Typing::None);
        QCOMPARE(out.next(1000), 3000);
        QCOMPARE(out.due(3000), Typing::Active);
        out.markSent(Typing::Active, 3000);

        // No change since: "paused" 5 s after the last one
        QCOMPARE(out.due(6000), Typing::None);
        QCOMPARE(out.next(3000), 7500);
        QCOMPARE(out.due(7499), Typing::None);
        QCOMPARE(out.due(7500), Typing::Paused);
        out.markSent(Typing::Paused, 7500);
        QCOMPARE(out.due(20000), Typing::None);
        QCOMPARE(out.next(7500), -1);
        QVERIFY(!out.idle(60000)); // they were told something stays

        // Writing again: "active" when 3 s have passed
        out.input(true, 8000);
        QCOMPARE(out.next(8000), 10500);
        QCOMPARE(out.due(8000), Typing::None);
        QCOMPARE(out.due(10500), Typing::Active);
        out.markSent(Typing::Active, 10500);

        // Cleared: "done", when its turn comes
        out.input(false, 11000);
        QCOMPARE(out.due(11000), Typing::None);
        QCOMPARE(out.next(11000), 13500);
        QCOMPARE(out.due(13500), Typing::Done);
        out.markSent(Typing::Done, 13500);
        QCOMPARE(out.due(20000), Typing::None);
        QCOMPARE(out.next(13500), -1);
        QVERIFY(!out.idle(14000)); // the next one would still wait
        QVERIFY(out.idle(16500));

        // Cleared once more, nothing written: nothing to say
        out.input(false, 17000);
        QCOMPARE(out.next(17000), -1);
        QVERIFY(out.idle(17000));
    }

    // A message sent ends the typing: no "done"; what follows waits its turn
    void messageSent()
    {
        Outgoing out;
        out.input(true, 0);
        QCOMPARE(out.due(0), Typing::Active);
        out.markSent(Typing::Active, 0);
        out.sent(400);
        out.input(false, 500); // the field emptied once sent
        QCOMPARE(out.due(5000), Typing::None);
        QCOMPARE(out.next(500), -1);

        // The next message: 3 s after the last notification
        out.input(true, 1000);
        QCOMPARE(out.next(1000), 3000);
        QCOMPARE(out.due(2000), Typing::None);
        QCOMPARE(out.due(3000), Typing::Active);
        out.markSent(Typing::Active, 3000);

        // Sent at the same moment the field is filled again (history): told
        out.sent(3000);
        out.input(true, 3000);
        QCOMPARE(out.next(3000), 6000);
        QCOMPARE(out.due(6000), Typing::Active);
        out.markSent(Typing::Active, 6000);

        // Long after the last notification: the next one waits all the same
        // (an error answering the message comes before it)
        out.sent(20000);
        out.input(false, 20000);
        QCOMPARE(out.next(20000), -1);
        QVERIFY(!out.idle(21999)); // kept for the wait
        QVERIFY(out.idle(22000));
        out.input(true, 20100);
        QCOMPARE(out.next(20100), 22000);
        QCOMPARE(out.due(21999), Typing::None);
        QCOMPARE(out.due(22000), Typing::Active);

        // A message before anything was told: the same wait
        Outgoing first;
        first.sent(0);
        first.input(true, 100);
        QCOMPARE(first.next(100), 2000);
        QCOMPARE(first.due(1999), Typing::None);
        QCOMPARE(first.due(2000), Typing::Active);
    }

    // Nothing could be sent (the connection busy): nothing to take back
    void neverTold()
    {
        Outgoing out;
        out.input(true, 0);
        out.input(false, 100);
        QCOMPARE(out.next(100), -1);
        QCOMPARE(out.due(100), Typing::None);
        QVERIFY(out.idle(100));

        // Still not sent once the writing stopped: neither "active" nor "paused"
        out.input(true, 1000);
        QCOMPARE(out.next(5999), 5999);
        QCOMPARE(out.due(5999), Typing::Active);
        QCOMPARE(out.due(6000), Typing::None);
        QCOMPARE(out.next(6000), -1);
    }

    // Who writes: "active" for 6 s, "paused" for 30 s (not shown as writing)
    void people()
    {
        People people;
        QVERIFY(people.isEmpty());
        QCOMPARE(people.next(), -1);
        QVERIFY(people.notify(u"alice"_s, Typing::Active, 0));
        QVERIFY(people.notify(u"bob"_s, Typing::Active, 1000));
        QCOMPARE(people.writing(), (QStringList{u"alice"_s, u"bob"_s}));
        QVERIFY(!people.notify(u"alice"_s, Typing::Active, 2000)); // still
        QCOMPARE(people.next(), 7000);

        QVERIFY(!people.expire(6999));
        QVERIFY(people.expire(7000)); // bob's time ran out, not alice's (renewed)
        QCOMPARE(people.writing(), QStringList{u"alice"_s});

        // Paused: no longer writing, but known
        QVERIFY(people.notify(u"alice"_s, Typing::Paused, 7500));
        QVERIFY(people.writing().isEmpty());
        QVERIFY(!people.isEmpty());
        QCOMPARE(people.next(), 37500);
        QVERIFY(!people.notify(u"alice"_s, Typing::Paused, 8000));
        // Again, as written last, in their place
        QVERIFY(people.notify(u"carol"_s, Typing::Active, 8000));
        QVERIFY(people.notify(u"ALICE"_s, Typing::Active, 8500));
        QCOMPARE(people.writing(), (QStringList{u"ALICE"_s, u"carol"_s}));

        // Renamed, gone, done
        QVERIFY(people.rename(u"alice"_s, u"alicia"_s));
        QCOMPARE(people.writing(), (QStringList{u"alicia"_s, u"carol"_s}));
        QVERIFY(!people.rename(u"dave"_s, u"david"_s));
        QVERIFY(people.remove(u"Alicia"_s));
        QVERIFY(!people.remove(u"alicia"_s));
        QVERIFY(!people.notify(u"dave"_s, Typing::Done, 9000));
        QVERIFY(!people.notify(u"dave"_s, Typing::None, 9000));
        QVERIFY(people.notify(u"carol"_s, Typing::Done, 9000));
        QVERIFY(people.isEmpty());

        // A name taken by the one renamed: the one who wrote stays, once
        QVERIFY(people.notify(u"erin"_s, Typing::Paused, 10000) == false);
        QVERIFY(people.notify(u"frank"_s, Typing::Active, 10000));
        QVERIFY(people.rename(u"frank"_s, u"erin"_s));
        QCOMPARE(people.writing(), QStringList{u"erin"_s});
        QVERIFY(people.notify(u"erin"_s, Typing::Paused, 11000));
        QVERIFY(!people.clear()); // nobody writing
        QVERIFY(people.notify(u"gina"_s, Typing::Active, 12000));
        QVERIFY(people.clear());
        QVERIFY(people.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestTyping)
#include "tst_typing.moc"
