// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagefilter.h"
#include "messagemodel.h"

#include <QSignalSpy>
#include <QTest>

class TestMessageModel : public QObject
{
    Q_OBJECT

    static MessageLine line(const QString &text, int kind = MessageModel::Message, bool self = false,
                            const QDateTime &time = QDateTime(QDate(2026, 12, 5), QTime(12, 0)))
    {
        MessageLine l;
        l.time = time;
        l.kind = kind;
        l.sender = QStringLiteral("alice");
        l.text = text;
        l.self = self;
        return l;
    }

    static int kindAt(const MessageModel &m, int row)
    {
        return m.data(m.index(row), MessageModel::KindRole).toInt();
    }

    static QString textAt(const MessageModel &m, int row)
    {
        return m.data(m.index(row), MessageModel::TextRole).toString();
    }

private slots:
    void noMarkerWhileLooking()
    {
        MessageModel m;
        m.append(line(QStringLiteral("a")));
        m.append(line(QStringLiteral("b")));
        QCOMPARE(m.count(), 3); // day separator, a, b
        QCOMPARE(m.markerRow(), -1);

        // Armed, then looked at again before anything came: no line
        m.armMarker();
        m.disarmMarker();
        m.append(line(QStringLiteral("c")));
        QCOMPARE(m.markerRow(), -1);
        QCOMPARE(m.count(), 4);
    }

    void markerBeforeWhatCameNext()
    {
        MessageModel m;
        m.append(line(QStringLiteral("seen")));
        m.armMarker();
        QCOMPARE(m.markerRow(), -1); // nothing new yet

        QSignalSpy changed(&m, &MessageModel::markerChanged);
        m.append(line(QStringLiteral("new 1")));
        QCOMPARE(m.markerRow(), 2);
        QCOMPARE(kindAt(m, 2), int(MessageModel::Marker));
        QCOMPARE(textAt(m, 3), QStringLiteral("new 1"));
        QCOMPARE(m.newLines(), 1);

        // Joins and our own messages are not counted; the line stays put
        m.append(line(QStringLiteral("bob has joined"), MessageModel::Join));
        m.append(line(QStringLiteral("mine"), MessageModel::Message, true));
        m.append(line(QStringLiteral("new 2"), MessageModel::Action));
        QCOMPARE(m.markerRow(), 2);
        QCOMPARE(m.newLines(), 2);
        QVERIFY(changed.count() >= 2);

        // Leaving again takes the line away until something new comes
        m.armMarker();
        QCOMPARE(m.markerRow(), -1);
        QCOMPARE(m.newLines(), 0);
        QCOMPARE(m.count(), 6);
        for (int row = 0; row < m.count(); ++row)
            QVERIFY(kindAt(m, row) != MessageModel::Marker);
        m.append(line(QStringLiteral("new 3")));
        QCOMPARE(m.markerRow(), 6);
        QCOMPARE(textAt(m, 7), QStringLiteral("new 3"));
    }

