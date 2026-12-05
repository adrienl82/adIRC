// SPDX-License-Identifier: GPL-3.0-or-later
#include "channellistfilter.h"
#include "channellistmodel.h"

#include <QSignalSpy>
#include <QTest>

class TestChannelList : public QObject
{
    Q_OBJECT

private slots:
    void cleanTopic_data();
    void cleanTopic();
    void batches();
    void sameChannelTwice();
    void stopped();
    void joined();
    void search();
    void sort();
};

namespace {

QStringList names(const QAbstractItemModel &model)
{
    QStringList out;
    for (int row = 0; row < model.rowCount(); ++row)
        out << model.index(row, 0).data(ChannelListModel::NameRole).toString();
    return out;
}

void fill(ChannelListModel &model)
{
    model.begin();
    model.add(QStringLiteral("#linux"), 1200, QStringLiteral("Linux help and talk"));
    model.add(QStringLiteral("##linux"), 300, QStringLiteral("Unofficial, about the kernel"));
    model.add(QStringLiteral("#python"), 1200, QStringLiteral("Python"));
    model.add(QStringLiteral("#adirc"), 4, QStringLiteral("adIRC dev channel, Qt and QML"));
    model.add(QStringLiteral("#Bash"), 50, QStringLiteral("GNU Bash, no Linux talk"));
    model.add(QStringLiteral("&local"), 2, QString());
    model.finish();
}

} // namespace

void TestChannelList::cleanTopic_data()
{
    QTest::addColumn<QString>("topic");
    QTest::addColumn<QString>("shown");
    QTest::newRow("plain") << "Welcome" << "Welcome";
    QTest::newRow("formatting") << "\x02" "Bold\x02 and \x03" "04red\x03 text" << "Bold and red text";
    QTest::newRow("modes") << "[+nt] Welcome" << "Welcome";
    QTest::newRow("modes with a limit") << "[+ntl 50] Welcome" << "Welcome";
    QTest::newRow("only modes") << "[+nt]" << "";
    QTest::newRow("brackets later") << "Welcome [+nt]" << "Welcome [+nt]";
    QTest::newRow("not modes") << "[news] Today" << "[news] Today";
}

void TestChannelList::cleanTopic()
{
    QFETCH(QString, topic);
    QFETCH(QString, shown);
    QCOMPARE(ChannelListModel::cleanTopic(topic), shown);
}

void TestChannelList::batches()
{
    ChannelListModel model;
    QSignalSpy loading(&model, &ChannelListModel::loadingChanged);
    model.begin();
    QVERIFY(model.isLoading());
    QCOMPARE(loading.count(), 1);
    for (int i = 0; i < 2500; ++i)
        model.add(QStringLiteral("#c%1").arg(i), i % 40, QStringLiteral("topic %1").arg(i));
    // Not one row at a time: they come together, a moment later
    QCOMPARE(model.rowCount(), 0);
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QTRY_COMPARE(model.rowCount(), 2500);
    QCOMPARE(inserted.count(), 1);
    QVERIFY(model.isLoading());
    QVERIFY(!model.updated().isValid());

    model.add(QStringLiteral("#last"), 1, QString());
    model.finish();
    QCOMPARE(model.total(), 2501);
    QVERIFY(!model.isLoading());
    QVERIFY(model.updated().isValid());
    QVERIFY(model.error().isEmpty());

    // A new list replaces it, once it comes
    model.begin();
    QVERIFY(model.isLoading());
    QCOMPARE(model.total(), 2501);
    model.add(QStringLiteral("#new"), 1, QString());
    QCOMPARE(model.total(), 2501);
    QTRY_COMPARE(model.total(), 1);
    model.finish();
    QCOMPARE(names(model), QStringList({"#new"}));

    // An empty list
    model.begin();
    model.finish();
    QCOMPARE(model.total(), 0);
}

void TestChannelList::sameChannelTwice()
{
    ChannelListModel model;
    model.begin();
    model.add(QStringLiteral("#a"), 1, QStringLiteral("first"));
    model.add(QStringLiteral("#A"), 2, QStringLiteral("second"));
    model.finish();
    QCOMPARE(model.total(), 1);
    QCOMPARE(model.entry(0).users, 2);
    model.add(QStringLiteral("#a"), 3, QStringLiteral("third"));
    model.finish();
    QCOMPARE(model.total(), 1);
    QCOMPARE(model.entry(0).topic, QStringLiteral("third"));
}

