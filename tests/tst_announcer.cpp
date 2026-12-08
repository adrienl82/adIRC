// SPDX-License-Identifier: GPL-3.0-or-later
#include "announcer.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;

class TestAnnouncer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    const QDateTime m_now = QDateTime(QDate(2026, 12, 8), QTime(12, 0), QTimeZone::UTC);

    // A settings file of its own for each test
    QString settingsFile() const
    {
        return m_dir.filePath(QString::fromLatin1(QTest::currentTestFunction()) + u".ini"_s);
    }

    MessageLine line(const QString &text, int kind = MessageModel::Message, bool highlight = false,
                     int secondsAgo = 0) const
    {
        MessageLine l;
        l.time = m_now.addSecs(-secondsAgo);
        l.kind = kind;
        l.sender = kind == MessageModel::Message || kind == MessageModel::Action || kind == MessageModel::Notice
                       ? u"alice"_s
                       : QString();
        l.text = text;
        l.highlight = highlight;
        return l;
    }

    // In #adirc, shown or not, as the conversation is set
    Announcer::Announcement inChannel(const Announcer &a, const MessageLine &l, bool current,
                                      Buffer::NotifyLevel level = Buffer::NotifyDefault) const
    {
        return a.decide(u"#adirc"_s, false, l, current, level, true, true, m_now);
    }

