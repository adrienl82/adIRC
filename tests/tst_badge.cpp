// SPDX-License-Identifier: GPL-3.0-or-later
// The number on adIRC's icon: what counts in a conversation, in all of
// them, and the icon of the notification area with it. How the
// conversations keep their count, and the application the number, is
// checked in the UI harness.
#include "buffer.h"
#include "mentionbadge.h"

#include <QTest>

namespace {

MessageLine line(MessageModel::Kind kind, const QString &sender, bool highlight = false, bool self = false)
{
    MessageLine l;
    l.time = QDateTime::currentDateTime();
    l.kind = kind;
    l.sender = sender;
    l.text = QStringLiteral("hello");
    l.highlight = highlight;
    l.self = self;
    return l;
}

bool reddish(QRgb pixel)
{
    return qRed(pixel) > 180 && qGreen(pixel) < 120 && qBlue(pixel) < 120 && qAlpha(pixel) > 200;
}

bool whitish(QRgb pixel)
{
    return qRed(pixel) > 200 && qGreen(pixel) > 200 && qBlue(pixel) > 200 && qAlpha(pixel) > 200;
}

} // namespace

class TestBadge : public QObject
{
    Q_OBJECT

private slots:
    void forUser();
    void count();
    void levels();
    void label();
    void trayIcon();
    void provider();
};

// The lines meant for the user: those of others that mention them, and
// all of those of a private conversation; only messages, actions and notices
void TestBadge::forUser()
{
    const QString alice = QStringLiteral("alice");
    // In a channel or a console: what mentions the user
    QVERIFY(!Buffer::isForUser(line(MessageModel::Message, alice), false));
    QVERIFY(Buffer::isForUser(line(MessageModel::Message, alice, true), false));
    QVERIFY(Buffer::isForUser(line(MessageModel::Action, alice, true), false));
    QVERIFY(Buffer::isForUser(line(MessageModel::Notice, QStringLiteral("NickServ"), true), false));
    // In a private conversation: everything they are told
    QVERIFY(Buffer::isForUser(line(MessageModel::Message, alice), true));
    QVERIFY(Buffer::isForUser(line(MessageModel::Action, alice), true));
    QVERIFY(Buffer::isForUser(line(MessageModel::Notice, alice), true));
    // Never what the user says, even with their nick in it
    QVERIFY(!Buffer::isForUser(line(MessageModel::Message, QStringLiteral("me"), true, true), false));
    QVERIFY(!Buffer::isForUser(line(MessageModel::Message, QStringLiteral("me"), false, true), true));
    // Nor arrivals, departures and the rest
    for (MessageModel::Kind kind : {MessageModel::Join, MessageModel::Part, MessageModel::Quit, MessageModel::Nick,
                                    MessageModel::Topic, MessageModel::Info}) {
        QVERIFY(!Buffer::isForUser(line(kind, alice, true), false));
        QVERIFY(!Buffer::isForUser(line(kind, alice, true), true));
    }
}

// All of them, as the settings choose
void TestBadge::count()
{
    // Unread lines, of them those that mention the user
    const QList<MentionBadge::Unread> all{
        {false, 1, 1}, // a server console: a notice with the user's nick
        {false, 5, 2}, // a channel: five messages, two of them mentions
        {false, 3, 0}, // another one: messages, none for the user
        {true, 1, 0},  // a private conversation
        {true, 0, 0},  // another one, read
    };
    QCOMPARE(MentionBadge::count(all, true, true), 4);
    QCOMPARE(MentionBadge::count(all, true, false), 3);
    QCOMPARE(MentionBadge::count(all, false, true), 1);
    QCOMPARE(MentionBadge::count(all, false, false), 0);
    QCOMPARE(MentionBadge::count({}, true, true), 0);
    QCOMPARE(MentionBadge::count({{true, 250, 0}, {false, 4, 3}}, true, true), 253);
    // Without the private messages, a mention in private still is one
    QCOMPARE(MentionBadge::count({{true, 4, 1}}, true, false), 1);
    QCOMPARE(MentionBadge::count({{true, 4, 1}}, false, false), 0);
}