    void markerBeforeTheDay()
    {
        MessageModel m;
        m.append(line(QStringLiteral("yesterday")));
        m.armMarker();
        m.append(line(QStringLiteral("today"), MessageModel::Message, false,
                      QDateTime(QDate(2026, 12, 6), QTime(9, 0))));
        QCOMPARE(m.markerRow(), 2);
        QCOMPARE(kindAt(m, 2), int(MessageModel::Marker));
        QCOMPARE(kindAt(m, 3), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 4), QStringLiteral("today"));
    }

    void historyAndTrimming()
    {
        MessageModel m;
        m.append(line(QStringLiteral("live")));
        m.armMarker();
        m.append(line(QStringLiteral("new")));
        QCOMPARE(m.markerRow(), 2);

        // History from the logs goes on top, the same day: one separator
        m.prependHistory({line(QStringLiteral("old 1")), line(QStringLiteral("old 2"))});
        QCOMPARE(textAt(m, 1), QStringLiteral("old 1"));
        QCOMPARE(m.markerRow(), 4);
        QCOMPARE(kindAt(m, 4), int(MessageModel::Marker));

        // The scrollback drops its oldest lines; the marker goes with them
        while (m.markerRow() >= 0)
            m.append(line(QStringLiteral("more")));
        QCOMPARE(m.newLines(), 0);
        for (int row = 0; row < m.count(); ++row)
            QVERIFY(kindAt(m, row) != MessageModel::Marker);
    }

    void filter()
    {
        MessageModel m;
        MessageFilter f;
        f.setMessages(&m);
        QSignalSpy markerMoved(&f, &MessageFilter::markerChanged);

        MessageLine quietJoin = line(QStringLiteral("bob has joined"), MessageModel::Join);
        quietJoin.quiet = true;
        m.append(line(QStringLiteral("hello")));
        m.append(quietJoin);
        m.append(line(QStringLiteral("alice has left"), MessageModel::Part)); // she spoke lately
        m.append(line(QStringLiteral("You have joined"), MessageModel::Join, true));
        QCOMPARE(f.rowCount(), 5); // day separator and 4 lines

        f.setEvents(MessageFilter::ActiveEvents);
        QCOMPARE(f.rowCount(), 4);
        f.setEvents(MessageFilter::NoEvents);
        QCOMPARE(f.rowCount(), 3); // our own arrival stays
        QCOMPARE(f.index(2, 0).data(MessageModel::TextRole).toString(), QStringLiteral("You have joined"));

        // A quiet arrival does not take the "new messages" line, and its row
        // here follows the filter
        m.armMarker();
        m.append(quietJoin);
        QCOMPARE(m.markerRow(), -1);
        m.append(line(QStringLiteral("news")));
        QCOMPARE(m.markerRow(), 6);
        QCOMPARE(f.markerRow(), 3);
        QVERIFY(markerMoved.count() > 0);
        f.setEvents(MessageFilter::AllEvents);
        QCOMPARE(f.markerRow(), 6);
        QCOMPARE(f.rowCount(), m.count());

        // The one line of a netsplit, or of its end: hidden with the arrivals
        // and departures only, quiet or not
        for (const int kind : {int(MessageModel::Netsplit), int(MessageModel::Netjoin)}) {
            QVERIFY(MessageFilter::shows(MessageFilter::AllEvents, kind, false, true));
            QVERIFY(MessageFilter::shows(MessageFilter::ActiveEvents, kind, false, true));
            QVERIFY(!MessageFilter::shows(MessageFilter::NoEvents, kind, false, false));
        }
    }

    // The server's history, or a bouncer's playback: each line in its place
    void insertInTheirPlace()
    {
        const auto at = [](int h, int m, int s = 0, int days = 0) {
            return QDateTime(QDate(2026, 12, 5).addDays(days), QTime(h, m, s));
        };
        MessageModel m;
        m.prependHistory({line(QStringLiteral("logged"), MessageModel::Message, false, at(9, 0))});
        m.append(line(QStringLiteral("You have joined"), MessageModel::Join, true, at(12, 0)));
        QCOMPARE(m.count(), 3);

        // Said while the user was away: after the logs, before the arrival
        QSignalSpy counted(&m, &MessageModel::countChanged);
        const QList<MessageLine> added = m.insertLines(
            {line(QStringLiteral("b"), MessageModel::Message, false, at(11, 0)),
             line(QStringLiteral("a"), MessageModel::Action, false, at(10, 0))});
        QCOMPARE(added.size(), 2);
        QCOMPARE(added.at(0).text, QStringLiteral("a"));
        QCOMPARE(m.count(), 5);
        QCOMPARE(textAt(m, 1), QStringLiteral("logged"));
        QCOMPARE(textAt(m, 2), QStringLiteral("a"));
        QCOMPARE(textAt(m, 3), QStringLiteral("b"));
        QCOMPARE(textAt(m, 4), QStringLiteral("You have joined"));
        QCOMPARE(counted.count(), 1);
        QCOMPARE(m.markerRow(), -1); // not asked for

        // Lines already here are left out: the same message within a second,
        // whatever the case of the nick
        MessageLine again = line(QStringLiteral("a"), MessageModel::Action, false, at(10, 0).addMSecs(600));
        again.sender = QStringLiteral("Alice");
        MessageLine logged = line(QStringLiteral("logged"), MessageModel::Message, false, at(9, 0));
        QVERIFY(m.insertLines({again, logged}).isEmpty());
        QCOMPARE(m.count(), 5);

        // Not the same: another text, another kind, two seconds apart
        const QList<MessageLine> others = m.insertLines(
            {line(QStringLiteral("a!"), MessageModel::Action, false, at(10, 0)),
             line(QStringLiteral("a"), MessageModel::Message, false, at(10, 0)),
             line(QStringLiteral("a"), MessageModel::Action, false, at(10, 0, 2))});
        QCOMPARE(others.size(), 3);
        QCOMPARE(m.count(), 8);
        QCOMPARE(textAt(m, 7), QStringLiteral("You have joined"));

        // The day before: before the day's separator, with its own
        m.insertLines({line(QStringLiteral("yesterday"), MessageModel::Message, false, at(23, 0, 0, -1))});
        QCOMPARE(kindAt(m, 0), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 1), QStringLiteral("yesterday"));
        QCOMPARE(kindAt(m, 2), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 3), QStringLiteral("logged"));
        // Early in the day: after its separator
        m.insertLines({line(QStringLiteral("dawn"), MessageModel::Message, false, at(1, 0))});
        QCOMPARE(kindAt(m, 2), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 3), QStringLiteral("dawn"));
        QCOMPARE(textAt(m, 4), QStringLiteral("logged"));

        // What the history is asked after
        QCOMPARE(m.lastMessageTime(), at(11, 0));
        QCOMPARE(m.lastMessageTime(at(10, 30)), at(10, 0, 2));
        QVERIFY(!m.lastMessageTime(at(0, 0, 0, -1)).isValid());
    }

    void insertMarksWhatIsNew()
    {
        const auto at = [](int h, int m) { return QDateTime(QDate(2026, 12, 5), QTime(h, m)); };
        MessageModel m;
        m.append(line(QStringLiteral("seen"), MessageModel::Message, false, at(9, 0)));
        m.append(line(QStringLiteral("You have joined"), MessageModel::Join, true, at(12, 0)));

        // Not shown: the "new messages" line before the first message of others
        const QList<MessageLine> added = m.insertLines(
            {line(QStringLiteral("mine"), MessageModel::Message, true, at(10, 0)),
             line(QStringLiteral("theirs"), MessageModel::Message, false, at(11, 0)),
             line(QStringLiteral("more"), MessageModel::Notice, false, at(11, 30))},
            true);
        QCOMPARE(added.size(), 3);
        QCOMPARE(textAt(m, 2), QStringLiteral("mine"));
        QCOMPARE(m.markerRow(), 3);
        QCOMPARE(kindAt(m, 3), int(MessageModel::Marker));
        QCOMPARE(textAt(m, 4), QStringLiteral("theirs"));
        QCOMPARE(m.newLines(), 2);

        // The line stays where it is: older lines go before it, newer ones count
        m.insertLines({line(QStringLiteral("early"), MessageModel::Message, false, at(9, 30))}, true);
        QCOMPARE(m.markerRow(), 4);
        QCOMPARE(m.newLines(), 2);
        m.insertLines({line(QStringLiteral("late"), MessageModel::Message, false, at(11, 45))}, true);
        QCOMPARE(m.markerRow(), 4);
        QCOMPARE(m.newLines(), 3);
        QCOMPARE(textAt(m, m.count() - 1), QStringLiteral("You have joined"));
    }

    // Read on another device (draft/read-marker): the line goes down after
    // what was read there, never up; with nothing left, it waits for the
    // next line
    void markerAfterWhatWasReadElsewhere()
    {
        const auto at = [](int h, int m) { return QDateTime(QDate(2026, 12, 5), QTime(h, m)); };
        MessageModel m;
        m.append(line(QStringLiteral("seen"), MessageModel::Message, false, at(9, 0)));
        m.armMarker();
        m.append(line(QStringLiteral("new 1"), MessageModel::Message, false, at(10, 0)));
        m.append(line(QStringLiteral("bob has joined"), MessageModel::Join, false, at(10, 5)));
        m.append(line(QStringLiteral("new 2"), MessageModel::Message, false, at(10, 10)));
        m.append(line(QStringLiteral("new 3"), MessageModel::Action, false, at(10, 20)));
        QCOMPARE(m.markerRow(), 2);
        QCOMPARE(m.newLines(), 3);
        QCOMPARE(m.count(), 7);

        // Before the line: nothing moves
        QSignalSpy changed(&m, &MessageModel::markerChanged);
        m.markReadUpTo(at(9, 30));
        QCOMPARE(m.markerRow(), 2);
        QCOMPARE(changed.count(), 0);

        // "new 1" read: before "new 2", the arrival above the line
        m.markReadUpTo(at(10, 0));
        QCOMPARE(m.count(), 7);
        QCOMPARE(textAt(m, 2), QStringLiteral("new 1"));
        QCOMPARE(textAt(m, 3), QStringLiteral("bob has joined"));
        QCOMPARE(m.markerRow(), 4);
        QCOMPARE(kindAt(m, 4), int(MessageModel::Marker));
        QCOMPARE(textAt(m, 5), QStringLiteral("new 2"));
        QCOMPARE(m.newLines(), 2);
        QCOMPARE(changed.count(), 1);

        // Older again: it stays
        m.markReadUpTo(at(10, 0));
        m.markReadUpTo(at(9, 0));
        QCOMPARE(m.markerRow(), 4);

        m.markReadUpTo(at(10, 15));
        QCOMPARE(m.markerRow(), 5);
        QCOMPARE(textAt(m, 6), QStringLiteral("new 3"));
        QCOMPARE(m.newLines(), 1);

        // All read: no line until the next one comes
        m.markReadUpTo(at(10, 20));
        QCOMPARE(m.markerRow(), -1);
        QCOMPARE(m.newLines(), 0);
        QCOMPARE(m.count(), 6);
        for (int row = 0; row < m.count(); ++row)
            QVERIFY(kindAt(m, row) != MessageModel::Marker);
        m.append(line(QStringLiteral("new 4"), MessageModel::Message, false, at(10, 30)));
        QCOMPARE(m.markerRow(), 6);
        QCOMPARE(textAt(m, 7), QStringLiteral("new 4"));
        QCOMPARE(m.newLines(), 1);
    }

    void markerAfterWhatWasReadElsewhereTheDayBefore()
    {
        MessageModel m;
        m.append(line(QStringLiteral("seen"), MessageModel::Message, false, QDateTime(QDate(2026, 12, 5), QTime(9, 0))));
        m.armMarker();
        m.append(line(QStringLiteral("late"), MessageModel::Message, false, QDateTime(QDate(2026, 12, 5), QTime(23, 0))));
        m.append(line(QStringLiteral("next day"), MessageModel::Message, false,
                      QDateTime(QDate(2026, 12, 6), QTime(8, 0))));
        QCOMPARE(m.markerRow(), 2);

        // Above the day of the first one not read, as when it comes
        m.markReadUpTo(QDateTime(QDate(2026, 12, 5), QTime(23, 0)));
        QCOMPARE(textAt(m, 2), QStringLiteral("late"));
        QCOMPARE(m.markerRow(), 3);
        QCOMPARE(kindAt(m, 4), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 5), QStringLiteral("next day"));
        QCOMPARE(m.newLines(), 1);
    }

    // The server's history read in part on another device: the line goes
    // before the first message not read there, or nowhere
    void insertAfterWhatWasReadElsewhere()
    {
        const auto at = [](int h, int m) { return QDateTime(QDate(2026, 12, 5), QTime(h, m)); };
        const QList<MessageLine> history{
            line(QStringLiteral("read on the phone"), MessageModel::Message, false, at(10, 0)),
            line(QStringLiteral("not yet"), MessageModel::Message, false, at(11, 0)),
            line(QStringLiteral("mine"), MessageModel::Message, true, at(11, 30))};
        MessageModel m;
        m.append(line(QStringLiteral("seen"), MessageModel::Message, false, at(9, 0)));
        QCOMPARE(m.insertLines(history, true, at(10, 0)).size(), 3);
        QCOMPARE(textAt(m, 2), QStringLiteral("read on the phone"));
        QCOMPARE(m.markerRow(), 3);
        QCOMPARE(textAt(m, 4), QStringLiteral("not yet"));
        QCOMPARE(m.newLines(), 1);
        // Of others and after a time
        const auto others = [](const MessageLine &l) { return !l.self; };
        QCOMPARE(m.countAfter(at(9, 0), others), 2);
        QCOMPARE(m.countAfter(at(10, 0), others), 1);
        QCOMPARE(m.countAfter(at(11, 30), others), 0);

        MessageModel all;
        all.append(line(QStringLiteral("seen"), MessageModel::Message, false, at(9, 0)));
        all.insertLines(history, true, at(11, 0));
        QCOMPARE(all.markerRow(), -1);
        QCOMPARE(all.count(), 5);
    }

    // A conversation opened by the server's history before its logs are read
    void logsAfterTheServer()
    {
        const auto at = [](int h, int m) { return QDateTime(QDate(2026, 12, 5), QTime(h, m)); };
        MessageModel m;
        m.insertLines({line(QStringLiteral("new 1"), MessageModel::Message, false, at(11, 0)),
                       line(QStringLiteral("new 2"), MessageModel::Message, false, at(11, 5))},
                      true);
        QCOMPARE(m.markerRow(), 0);
        QCOMPARE(kindAt(m, 1), int(MessageModel::Separator));

        // The logs go on top; the day is shown once
        m.prependHistory({line(QStringLiteral("old 1"), MessageModel::Message, false, at(9, 0)),
                          line(QStringLiteral("old 2"), MessageModel::Message, false, at(9, 5))});
        QCOMPARE(m.count(), 6);
        QCOMPARE(kindAt(m, 0), int(MessageModel::Separator));
        QCOMPARE(textAt(m, 1), QStringLiteral("old 1"));
        QCOMPARE(textAt(m, 2), QStringLiteral("old 2"));
        QCOMPARE(m.markerRow(), 3);
        QCOMPARE(kindAt(m, 3), int(MessageModel::Marker));
        QCOMPARE(textAt(m, 4), QStringLiteral("new 1"));
        QCOMPARE(m.newLines(), 2);
    }

    // Pages of history, the newest first, many lines within a second:
    // each in its place, none taken for another
    void pagesOfABurst()
    {
        const QDateTime start(QDate(2026, 12, 5), QTime(12, 0));
        MessageModel m;
        m.append(line(QStringLiteral("You have joined"), MessageModel::Join, true, start.addSecs(60)));
        constexpr int total = 1200, page = 300;
        for (int end = total; end > 0; end -= page) {
            QList<MessageLine> lines;
            for (int i = end - page; i < end; ++i)
                lines << line(QStringLiteral("burst %1").arg(i), MessageModel::Message, false, start.addMSecs(i / 2));
            QCOMPARE(m.insertLines(lines).size(), page);
        }
        QCOMPARE(m.count(), total + 2);
        for (int i = 0; i < total; ++i)
            QCOMPARE(textAt(m, i + 1), QStringLiteral("burst %1").arg(i));
        QCOMPARE(textAt(m, total + 1), QStringLiteral("You have joined"));
        // Again: all there already
        QList<MessageLine> again;
        for (int i = 0; i < total; i += 7)
            again << line(QStringLiteral("burst %1").arg(i), MessageModel::Message, false, start.addMSecs(i / 2 + 300));
        QVERIFY(m.insertLines(again).isEmpty());
    }

    void clearRemovesIt()
    {
        MessageModel m;
        m.armMarker();
        m.append(line(QStringLiteral("new")));
        QCOMPARE(m.markerRow(), 0);
        m.clear();
        QCOMPARE(m.markerRow(), -1);
        m.append(line(QStringLiteral("after")));
        QCOMPARE(m.markerRow(), -1);
    }

    // The links of a line, and whether their previews are shown: written by
    // the view through the filter, kept with the line
    void linksAndPreviews()
    {
        MessageModel m;
        MessageFilter f;
        f.setMessages(&m);
        m.append(line(QStringLiteral("see https://example.org/a and www.example.com, `https://no.example`")));
        m.append(line(QStringLiteral("nothing to see")));
        const int row = 1; // after the day's separator
        QCOMPARE(m.data(m.index(0), MessageModel::LinksRole).toStringList(), QStringList());
        QCOMPARE(m.data(m.index(row), MessageModel::LinksRole).toStringList(),
                 (QStringList{QStringLiteral("https://example.org/a"), QStringLiteral("https://www.example.com")}));
        QCOMPARE(m.data(m.index(row + 1), MessageModel::LinksRole).toStringList(), QStringList());
        QCOMPARE(m.roleNames().value(MessageModel::LinksRole), QByteArray("links"));
        QCOMPARE(m.roleNames().value(MessageModel::PreviewOpenRole), QByteArray("previewOpen"));

        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        QVERIFY(!f.index(row, 0).data(MessageModel::PreviewOpenRole).toBool());
        QVERIFY(f.setData(f.index(row, 0), true, MessageModel::PreviewOpenRole));
        QVERIFY(m.data(m.index(row), MessageModel::PreviewOpenRole).toBool());
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.at(0).at(0).toModelIndex().row(), row);
        QCOMPARE(changed.at(0).at(2).value<QList<int>>(), QList<int>{MessageModel::PreviewOpenRole});
        QVERIFY(f.setData(f.index(row, 0), true, MessageModel::PreviewOpenRole)); // as it was: nothing said
        QCOMPARE(changed.count(), 1);

        // Nothing else is written
        QVERIFY(!m.setData(m.index(row), QStringLiteral("changed"), MessageModel::TextRole));
        QCOMPARE(textAt(m, row).left(3), QStringLiteral("see"));

        // Still open after a change of theme and lines coming after it
        m.refreshHtml();
        m.append(line(QStringLiteral("later")));
        QVERIFY(m.data(m.index(row), MessageModel::PreviewOpenRole).toBool());
        QVERIFY(f.setData(f.index(row, 0), false, MessageModel::PreviewOpenRole));
        QVERIFY(!m.data(m.index(row), MessageModel::PreviewOpenRole).toBool());
    }

    // An answer (IRCv3 +reply) shows the message it answers, once it is here
    void repliesFindWhatTheyAnswer()
    {
        const QDateTime noon(QDate(2026, 12, 5), QTime(12, 0));
        MessageModel m;
        MessageFilter f;
        f.setMessages(&m);
        f.setEvents(MessageFilter::NoEvents);
        MessageLine asked = line(QStringLiteral("who wants \x02tea\x02?"));
        asked.msgid = QStringLiteral("m1");
        m.append(asked);
        MessageLine join = line(QStringLiteral("bob has joined"), MessageModel::Join, false, noon.addSecs(1));
        join.sender = QStringLiteral("bob");
        m.append(join);
        MessageLine answer = line(QStringLiteral("me!"), MessageModel::Message, false, noon.addSecs(2));
        answer.sender = QStringLiteral("bob");
        answer.msgid = QStringLiteral("m2");
        answer.replyTo = QStringLiteral("m1");
        m.append(answer);
        MessageLine lost = line(QStringLiteral("yes, that one"), MessageModel::Message, false, noon.addSecs(3));
        lost.replyTo = QStringLiteral("m0");
        m.append(lost);
        // separator, asked, join, answer, lost
        const auto reply = [&m](int row, MessageModel::Roles role) { return m.data(m.index(row), role).toString(); };
        QCOMPARE(reply(3, MessageModel::ReplyToRole), QStringLiteral("m1"));
        QCOMPARE(reply(3, MessageModel::ReplySenderRole), QStringLiteral("alice"));
        QCOMPARE(reply(3, MessageModel::ReplyTextRole), QStringLiteral("who wants tea?"));
        QVERIFY(reply(3, MessageModel::ReplySenderColorRole).startsWith(u'#'));
        QCOMPARE(reply(3, MessageModel::MsgidRole), QStringLiteral("m2"));
        QVERIFY(reply(1, MessageModel::ReplyToRole).isEmpty());
        QVERIFY(reply(1, MessageModel::ReplySenderRole).isEmpty());
        // Not here: the view says so
        QCOMPARE(reply(4, MessageModel::ReplyToRole), QStringLiteral("m0"));
        QVERIFY(reply(4, MessageModel::ReplySenderRole).isEmpty());
        QVERIFY(reply(4, MessageModel::ReplyTextRole).isEmpty());
        QCOMPARE(m.roleNames().value(MessageModel::ReplySenderRole), QByteArray("replySender"));

        // Where they are, in the model and as shown (without the arrival)
        QCOMPARE(m.rowOf(QStringLiteral("m1")), 1);
        QCOMPARE(m.rowOf(QStringLiteral("m2")), 3);
        QCOMPARE(m.rowOf(QStringLiteral("m0")), -1);
        QCOMPARE(m.rowOf(QString()), -1);
        QCOMPARE(f.rowOf(QStringLiteral("m2")), 2);
        QCOMPARE(f.rowOf(QStringLiteral("m0")), -1);
        QVERIFY(m.message(QStringLiteral("m1")));
        QCOMPARE(m.message(QStringLiteral("m1"))->sender, QStringLiteral("alice"));
        QVERIFY(!m.message(QStringLiteral("m0")));

        // The message answered comes from the server's history: shown now
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        MessageLine earlier = line(QStringLiteral("anyone up for a walk?"), MessageModel::Message, false,
                                   noon.addSecs(-60));
        earlier.sender = QStringLiteral("carol");
        earlier.msgid = QStringLiteral("m0");
        QCOMPARE(m.insertLines({earlier}).size(), 1);
        const int lostRow = m.rowOf(QStringLiteral("m0")) + 4; // asked, join, answer
        QCOMPARE(textAt(m, lostRow), QStringLiteral("yes, that one"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.at(0).at(0).toModelIndex().row(), lostRow);
        QVERIFY(changed.at(0).at(2).value<QList<int>>().contains(MessageModel::ReplySenderRole));
        QCOMPARE(reply(lostRow, MessageModel::ReplySenderRole), QStringLiteral("carol"));
        QCOMPARE(reply(lostRow, MessageModel::ReplyTextRole), QStringLiteral("anyone up for a walk?"));

        // Or from the logs, above
        MessageModel logged;
        MessageLine later = line(QStringLiteral("still on?"), MessageModel::Message, false, noon.addSecs(10));
        later.replyTo = QStringLiteral("old");
        logged.append(later);
        QVERIFY(logged.data(logged.index(1), MessageModel::ReplySenderRole).toString().isEmpty());
        QSignalSpy loggedChanged(&logged, &QAbstractItemModel::dataChanged);
        MessageLine old = line(QStringLiteral("dinner at 8"), MessageModel::Message, false, noon);
        old.msgid = QStringLiteral("old");
        logged.prependHistory({old});
        QCOMPARE(loggedChanged.count(), 1);
        QCOMPARE(logged.data(logged.index(logged.rowOf(QStringLiteral("old")) + 1), MessageModel::ReplyTextRole)
                     .toString(),
                 QStringLiteral("dinner at 8"));
    }

    // A message found by its time and who said it (a mention to show), in
    // the model and as shown
    void rowOfLine()
    {
        const QDateTime noon(QDate(2026, 12, 5), QTime(12, 0));
        MessageModel m;
        MessageFilter f;
        f.setMessages(&m);
        f.setEvents(MessageFilter::NoEvents);
        m.append(line(QStringLiteral("first"), MessageModel::Message, false, noon));
        m.append(line(QStringLiteral("alice has joined"), MessageModel::Join, false, noon.addMSecs(250)));
        m.append(line(QStringLiteral("same time"), MessageModel::Message, false, noon.addMSecs(250)));
        m.append(line(QStringLiteral("again"), MessageModel::Notice, false, noon.addMSecs(250)));
        MessageLine bob = line(QStringLiteral("bob waves"), MessageModel::Action, false, noon.addSecs(1));
        bob.sender = QStringLiteral("bob");
        m.append(bob);

        // Row 0 is the day's separator; each of the same time and sender by
        // its text, the newest of the same text; not an arrival or departure
        QCOMPARE(m.rowOfLine(noon, QStringLiteral("alice"), QStringLiteral("first")), 1);
        QCOMPARE(m.rowOfLine(noon.addMSecs(250), QStringLiteral("alice"), QStringLiteral("same time")), 3);
        QCOMPARE(m.rowOfLine(noon.addMSecs(250), QStringLiteral("alice"), QStringLiteral("again")), 4);
        QCOMPARE(m.rowOfLine(noon.addMSecs(250), QStringLiteral("alice"), QStringLiteral("alice has joined")), -1);
        m.append(line(QStringLiteral("again"), MessageModel::Message, false, noon.addMSecs(250)));
        QCOMPARE(m.rowOfLine(noon.addMSecs(250), QStringLiteral("alice"), QStringLiteral("again")), 6);
        QCOMPARE(m.rowOfLine(noon.addSecs(1), QStringLiteral("bob"), QStringLiteral("bob waves")), 5);
        QCOMPARE(m.rowOfLine(noon.addSecs(1), QStringLiteral("alice"), QStringLiteral("bob waves")), -1);
        QCOMPARE(m.rowOfLine(noon.addMSecs(1), QStringLiteral("alice"), QStringLiteral("first")), -1);
        QCOMPARE(m.rowOfLine(QDateTime(), QStringLiteral("alice"), QStringLiteral("first")), -1);
        // The same time in another time zone
        QCOMPARE(m.rowOfLine(noon.toUTC(), QStringLiteral("alice"), QStringLiteral("first")), 1);
        QCOMPARE(f.rowOfLine(noon.addSecs(1), QStringLiteral("bob"), QStringLiteral("bob waves")), 4);
        QCOMPARE(f.rowOfLine(noon.addMSecs(2), QStringLiteral("bob"), QStringLiteral("bob waves")), -1);
        m.clear();
        QCOMPARE(m.rowOfLine(noon, QStringLiteral("alice"), QStringLiteral("first")), -1);
    }

    // Ours, shown as sent (no echo from the server), then in its history: it
    // gets its id, to be answered and reacted to
    void historyGivesTheIdOfALineShown()
    {
        const QDateTime noon(QDate(2026, 12, 5), QTime(12, 0));
        MessageModel m;
        m.append(line(QStringLiteral("hello"), MessageModel::Message, true, noon));
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        MessageLine replayed = line(QStringLiteral("hello"), MessageModel::Message, true, noon.addMSecs(400));
        replayed.msgid = QStringLiteral("s1");
        replayed.replyTo = QStringLiteral("p1");
        QVERIFY(m.insertLines({replayed}).isEmpty());
        QCOMPARE(m.count(), 2);
        QCOMPARE(m.data(m.index(1), MessageModel::MsgidRole).toString(), QStringLiteral("s1"));
        QCOMPARE(m.data(m.index(1), MessageModel::ReplyToRole).toString(), QStringLiteral("p1"));
        QCOMPARE(changed.count(), 1);
        QVERIFY(changed.at(0).at(2).value<QList<int>>().contains(MessageModel::MsgidRole));
        // Known already: nothing more
        replayed.msgid = QStringLiteral("s2");
        QVERIFY(m.insertLines({replayed}).isEmpty());
        QCOMPARE(m.data(m.index(1), MessageModel::MsgidRole).toString(), QStringLiteral("s1"));
        QCOMPARE(changed.count(), 1);
    }

    // IRCv3 +draft/react: who reacted with what, the user among them
    void reactions()
    {
        MessageModel m;
        MessageLine message = line(QStringLiteral("lunch?"));
        message.msgid = QStringLiteral("m1");
        m.append(message);
        m.append(line(QStringLiteral("no id")));
        const auto shown = [&m] {
            QStringList out;
            for (const QVariant &v : m.data(m.index(1), MessageModel::ReactionsRole).toList()) {
                const QVariantMap r = v.toMap();
                out << QStringLiteral("%1 %2 %3%4")
                           .arg(r.value(QStringLiteral("emoji")).toString())
                           .arg(r.value(QStringLiteral("count")).toInt())
                           .arg(r.value(QStringLiteral("nicks")).toString(),
                                r.value(QStringLiteral("mine")).toBool() ? QStringLiteral(" (mine)") : QString());
            }
            return out;
        };
        QVERIFY(shown().isEmpty());
        const QString yes = QStringLiteral("👍");
        const QString love = QStringLiteral("❤️");

        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        QVERIFY(m.react(QStringLiteral("m1"), yes, QStringLiteral("bob"), true, false));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.at(0).at(0).toModelIndex().row(), 1);
        QCOMPARE(changed.at(0).at(2).value<QList<int>>(), QList<int>{MessageModel::ReactionsRole});
        QCOMPARE(shown(), QStringList{QStringLiteral("👍 1 bob")});
        // Once each
        QVERIFY(!m.react(QStringLiteral("m1"), yes, QStringLiteral("BOB"), true, false));
        QCOMPARE(changed.count(), 1);
        QVERIFY(m.react(QStringLiteral("m1"), yes, QStringLiteral("carol"), true, false));
        QVERIFY(!m.hasOwnReaction(QStringLiteral("m1"), yes));
        const MessageLine *mine = m.react(QStringLiteral("m1"), yes, QStringLiteral("tester"), true, true);
        QVERIFY(mine);
        QCOMPARE(mine->msgid, QStringLiteral("m1"));
        QCOMPARE(mine->reactions.size(), 1);
        QVERIFY(m.hasOwnReaction(QStringLiteral("m1"), yes));
        QVERIFY(!m.react(QStringLiteral("m1"), yes, QStringLiteral("tester"), true, true));
        QVERIFY(m.react(QStringLiteral("m1"), love, QStringLiteral("bob"), true, false));
        QCOMPARE(shown(), (QStringList{QStringLiteral("👍 3 bob, carol, tester (mine)"), QStringLiteral("❤️ 1 bob")}));
        QVERIFY(!m.hasOwnReaction(QStringLiteral("m1"), love));

        // Taken back: by who reacted only
        QVERIFY(m.react(QStringLiteral("m1"), yes, QStringLiteral("Carol"), false, false));
        QVERIFY(!m.react(QStringLiteral("m1"), yes, QStringLiteral("dave"), false, false));
        QVERIFY(!m.react(QStringLiteral("m1"), QStringLiteral("🎉"), QStringLiteral("bob"), false, false));
        // The user's, whatever their nick is now
        QVERIFY(m.react(QStringLiteral("m1"), yes, QStringLiteral("tester_"), false, true));
        QVERIFY(!m.react(QStringLiteral("m1"), yes, QStringLiteral("tester_"), false, true));
        QVERIFY(!m.hasOwnReaction(QStringLiteral("m1"), yes));
        QVERIFY(m.react(QStringLiteral("m1"), love, QStringLiteral("bob"), false, false));
        QCOMPARE(shown(), QStringList{QStringLiteral("👍 1 bob")});

        // To a message not here, without an id, or nothing
        QVERIFY(!m.react(QStringLiteral("m9"), yes, QStringLiteral("bob"), true, false));
        QVERIFY(!m.react(QString(), yes, QStringLiteral("bob"), true, false));
        QVERIFY(!m.react(QStringLiteral("m1"), QString(), QStringLiteral("bob"), true, false));
        QVERIFY(!m.react(QStringLiteral("m1"), yes, QString(), true, false));
        QVERIFY(!m.hasOwnReaction(QStringLiteral("m9"), yes));

        // Not too many, nor too long
        QVERIFY(!m.react(QStringLiteral("m1"), QString(MessageModel::MaxReactionLength + 1, u'x'), QStringLiteral("bob"),
                         true, false));
        QVERIFY(m.react(QStringLiteral("m1"), QString(MessageModel::MaxReactionLength, u'x'), QStringLiteral("bob"),
                        true, false));
        for (int i = 2; i < MessageModel::MaxReactionKinds; ++i)
            QVERIFY(m.react(QStringLiteral("m1"), QString::number(i), QStringLiteral("bob"), true, false));
        QCOMPARE(shown().size(), MessageModel::MaxReactionKinds);
        QVERIFY(!m.react(QStringLiteral("m1"), QStringLiteral("one more"), QStringLiteral("bob"), true, false));
        // More people with one of them: yes
        QVERIFY(m.react(QStringLiteral("m1"), QStringLiteral("2"), QStringLiteral("carol"), true, false));
        QCOMPARE(shown().size(), MessageModel::MaxReactionKinds);
    }

    // As the logs keep them
    void reactionsKeptAsText()
    {
        QVERIFY(MessageModel::encodeReactions({}).isEmpty());
        const QList<MessageReaction> reactions{
            {QStringLiteral("👍"), {QStringLiteral("bob"), QStringLiteral("tester")}, QStringLiteral("tester")},
            {QStringLiteral("good \"one\""), {QStringLiteral("carol")}, QString()},
        };
        const QString text = MessageModel::encodeReactions(reactions);
        QVERIFY(!text.contains(u'\n'));
        QCOMPARE(MessageModel::decodeReactions(text), reactions);

        QVERIFY(MessageModel::decodeReactions(QString()).isEmpty());
        QVERIFY(MessageModel::decodeReactions(QStringLiteral("not json")).isEmpty());
        QVERIFY(MessageModel::decodeReactions(QStringLiteral(R"({"emoji":"x"})")).isEmpty());
        // Without who, nor what; the same twice; the user not among them
        const QList<MessageReaction> read = MessageModel::decodeReactions(QStringLiteral(
            R"([{"emoji":"a","nicks":[]},{"emoji":"","nicks":["bob"]},)"
            R"({"emoji":"b","nicks":["bob","","Bob","carol"],"self":"dave"},{"emoji":"c","nicks":["eve"],"self":"EVE"}])"));
        QCOMPARE(read.size(), 2);
        QCOMPARE(read.at(0).emoji, QStringLiteral("b"));
        QCOMPARE(read.at(0).nicks, (QStringList{QStringLiteral("bob"), QStringLiteral("carol")}));
        QVERIFY(read.at(0).self.isEmpty());
        QCOMPARE(read.at(1).self, QStringLiteral("EVE"));

        QString many = QStringLiteral("[");
        for (int i = 0; i < MessageModel::MaxReactionKinds + 5; ++i)
            many += QStringLiteral(R"(%1{"emoji":"%2","nicks":["bob"]})").arg(i ? QStringLiteral(",") : QString()).arg(i);
        many += u']';
        QCOMPARE(MessageModel::decodeReactions(many).size(), MessageModel::MaxReactionKinds);
    }

    // A message deleted (draft/message-redaction): what it said, its links
    // and its reactions gone, a line saying who deleted it and why; the
    // answers to it no longer quote it
    void redact()
    {
        MessageModel m;
        MessageLine message = line(QStringLiteral("see https://example.org"));
        message.msgid = QStringLiteral("m1");
        message.reactions = {{QStringLiteral("👍"), {QStringLiteral("bob")}, QString()}};
        message.previewOpen = true;
        MessageLine answer = line(QStringLiteral("nice"));
        answer.sender = QStringLiteral("bob");
        answer.msgid = QStringLiteral("m2");
        answer.replyTo = QStringLiteral("m1");
        MessageLine joined = line(QStringLiteral("carol joined"), MessageModel::Join);
        joined.msgid = QStringLiteral("m3");
        m.append(message);
        m.append(answer);
        m.append(joined);
        const int row = m.rowOf(QStringLiteral("m1"));
        const int answerRow = m.rowOf(QStringLiteral("m2"));
        const auto at = [&m](int r, int role) { return m.data(m.index(r), role); };
        QCOMPARE(at(answerRow, MessageModel::ReplyTextRole).toString(), QStringLiteral("see https://example.org"));
        QCOMPARE(at(row, MessageModel::LinksRole).toStringList().size(), 1);
        QVERIFY(!at(row, MessageModel::RedactedRole).toBool());

        QSignalSpy changed(&m, &MessageModel::dataChanged);
        const MessageLine *deleted = m.redact(QStringLiteral("m1"), QStringLiteral("Alice"), QStringLiteral("\x02typo\x02"));
        QVERIFY(deleted);
        QVERIFY(deleted->redacted);
        QVERIFY(at(row, MessageModel::RedactedRole).toBool());
        QVERIFY(at(row, MessageModel::TextRole).toString().isEmpty());
        QVERIFY(at(row, MessageModel::LinksRole).toStringList().isEmpty());
        QVERIFY(at(row, MessageModel::ReactionsRole).toList().isEmpty());
        QVERIFY(!at(row, MessageModel::PreviewOpenRole).toBool());
        // By its author, whatever the case of the nick
        QCOMPARE(at(row, MessageModel::HtmlRole).toString(), QStringLiteral("Message deleted: typo"));
        QCOMPARE(at(answerRow, MessageModel::ReplyTextRole).toString(), QStringLiteral("Message deleted: typo"));
        QCOMPARE(changed.size(), 2); // the message, and its answer

        // Not again, not one that is not here, not an event
        QVERIFY(!m.redact(QStringLiteral("m1"), QStringLiteral("bob"), QString()));
        QVERIFY(!m.redact(QStringLiteral("nope"), QStringLiteral("bob"), QString()));
        QVERIFY(!m.redact(QStringLiteral("m3"), QStringLiteral("bob"), QString()));
        QCOMPARE(changed.size(), 2);

        // By someone else, with or without a reason; by someone unknown
        QVERIFY(m.redact(QStringLiteral("m2"), QStringLiteral("carol"), QStringLiteral("spam")));
        QCOMPARE(at(answerRow, MessageModel::HtmlRole).toString(), QStringLiteral("Message deleted by carol: spam"));
        MessageLine l = line(QString());
        l.redacted = true;
        l.redactedBy = QStringLiteral("dave <op>");
        QCOMPARE(MessageModel::redactedText(l), QStringLiteral("Message deleted by dave <op>"));
        l.redactedBy.clear();
        QCOMPARE(MessageModel::redactedText(l), QStringLiteral("Message deleted"));
        // Shown as written: not as HTML
        l.redactedBy = QStringLiteral("dave <op>");
        m.append(l);
        QCOMPARE(at(m.count() - 1, MessageModel::HtmlRole).toString(),
                 QStringLiteral("Message deleted by dave &lt;op&gt;"));
    }

    // A line as a screen reader says it: who and what, without formatting
    void spokenText_data()
    {
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("sender");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("spoken");

        QTest::newRow("message") << int(MessageModel::Message) << "alice" << "\x02hi\x02 \x03" "4all\x0f  there"
                                 << "alice: hi all there";
        QTest::newRow("action") << int(MessageModel::Action) << "alice" << "waves" << "alice waves";
        QTest::newRow("notice") << int(MessageModel::Notice) << "NickServ" << "You are now identified"
                                << "Notice from NickServ: You are now identified";
        QTest::newRow("notice of nobody") << int(MessageModel::Notice) << "" << "*** Looking up your hostname"
                                          << "*** Looking up your hostname";
        QTest::newRow("several lines") << int(MessageModel::Message) << "bob" << "first\nsecond" << "bob: first second";
        QTest::newRow("arrival") << int(MessageModel::Join) << "carol" << "carol (~c@host) has joined"
                                 << "carol (~c@host) has joined";
        QTest::newRow("error") << int(MessageModel::Error) << "" << "Cannot send to channel" << "Cannot send to channel";
        QTest::newRow("separator") << int(MessageModel::Separator) << "" << "" << "";
        QTest::newRow("new messages") << int(MessageModel::Marker) << "" << "" << "";
    }

    void spokenText()
    {
        QFETCH(int, kind);
        QFETCH(QString, sender);
        QFETCH(QString, text);
        QFETCH(QString, spoken);
        MessageLine l = line(text, kind);
        l.sender = sender;
        QCOMPARE(MessageModel::spokenText(l), spoken);

        // In the model too
        MessageModel m;
        m.append(l);
        if (kind != MessageModel::Separator && kind != MessageModel::Marker)
            QCOMPARE(m.data(m.index(m.count() - 1), MessageModel::SpokenRole).toString(), spoken);
        QCOMPARE(m.roleNames().value(MessageModel::SpokenRole), QByteArray("spoken"));
    }

    // A deleted message: who said it, and that it is gone
    void spokenDeleted()
    {
        MessageLine l = line(QString(), MessageModel::Action);
        l.redacted = true;
        l.redactedBy = QStringLiteral("carol");
        l.redactReason = QStringLiteral("spam");
        QCOMPARE(MessageModel::spokenText(l), QStringLiteral("alice: Message deleted by carol: spam"));
        l.kind = MessageModel::Message;
        l.redactedBy = QStringLiteral("alice");
        l.redactReason.clear();
        QCOMPARE(MessageModel::spokenText(l), QStringLiteral("alice: Message deleted"));
    }
};

QTEST_GUILESS_MAIN(TestMessageModel)
#include "tst_messagemodel.moc"
