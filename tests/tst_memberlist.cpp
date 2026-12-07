// SPDX-License-Identifier: GPL-3.0-or-later
#include "membersortmodel.h"
#include "userlistmodel.h"

#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

// The members of a channel (UserListModel) and the orders of the list that
// shows them (MemberSortModel)
class TestMemberList : public QObject
{
    Q_OBJECT

    UserListModel *members = nullptr;
    MemberSortModel *sorted = nullptr;
    QHash<QString, UserInfo> info; // what the session knows, by lower-case nick

    static QStringList column(const QAbstractItemModel *model, int role)
    {
        QStringList out;
        for (int row = 0; row < model->rowCount(); ++row)
            out << model->index(row, 0).data(role).toString();
        return out;
    }

    static QStringList nicks(const QAbstractItemModel *model) { return column(model, UserListModel::NickRole); }

    void setAway(const QString &nick, bool away)
    {
        info[nick.toLower()].away = away;
        members->infoChanged(nick);
    }

private slots:
    // A channel of a network with five ranks, two members away
    void init()
    {
        members = new UserListModel(this);
        members->setPrefixOrder(u"~&@%+"_s, u"qaohv"_s);
        info.clear();
        info[u"bob"_s].away = true;
        info[u"erin"_s].away = true;
        members->setUserInfo(&info);
        members->addNames({u"grace"_s, u"@bob"_s, u"+dave"_s, u"~founder"_s, u"Frank"_s, u"%carol"_s, u"erin"_s,
                           u"@Alice"_s});
        members->endNames();
        sorted = new MemberSortModel(this);
        sorted->setMembers(members);
    }

    void cleanup()
    {
        delete sorted;
        sorted = nullptr;
        delete members;
        members = nullptr;
    }

    // The rank of each member: the mode of their highest prefix, "-" for none
    void ranks()
    {
        QCOMPARE(column(members, UserListModel::RankRole),
                 QStringList({u"q"_s, u"o"_s, u"o"_s, u"h"_s, u"v"_s, u"-"_s, u"-"_s, u"-"_s}));
        members->setPrefix(u"grace"_s, u'+', true);
        members->setPrefix(u"grace"_s, u'&', true);
        QCOMPARE(members->member(u"grace"_s).value(u"prefixes"_s).toString(), u"&+"_s);
        QCOMPARE(column(members, UserListModel::RankRole).at(1), u"a"_s);
    }

    // By status, the default: as the channel has them (and an order not
    // known, the same)
    void byStatus()
    {
        const QStringList status = {u"founder"_s, u"Alice"_s, u"bob"_s, u"carol"_s,
                                    u"dave"_s,    u"erin"_s,  u"Frank"_s, u"grace"_s};
        QCOMPARE(sorted->order(), u"status"_s);
        QCOMPARE(nicks(sorted), status);
        QCOMPARE(nicks(members), status);
        sorted->setOrder(u"sections"_s);
        QCOMPARE(nicks(sorted), status);
        sorted->setOrder(u"whatever"_s);
        QCOMPARE(nicks(sorted), status);

        // Given a rank, taken one: in their place
        members->setPrefix(u"grace"_s, u'@', true);
        members->setPrefix(u"bob"_s, u'@', false);
        QCOMPARE(nicks(sorted), QStringList({u"founder"_s, u"Alice"_s, u"grace"_s, u"carol"_s, u"dave"_s, u"bob"_s,
                                             u"erin"_s, u"Frank"_s}));
    }

    // By name, case ignored; whoever joins or changes nick, in their place
    void byName()
    {
        sorted->setOrder(u"name"_s);
        QCOMPARE(nicks(sorted), QStringList({u"Alice"_s, u"bob"_s, u"carol"_s, u"dave"_s, u"erin"_s, u"founder"_s,
                                             u"Frank"_s, u"grace"_s}));
        members->add(u"Bea"_s);
        members->rename(u"Alice"_s, u"zed"_s);
        QCOMPARE(nicks(sorted), QStringList({u"Bea"_s, u"bob"_s, u"carol"_s, u"dave"_s, u"erin"_s, u"founder"_s,
                                             u"Frank"_s, u"grace"_s, u"zed"_s}));
        // The channel's own order is kept (the completion's)
        QCOMPARE(nicks(members).first(), u"founder"_s);
        QCOMPARE(nicks(members).at(1), u"bob"_s);
    }

    // The present first, by status; the away ones at the end, by status
    // too. Going away, coming back: moved at once
    void presentFirst()
    {
        sorted->setOrder(u"present"_s);
        QCOMPARE(nicks(sorted), QStringList({u"founder"_s, u"Alice"_s, u"carol"_s, u"dave"_s, u"Frank"_s, u"grace"_s,
                                             u"bob"_s, u"erin"_s}));
        setAway(u"carol"_s, true);
        setAway(u"erin"_s, false);
        QCOMPARE(nicks(sorted), QStringList({u"founder"_s, u"Alice"_s, u"dave"_s, u"erin"_s, u"Frank"_s, u"grace"_s,
                                             u"bob"_s, u"carol"_s}));
        members->add(u"aaron"_s, u"+"_s);
        QCOMPARE(nicks(sorted).at(2), u"aaron"_s); // before dave, by name
        // From one order to another, and back
        sorted->setOrder(u"name"_s);
        QCOMPARE(nicks(sorted).first(), u"aaron"_s);
        sorted->setOrder(u"present"_s);
        QCOMPARE(nicks(sorted).last(), u"carol"_s);
        sorted->setOrder(u"status"_s);
        QCOMPARE(nicks(sorted), nicks(members));
    }

    // In sections: how many of each rank, told again when it changes
    void rankCounts()
    {
        sorted->setOrder(u"sections"_s);
        const QVariantMap counts = sorted->rankCounts();
        QCOMPARE(counts.value(u"q"_s).toInt(), 1);
        QCOMPARE(counts.value(u"o"_s).toInt(), 2);
        QCOMPARE(counts.value(u"h"_s).toInt(), 1);
        QCOMPARE(counts.value(u"v"_s).toInt(), 1);
        QCOMPARE(counts.value(u"-"_s).toInt(), 3);
        QVERIFY(!counts.contains(u"a"_s));

        QSignalSpy changed(sorted, &MemberSortModel::rankCountsChanged);
        members->setPrefix(u"dave"_s, u'@', true);
        QVERIFY(changed.count() > 0);
        QCOMPARE(sorted->rankCounts().value(u"o"_s).toInt(), 3);
        QVERIFY(!sorted->rankCounts().contains(u"v"_s));

        changed.clear();
        members->remove(u"grace"_s);
        QVERIFY(changed.count() > 0);
        QCOMPARE(sorted->rankCounts().value(u"-"_s).toInt(), 2);

        // Another channel's members
        UserListModel other;
        other.add(u"solo"_s);
        sorted->setMembers(&other);
        QCOMPARE(sorted->rankCounts(), QVariantMap({{u"-"_s, 1}}));
        QCOMPARE(nicks(sorted), QStringList({u"solo"_s}));
        sorted->setMembers(members);
    }
};

QTEST_GUILESS_MAIN(TestMemberList)
#include "tst_memberlist.moc"
