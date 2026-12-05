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
};

QTEST_GUILESS_MAIN(TestMessageModel)
#include "tst_messagemodel.moc"