private slots:
    // The conversation shown: what is said there, in the order it comes,
    // not who comes and goes
    void conversationShown()
    {
        Announcer a(settingsFile());
        QCOMPARE(a.mode(), Announcer::Everything);

        Announcer::Announcement told = inChannel(a, line(u"\x02hello\x02 \x03" "4everyone"_s), true);
        QCOMPARE(told.text, u"alice: hello everyone"_s);
        QVERIFY(!told.assertive);
        QVERIFY(!told.forUser);
        QCOMPARE(inChannel(a, line(u"waves"_s, MessageModel::Action), true).text, u"alice waves"_s);
        QCOMPARE(inChannel(a, line(u"the server restarts"_s, MessageModel::Notice), true).text,
                 u"Notice from alice: the server restarts"_s);
        QCOMPARE(inChannel(a, line(u"bob changed the topic to: news"_s, MessageModel::Topic), true).text,
                 u"bob changed the topic to: news"_s);
        QCOMPARE(inChannel(a, line(u"bob was kicked by carol (spam)"_s, MessageModel::Kick), true).text,
                 u"bob was kicked by carol (spam)"_s);
        QCOMPARE(inChannel(a, line(u"End of /WHOIS list"_s, MessageModel::Info), true).text, u"End of /WHOIS list"_s);

        // A mention there: in its turn, never held back
        told = inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), true);
        QCOMPARE(told.text, u"alice: tester: look"_s);
        QVERIFY(!told.assertive);
        QVERIFY(told.forUser);
        // An error: for the user too
        told = inChannel(a, line(u"Cannot send to channel"_s, MessageModel::Error), true);
        QCOMPARE(told.text, u"Cannot send to channel"_s);
        QVERIFY(told.forUser);

        // Arrivals, departures, nicks, modes, the MOTD: not told
        for (const int kind : {int(MessageModel::Join), int(MessageModel::Part), int(MessageModel::Quit),
                               int(MessageModel::Nick), int(MessageModel::Mode), int(MessageModel::Netsplit),
                               int(MessageModel::Netjoin), int(MessageModel::Motd)})
            QVERIFY2(inChannel(a, line(u"bob has joined"_s, kind), true).isEmpty(), qPrintable(QString::number(kind)));

        // Not news: the user's words, the server's history, old lines, a
        // deleted message
        MessageLine mine = line(u"hi alice"_s);
        mine.self = true;
        QVERIFY(inChannel(a, mine, true).isEmpty());
        MessageLine replayed = line(u"said while away"_s);
        replayed.replayed = true;
        QVERIFY(inChannel(a, replayed, true).isEmpty());
        QVERIFY(inChannel(a, line(u"an hour ago"_s, MessageModel::Message, false, 3600), true).isEmpty());
        MessageLine deleted = line(QString());
        deleted.redacted = true;
        QVERIFY(inChannel(a, deleted, true).isEmpty());

        // Muted: still read where the user is
        QCOMPARE(inChannel(a, line(u"hello"_s), true, Buffer::NotifyNothing).text, u"alice: hello"_s);
    }

    // Elsewhere: what is for the user, with where, at once
    void elsewhere()
    {
        Announcer a(settingsFile());

        QVERIFY(inChannel(a, line(u"hello"_s), false).isEmpty());
        QVERIFY(inChannel(a, line(u"Cannot send to channel"_s, MessageModel::Error), false).isEmpty());
        QVERIFY(inChannel(a, line(u"tester: news"_s, MessageModel::Notice, true), false).isEmpty());

        Announcer::Announcement told = inChannel(a, line(u"tester: \x1dlook\x1d"_s, MessageModel::Message, true), false);
        QCOMPARE(told.text, u"alice in #adirc: tester: look"_s);
        QVERIFY(told.assertive);
        QVERIFY(told.forUser);
        QCOMPARE(inChannel(a, line(u"waves at tester"_s, MessageModel::Action, true), false).text,
                 u"In #adirc: alice waves at tester"_s);

        told = a.decide(u"alice"_s, true, line(u"are you there?"_s), false, Buffer::NotifyDefault, true, true, m_now);
        QCOMPARE(told.text, u"Private message from alice: are you there?"_s);
        QVERIFY(told.assertive);
        QCOMPARE(a.decide(u"alice"_s, true, line(u"waves"_s, MessageModel::Action), false, Buffer::NotifyDefault, true,
                          true, m_now)
                     .text,
                 u"Private message: alice waves"_s);

        // As the conversation is set, or as the notifications are
        QVERIFY(inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), false, Buffer::NotifyNothing)
                    .isEmpty());
        QCOMPARE(inChannel(a, line(u"hello"_s), false, Buffer::NotifyAll).text, u"alice in #adirc: hello"_s);
        QVERIFY(a.decide(u"#adirc"_s, false, line(u"tester: look"_s, MessageModel::Message, true), false,
                         Buffer::NotifyDefault, false, true, m_now)
                    .isEmpty());
        QVERIFY(a.decide(u"alice"_s, true, line(u"hi"_s), false, Buffer::NotifyDefault, true, false, m_now).isEmpty());
    }

    // Only what is for the user; or nothing
    void modes()
    {
        Announcer a(settingsFile());
        QSignalSpy changed(&a, &Announcer::modeChanged);

        a.setMode(Announcer::ForUser);
        QCOMPARE(changed.size(), 1);
        QVERIFY(inChannel(a, line(u"hello"_s), true).isEmpty());
        QVERIFY(inChannel(a, line(u"End of /WHOIS list"_s, MessageModel::Info), true).isEmpty());
        QCOMPARE(inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), true).text,
                 u"alice: tester: look"_s);
        QCOMPARE(inChannel(a, line(u"Cannot send to channel"_s, MessageModel::Error), true).text,
                 u"Cannot send to channel"_s);
        QCOMPARE(inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), false).text,
                 u"alice in #adirc: tester: look"_s);
        // A conversation that notifies all its messages: all are for the user
        QCOMPARE(inChannel(a, line(u"hello"_s), true, Buffer::NotifyAll).text, u"alice: hello"_s);

        a.setMode(Announcer::Nothing);
        QVERIFY(inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), true).isEmpty());
        QVERIFY(inChannel(a, line(u"tester: look"_s, MessageModel::Message, true), false).isEmpty());
        QVERIFY(inChannel(a, line(u"Cannot send to channel"_s, MessageModel::Error), true).isEmpty());

        // Kept in the profile
        QCOMPARE(changed.size(), 2);
        QCOMPARE(QSettings(settingsFile(), QSettings::IniFormat).value(u"accessibility/announce"_s).toString(),
                 u"nothing"_s);
        QCOMPARE(Announcer(settingsFile()).mode(), Announcer::Nothing);
        a.setMode(Announcer::ForUser);
        QCOMPARE(Announcer(settingsFile()).mode(), Announcer::ForUser);
        a.setMode(Announcer::Mode(7));
        QCOMPARE(a.mode(), Announcer::ForUser);
        QCOMPARE(changed.size(), 3);
        QSettings(settingsFile(), QSettings::IniFormat).setValue(u"accessibility/announce"_s, u"loud"_s);
        QCOMPARE(Announcer(settingsFile()).mode(), Announcer::Everything);
    }

    // Lines that come together: the first ones, then how many others
    void bursts()
    {
        Announcer a(settingsFile());
        QSignalSpy told(&a, &Announcer::announced);
        const auto said = [&told](int i) { return told.at(i).at(0).toString(); };

        for (int i = 0; i < 6; ++i)
            a.add({u"line %1"_s.arg(i)}, 1000 + i * 10);
        QCOMPARE(told.size(), Announcer::BurstLines);
        QCOMPARE(said(2), u"line 2"_s);
        a.endBurst();
        QCOMPARE(told.size(), 4);
        QCOMPARE(said(3), u"3 more lines"_s);
        QVERIFY(!told.at(3).at(1).toBool());

        // One more: itself. What is for the user is never held.
        told.clear();
        for (int i = 0; i < 4; ++i)
            a.add({u"line %1"_s.arg(i)}, 5000 + i * 100);
        a.add({u"alice in #help: tester?"_s, true, true}, 5400);
        QCOMPARE(told.size(), 4);
        QCOMPARE(said(3), u"alice in #help: tester?"_s);
        QVERIFY(told.at(3).at(1).toBool());
        // The next line, later: what was held first
        a.add({u"later"_s}, 9000);
        QCOMPARE(told.size(), 6);
        QCOMPARE(said(4), u"line 3"_s);
        QCOMPARE(said(5), u"later"_s);

        // Lines further apart than a burst: all of them
        told.clear();
        for (int i = 0; i < 5; ++i)
            a.add({u"slow %1"_s.arg(i)}, 20000 + i * Announcer::BurstGapMs);
        QCOMPARE(told.size(), 5);

        // The end of a burst comes by itself
        told.clear();
        for (int i = 0; i < 5; ++i) {
            MessageLine l = line(u"fast %1"_s.arg(i));
            l.time = QDateTime::currentDateTimeUtc();
            a.lineAdded(u"#adirc"_s, false, l, true, true, Buffer::NotifyDefault, true, true);
        }
        // In the background: nothing
        a.lineAdded(u"#adirc"_s, false, line(u"hidden"_s), true, false, Buffer::NotifyDefault, true, true);
        a.eventAdded(u"alice offers to send you notes.txt"_s, false, true);
        a.eventAdded(u"alice offers to send you notes.txt"_s, true, false);
        QCOMPARE(told.size(), Announcer::BurstLines);
        QTRY_COMPARE(told.size(), Announcer::BurstLines + 1);
        QCOMPARE(said(Announcer::BurstLines), u"2 more lines"_s);
        a.eventAdded(u"alice offers to send you notes.txt"_s, true, true);
        QCOMPARE(said(told.size() - 1), u"alice offers to send you notes.txt"_s);
    }
};

QTEST_MAIN(TestAnnouncer)
#include "tst_announcer.moc"