void TestChannelList::stopped()
{
    ChannelListModel model;
    model.begin();
    model.add(QStringLiteral("#a"), 1, QString());
    model.fail(QStringLiteral("Output too large, truncated"));
    QVERIFY(!model.isLoading());
    QCOMPARE(model.total(), 1);
    QVERIFY(!model.error().isEmpty());
    QVERIFY(!model.updated().isValid());
    model.begin();
    QVERIFY(model.error().isEmpty());

    // Refused (asked again too soon): the list shown stays
    fill(model);
    const QDateTime updated = model.updated();
    model.begin();
    model.fail(QStringLiteral("This command could not be completed because it has been used recently"));
    QCOMPARE(model.total(), 6);
    QCOMPARE(model.updated(), updated);
    QVERIFY(!model.error().isEmpty());
}

void TestChannelList::joined()
{
    ChannelListModel model;
    model.setJoined(QStringLiteral("#Linux"), true);
    fill(model);
    const auto joinedAt = [&](const QString &name) {
        const int row = int(names(model).indexOf(name));
        return model.index(row, 0).data(ChannelListModel::JoinedRole).toBool();
    };
    QVERIFY(joinedAt(QStringLiteral("#linux")));
    QVERIFY(!joinedAt(QStringLiteral("#python")));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    model.setJoined(QStringLiteral("#python"), true);
    QCOMPARE(changed.count(), 1);
    QVERIFY(joinedAt(QStringLiteral("#python")));
    model.setJoined(QStringLiteral("#python"), true);
    QCOMPARE(changed.count(), 1);
    model.setJoined(QStringLiteral("#PYTHON"), false);
    QCOMPARE(changed.count(), 2);
    QVERIFY(!joinedAt(QStringLiteral("#python")));
    // Not in the list: nothing to update
    model.setJoined(QStringLiteral("#elsewhere"), true);
    QCOMPARE(changed.count(), 2);
}

void TestChannelList::search()
{
    ChannelListModel model;
    fill(model);
    ChannelListFilter filter;
    filter.setChannels(&model);
    QCOMPARE(filter.count(), 6);

    // In the name or the topic, case ignored
    filter.setText(QStringLiteral("LINUX"));
    QCOMPARE(names(filter), QStringList({"#linux", "##linux", "#Bash"}));
    // Every word
    filter.setText(QStringLiteral("linux  talk"));
    QCOMPARE(names(filter), QStringList({"#linux", "#Bash"}));
    filter.setText(QStringLiteral("qt qml"));
    QCOMPARE(names(filter), QStringList({"#adirc"}));
    filter.setText(QString());
    QCOMPARE(filter.count(), 6);

    filter.setMinUsers(300);
    QCOMPARE(names(filter), QStringList({"#linux", "#python", "##linux"}));
    QCOMPARE(filter.nameAt(2), QStringLiteral("##linux"));
    QCOMPARE(filter.nameAt(7), QString());

    // New channels arrive in place
    QSignalSpy count(&filter, &ChannelListFilter::countChanged);
    model.add(QStringLiteral("#rust"), 800, QStringLiteral("Rust"));
    model.add(QStringLiteral("#tiny"), 1, QString());
    model.finish();
    QCOMPARE(names(filter), QStringList({"#linux", "#python", "#rust", "##linux"}));
    QVERIFY(count.count() > 0);
}

void TestChannelList::sort()
{
    ChannelListModel model;
    fill(model);
    ChannelListFilter filter;
    filter.setChannels(&model);

    // The most users first; as many: by name
    QCOMPARE(filter.sortKey(), ChannelListFilter::ByUsers);
    QCOMPARE(names(filter), QStringList({"#linux", "#python", "##linux", "#Bash", "#adirc", "&local"}));
    filter.setAscending(true);
    QCOMPARE(names(filter), QStringList({"&local", "#adirc", "#Bash", "##linux", "#linux", "#python"}));

    // By name, case and # ignored, "##linux" next to "#linux"
    filter.setSortKey(ChannelListFilter::ByName);
    QCOMPARE(names(filter), QStringList({"#adirc", "#Bash", "##linux", "#linux", "&local", "#python"}));
    filter.setAscending(false);
    QCOMPARE(names(filter), QStringList({"#python", "&local", "#linux", "##linux", "#Bash", "#adirc"}));
}

QTEST_GUILESS_MAIN(TestChannelList)
#include "tst_channellist.moc"