// What a conversation set apart wants (Buffer::wants), what it has in
// effect (Buffer::effectiveLevel), and what it counts
void TestBadge::levels()
{
    // Compared with ==: QCOMPARE would print the enum, and Buffer's moc is
    // not linked here
    using B = Buffer;
    // Left to the settings: the mentions, and all of a private conversation
    QVERIFY(B::wants(B::NotifyDefault, false, true, true, true));
    QVERIFY(!B::wants(B::NotifyDefault, false, false, true, true));
    QVERIFY(B::wants(B::NotifyDefault, true, false, true, true));
    QVERIFY(!B::wants(B::NotifyDefault, true, false, true, false));
    QVERIFY(B::wants(B::NotifyDefault, true, true, true, false));
    QVERIFY(!B::wants(B::NotifyDefault, false, true, false, true));
    QVERIFY(B::effectiveLevel(B::NotifyDefault, false, true, true) == B::NotifyMentions);
    QVERIFY(B::effectiveLevel(B::NotifyDefault, true, true, true) == B::NotifyAll);
    QVERIFY(B::effectiveLevel(B::NotifyDefault, true, true, false) == B::NotifyMentions);
    QVERIFY(B::effectiveLevel(B::NotifyDefault, false, false, true) == B::NotifyNothing);
    QVERIFY(B::effectiveLevel(B::NotifyDefault, true, false, false) == B::NotifyNothing);

    const B::NotifyLevel all[] = {B::NotifyDefault, B::NotifyAll, B::NotifyMentions, B::NotifyNothing};
    for (const bool mentions : {false, true}) {
        for (const bool privateMessages : {false, true}) {
            for (const bool privateConversation : {false, true}) {
                // Set: whatever the settings say
                QVERIFY(B::wants(B::NotifyAll, privateConversation, false, mentions, privateMessages));
                QVERIFY(B::wants(B::NotifyMentions, privateConversation, true, mentions, privateMessages));
                QVERIFY(!B::wants(B::NotifyMentions, privateConversation, false, mentions, privateMessages));
                QVERIFY(!B::wants(B::NotifyNothing, privateConversation, true, mentions, privateMessages));
                for (const B::NotifyLevel level : all) {
                    // The level in effect wants the same lines
                    const B::NotifyLevel effective =
                        B::effectiveLevel(level, privateConversation, mentions, privateMessages);
                    QVERIFY(effective != B::NotifyDefault);
                    QVERIFY(level == B::NotifyDefault || effective == level);
                    for (const bool highlight : {false, true}) {
                        QVERIFY(B::wants(effective, privateConversation, highlight, false, false)
                                == B::wants(level, privateConversation, highlight, mentions, privateMessages));
                    }
                }
            }
        }
    }

    // The number: each conversation as it is set, whatever the settings
    const QList<MentionBadge::Unread> set{
        {false, 5, 2, B::NotifyAll},      // a channel: all its messages
        {true, 4, 1, B::NotifyMentions},  // a private conversation: its mention
        {false, 6, 3, B::NotifyNothing},  // muted
        {true, 2, 0, B::NotifyNothing},   // muted
    };
    QCOMPARE(MentionBadge::count(set, true, true), 6);
    QCOMPARE(MentionBadge::count(set, false, false), 6);
}

void TestBadge::label()
{
    QCOMPARE(MentionBadge::label(1), QStringLiteral("1"));
    QCOMPARE(MentionBadge::label(9), QStringLiteral("9"));
    QCOMPARE(MentionBadge::label(10), QStringLiteral("9+"));
    QCOMPARE(MentionBadge::label(250), QStringLiteral("9+"));
}

// The icon with a red disc at its bottom right, the rest as it was
void TestBadge::trayIcon()
{
    const QImage plain = MentionBadge::trayIcon(0, 32);
    QCOMPARE(plain.size(), QSize(32, 32));
    const QImage resource = QImage(QStringLiteral(":/icons/adirc-32.png")).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QVERIFY(!resource.isNull());
    QCOMPARE(plain, resource);

    for (int count : {3, 42}) {
        const QImage badged = MentionBadge::trayIcon(count, 32);
        QCOMPARE(badged.size(), QSize(32, 32));
        QVERIFY(badged != plain);
        // A red disc, 20 pixels wide, centered on (21.76, 21.76): red
        // below the number...
        const QRgb below = badged.pixel(22, 30);
        QVERIFY2(reddish(below), qPrintable(QStringLiteral("%1: %2").arg(count).arg(below, 8, 16, QLatin1Char('0'))));
        // ...which is white, in the middle
        int white = 0;
        for (int y = 17; y < 27; ++y) {
            for (int x = 17; x < 27; ++x)
                white += whitish(badged.pixel(x, y)) ? 1 : 0;
        }
        QVERIFY2(white >= 5, qPrintable(QStringLiteral("%1: %2 white pixels").arg(count).arg(white)));
        // The top left quarter is untouched
        for (int y = 0; y < 10; ++y) {
            for (int x = 0; x < 10; ++x)
                QCOMPARE(badged.pixel(x, y), plain.pixel(x, y));
        }
    }

    // Other sizes, from the nearest icon above
    QCOMPARE(MentionBadge::trayIcon(5, 16).size(), QSize(16, 16));
    QCOMPARE(MentionBadge::trayIcon(5, 20).size(), QSize(20, 20));
    QCOMPARE(MentionBadge::trayIcon(5, 64).size(), QSize(64, 64));
}

void TestBadge::provider()
{
    BadgeImageProvider provider;
    QSize size;
    QImage image = provider.requestImage(QStringLiteral("tray/5"), &size, QSize());
    QCOMPARE(size, QSize(32, 32));
    QCOMPARE(image, MentionBadge::trayIcon(5, 32));
    image = provider.requestImage(QStringLiteral("tray/12"), &size, QSize(64, 64));
    QCOMPARE(size, QSize(64, 64));
    QCOMPARE(image, MentionBadge::trayIcon(12, 64));
}

QTEST_MAIN(TestBadge)
#include "tst_badge.moc"
