// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;

class TestNotifier : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    const QDateTime m_now = QDateTime(QDate(2026, 12, 5), QTime(12, 0), QTimeZone::UTC);

    // A settings file of its own for each test
    QString settingsFile() const
    {
        return m_dir.filePath(QString::fromLatin1(QTest::currentTestFunction()) + u".ini"_s);
    }

    MessageLine line(const QString &text, bool highlight = false, int kind = MessageModel::Message,
                     int secondsAgo = 0) const
    {
        MessageLine l;
        l.time = m_now.addSecs(-secondsAgo);
        l.kind = kind;
        l.sender = u"alice"_s;
        l.text = text;
        l.highlight = highlight;
        return l;
    }

private slots:
    void onlyWhatIsMeantForTheUser()
    {
        Notifier n(settingsFile());
        QObject channel, query;

        // An ordinary message, a notice, our own words: nothing
        QVERIFY(n.decide(&channel, u"#adirc"_s, false, line(u"hello"_s), false, false, m_now).isEmpty());
        QVERIFY(n.decide(&channel, u"#adirc"_s, false, line(u"tester: hi"_s, true, MessageModel::Notice), false,
                         false, m_now)
                    .isEmpty());
        MessageLine mine = line(u"to alice"_s);
        mine.self = true;
        QVERIFY(n.decide(&query, u"alice"_s, true, mine, false, false, m_now).isEmpty());

        // A mention while the window is in the background, even in the
        // conversation shown: everything
        const Notifier::Alert mention =
            n.decide(&channel, u"#adirc"_s, false, line(u"tester: \x02look\x02"_s, true), true, false, m_now);
        QVERIFY(mention.popup);
        QVERIFY(mention.flash);
        // Windows' notifications play their own sound
        QCOMPARE(mention.sound, !Notifier::popupsHaveSound());
        QCOMPARE(mention.title, u"alice in #adirc"_s);
        QCOMPARE(mention.text, u"tester: look"_s);

        // A private message: the sender is the title
        const Notifier::Alert message = n.decide(&query, u"alice"_s, true, line(u"psst"_s), false, false, m_now);
        QVERIFY(message.popup);
        QCOMPARE(message.title, u"alice"_s);
        QCOMPARE(message.text, u"psst"_s);
    }

    void whereTheUserIs()
    {
        Notifier n(settingsFile());
        QObject channel, other;

        // Reading it: nothing
        QVERIFY(n.decide(&channel, u"#adirc"_s, false, line(u"tester: hi"_s, true), true, true, m_now).isEmpty());

        // In the window, but in another conversation: the sound only, the
        // list of conversations shows the rest
        const Notifier::Alert elsewhere =
            n.decide(&other, u"#other"_s, false, line(u"tester: hi"_s, true), false, true, m_now);
        QVERIFY(!elsewhere.popup);
        QVERIFY(!elsewhere.flash);
        QVERIFY(elsewhere.sound);
    }

    void cooldownAndHistory()
    {
        Notifier n(settingsFile());
        QObject query, other, third;

        QVERIFY(!n.decide(&query, u"alice"_s, true, line(u"1"_s), false, false, m_now).isEmpty());
        // Not again so soon for this conversation, but another one alerts
        QVERIFY(n.decide(&query, u"alice"_s, true, line(u"2"_s), false, false, m_now.addSecs(2)).isEmpty());
        QVERIFY(!n.decide(&other, u"bob"_s, true, line(u"x"_s), false, false, m_now.addSecs(2)).isEmpty());
        QVERIFY(!n.decide(&query, u"alice"_s, true, line(u"3"_s), false, false,
                          m_now.addSecs(Notifier::CooldownSeconds))
                     .isEmpty());

        // Played back by a bouncer on connection: old news
        const MessageLine old = line(u"old"_s, false, MessageModel::Message, Notifier::StaleSeconds + 60);
        QVERIFY(n.decide(&third, u"carol"_s, true, old, false, false, m_now).isEmpty());
        // A server clock a little ahead is no reason to stay quiet
        const MessageLine ahead = line(u"ahead"_s, false, MessageModel::Message, -30);
        QVERIFY(!n.decide(&third, u"carol"_s, true, ahead, false, false, m_now).isEmpty());

        // From the server's history, however recent: said while the user was
        // away, not announced
        QObject fourth;
        MessageLine replayed = line(u"tester: while you were away"_s, true);
        replayed.replayed = true;
        QVERIFY(n.decide(&fourth, u"dave"_s, true, replayed, false, false, m_now).isEmpty());
    }

    void actionsAndLongLines()
    {
        Notifier n(settingsFile());
        QObject channel, query, other;

        const Notifier::Alert action = n.decide(&channel, u"#adirc"_s, false,
                                                line(u"waves at tester"_s, true, MessageModel::Action), false,
                                                false, m_now);
        QCOMPARE(action.text, u"* alice waves at tester"_s);

        // Windows' limits: 255 characters, an ellipsis at the end
        const Notifier::Alert longLine =
            n.decide(&query, u"alice"_s, true, line(QString(400, u'a')), false, false, m_now);
        QCOMPARE(longLine.text.size(), 255);
        QVERIFY(longLine.text.endsWith(QChar(0x2026)));

        // An emoji is not cut in two
        const QString emoji = QString(253, u'a') + u"\U0001F600"_s + QString(50, u'b');
        const Notifier::Alert cut = n.decide(&other, u"bob"_s, true, line(emoji), false, false, m_now);
        QCOMPARE(cut.text, QString(253, u'a') + QChar(0x2026));
    }

    void choices()
    {
        Notifier n(settingsFile());
        QObject channel, query, other;

        n.setMentions(false);
        QVERIFY(n.decide(&channel, u"#adirc"_s, false, line(u"tester: hi"_s, true), false, false, m_now).isEmpty());
        QVERIFY(!n.decide(&query, u"alice"_s, true, line(u"hi"_s), false, false, m_now).isEmpty());

        n.setMentions(true);
        n.setPrivateMessages(false);
        QVERIFY(n.decide(&other, u"bob"_s, true, line(u"hi"_s), false, false, m_now).isEmpty());
        // ... but a mention is a mention
        QVERIFY(!n.decide(&other, u"bob"_s, true, line(u"tester: hi"_s, true), false, false, m_now).isEmpty());
    }

    // A conversation's own level comes before the settings: all its
    // messages, its mentions only, or nothing
    void levels()
    {
        Notifier n(settingsFile());
        QObject a, b, c, d, e, f, g;

        QVERIFY(!n.decide(&a, u"#adirc"_s, false, line(u"hello"_s), false, false, m_now, Buffer::NotifyAll).isEmpty());
        QVERIFY(n.decide(&b, u"bob"_s, true, line(u"psst"_s), false, false, m_now, Buffer::NotifyMentions).isEmpty());
        QVERIFY(!n.decide(&b, u"bob"_s, true, line(u"tester: psst"_s, true), false, false, m_now,
                          Buffer::NotifyMentions)
                     .isEmpty());
        // Muted: a mention neither
        QVERIFY(n.decide(&c, u"#muted"_s, false, line(u"tester: hi"_s, true), false, false, m_now,
                         Buffer::NotifyNothing)
                    .isEmpty());
        QVERIFY(n.decide(&d, u"carol"_s, true, line(u"hi"_s), false, false, m_now, Buffer::NotifyNothing).isEmpty());

        // Whatever the settings say
        n.setMentions(false);
        n.setPrivateMessages(false);
        QVERIFY(n.decide(&e, u"#adirc"_s, false, line(u"tester: hi"_s, true), false, false, m_now).isEmpty());
        QVERIFY(!n.decide(&e, u"#adirc"_s, false, line(u"tester: hi"_s, true), false, false, m_now,
                          Buffer::NotifyMentions)
                     .isEmpty());
        QVERIFY(!n.decide(&f, u"dave"_s, true, line(u"hi"_s), false, false, m_now, Buffer::NotifyAll).isEmpty());
        // Still neither what is being read, nor the user's own words, nor notices
        QVERIFY(n.decide(&g, u"#adirc"_s, false, line(u"hello"_s), true, true, m_now, Buffer::NotifyAll).isEmpty());
        MessageLine mine = line(u"hello"_s);
        mine.self = true;
        QVERIFY(n.decide(&g, u"#adirc"_s, false, mine, false, false, m_now, Buffer::NotifyAll).isEmpty());
        QVERIFY(n.decide(&g, u"#adirc"_s, false, line(u"note"_s, false, MessageModel::Notice), false, false, m_now,
                         Buffer::NotifyAll)
                    .isEmpty());

        // An offer: as a private message, or as its conversation is set
        QSignalSpy popups(&n, &Notifier::popupRequested);
        n.notifyEvent(&a, u"bob"_s, u"offers to send you a file"_s, false);
        QCOMPARE(popups.count(), 0);
        n.notifyEvent(&a, u"bob"_s, u"offers to send you a file"_s, false, Buffer::NotifyMentions);
        QCOMPARE(popups.count(), 1);
        n.setPrivateMessages(true);
        n.notifyEvent(&a, u"bob"_s, u"offers to send you a file"_s, false, Buffer::NotifyNothing);
        QCOMPARE(popups.count(), 1);
    }

    void settings()
    {
        {
            Notifier n(settingsFile());
            QVERIFY(n.mentions() && n.privateMessages() && n.popups() && n.sound() && n.flash());
            QSignalSpy changed(&n, &Notifier::settingsChanged);
            n.setPopups(false);
            n.setSound(false);
            n.setSound(false);
            QCOMPARE(changed.count(), 2);

            // Neither a notification nor a sound: the taskbar only
            QObject channel, other;
            const Notifier::Alert alert =
                n.decide(&channel, u"#adirc"_s, false, line(u"tester"_s, true), false, false, m_now);
            QVERIFY(!alert.popup);
            QVERIFY(!alert.sound);
            QVERIFY(alert.flash);
            n.setFlash(false);
            QVERIFY(n.decide(&other, u"#other"_s, false, line(u"tester"_s, true), false, false, m_now).isEmpty());
            n.setPrivateMessages(false);
        }

        // Kept in the profile
        const Notifier again(settingsFile());
        QVERIFY(!again.popups());
        QVERIFY(!again.sound());
        QVERIFY(!again.flash());
        QVERIFY(!again.privateMessages());
        QVERIFY(again.mentions());
    }

    void friends()
    {
        Notifier n(settingsFile());
        QVERIFY(n.friends());
        const QStringList alice{u"alice"_s};

        // In the background: a notification, and no taskbar
        const Notifier::Alert alert = n.decideFriends(alice, u"Libera"_s, false, m_now);
        QVERIFY(alert.popup);
        QVERIFY(!alert.flash);
        QCOMPARE(alert.sound, !Notifier::popupsHaveSound());
        QCOMPARE(alert.title, u"alice"_s);
        QCOMPARE(alert.text, u"is online on Libera"_s);

        // The others who come back with them, after a netsplit: not each one
        QVERIFY(n.decideFriends({u"bob"_s}, u"Libera"_s, false, m_now.addSecs(2)).isEmpty());
        const Notifier::Alert later =
            n.decideFriends({u"bob"_s, u"carol"_s}, u"OFTC"_s, false, m_now.addSecs(Notifier::CooldownSeconds + 3));
        QCOMPARE(later.title, u"bob, carol"_s);
        QCOMPARE(later.text, u"are online on OFTC"_s);

        // In front: the sound only
        const Notifier::Alert front = n.decideFriends(alice, u"Libera"_s, true, m_now.addSecs(60));
        QVERIFY(!front.popup);
        QVERIFY(front.sound);

        n.setFriends(false);
        QVERIFY(n.decideFriends(alice, u"Libera"_s, false, m_now.addSecs(120)).isEmpty());
        QVERIFY(!Notifier(settingsFile()).friends());

        // The sound only, and it is off: nothing, and no cooldown
        Notifier quiet(settingsFile() + u"2"_s);
        quiet.setPopups(false);
        quiet.setSound(false);
        QVERIFY(quiet.decideFriends(alice, u"Libera"_s, false, m_now).isEmpty());
        quiet.setSound(true);
        QVERIFY(!quiet.decideFriends(alice, u"Libera"_s, false, m_now).isEmpty());
    }

    void highlights()
    {
        {
            Notifier n(settingsFile());
            QVERIFY(n.highlightWords().isEmpty());
            QVERIFY(!n.highlighter().matches(u"adirc"_s));
            QSignalSpy changed(&n, &Notifier::highlightsChanged);
            n.setHighlightWords(u"adIRC\n\n/[oops/\nrelease*"_s);
            n.setHighlightWords(u"adIRC\n\n/[oops/\nrelease*"_s);
            n.setHighlightExceptions(u"ChanServ\n*!*@bots.example"_s);
            QCOMPARE(changed.count(), 2);
            QVERIFY(n.highlighter().matches(u"I like adirc"_s));
            QVERIFY(n.highlighter().matches(u"releases"_s));
            QCOMPARE(n.highlightErrors().size(), 1);
            QVERIFY(n.highlighter().isExempt(u"ChanServ!s@services."_s));
        }

        // Kept in the profile as typed
        {
            Notifier again(settingsFile());
            QCOMPARE(again.highlightWords(), u"adIRC\n\n/[oops/\nrelease*"_s);
            QCOMPARE(again.highlightExceptions(), u"ChanServ\n*!*@bots.example"_s);
            QVERIFY(again.highlighter().matches(u"ADIRC"_s));
            QVERIFY(again.highlighter().isExempt(u"x!y@bots.example"_s));
            again.setHighlightWords(u"  \n"_s);
            again.setHighlightExceptions(QString());
        }

        // Nothing left: nothing kept
        const QSettings settings(settingsFile(), QSettings::IniFormat);
        QVERIFY(!settings.contains(u"highlights/words"_s));
        QVERIFY(!settings.contains(u"highlights/exceptions"_s));
    }

    void notifyAndPreview()
    {
        Notifier n(settingsFile());
        n.setSound(false); // no noise from the tests
        QSignalSpy popups(&n, &Notifier::popupRequested);
        QSignalSpy flashes(&n, &Notifier::flashRequested);
        QObject query;

        MessageLine l = line(u"psst"_s);
        l.time = QDateTime::currentDateTimeUtc();
        n.notify(&query, u"alice"_s, true, l, false, false);
        QCOMPARE(popups.count(), 1);
        QCOMPARE(popups.at(0).at(0).value<QObject *>(), &query);
        QCOMPARE(popups.at(0).at(1).toString(), u"alice"_s);
        QCOMPARE(popups.at(0).at(2).toString(), u"psst"_s);
        QCOMPARE(flashes.count(), 1);

        n.notify(&query, u"alice"_s, true, l, false, false);
        QCOMPARE(popups.count(), 1);

        // The preview shows a notification, whatever the window
        n.preview();
        QCOMPARE(popups.count(), 2);
        QCOMPARE(popups.at(1).at(0).value<QObject *>(), nullptr);
    }
};

QTEST_GUILESS_MAIN(TestNotifier)
#include "tst_notifier.moc"
