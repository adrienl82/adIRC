// SPDX-License-Identifier: GPL-3.0-or-later
// Away from the computer: when the user leaves and comes back (from the time
// without input), what they missed meanwhile, and the settings of it
#include "autoaway.h"
#include "away.h"
#include "idlemonitor.h"
#include "messagemodel.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using Away::Presence;
using Away::Recap;

namespace {

MessageLine said(const QDateTime &time, bool mention = false)
{
    MessageLine line;
    line.time = time;
    line.kind = MessageModel::Message;
    line.sender = u"alice"_s;
    line.text = u"hello"_s;
    line.highlight = mention;
    return line;
}

constexpr qint64 minute = 60 * 1000;

} // namespace

class TestAway : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { IdleMonitor::setSource({}); }

    // Away after `after` without input, back at the first one
    void presence()
    {
        Presence p;
        p.setAfter(10 * minute);
        QCOMPARE(p.update(0, 1000), Presence::None);
        QCOMPARE(p.update(10 * minute - 1, 10 * minute + 999), Presence::None);
        QVERIFY(!p.isAway());
        QCOMPARE(p.update(10 * minute, 10 * minute + 1000), Presence::Left);
        QVERIFY(p.isAway());
        QCOMPARE(p.leftAt(), 1000);
        // Still nobody, measures a little off included
        QCOMPARE(p.update(11 * minute, 11 * minute + 1000), Presence::None);
        QCOMPARE(p.update(11 * minute - 20, 11 * minute + 1000), Presence::None);
        QVERIFY(p.isAway());
        // An input: back
        QCOMPARE(p.update(200, 12 * minute), Presence::Back);
        QVERIFY(!p.isAway());
        QCOMPARE(p.update(300, 12 * minute + 100), Presence::None);
        QCOMPARE(p.update(-5, 12 * minute + 200), Presence::None);
        // Sooner
        p.setAfter(minute);
        QCOMPARE(p.update(minute, 20 * minute), Presence::Left);
        QCOMPARE(p.leftAt(), 19 * minute);
        QCOMPARE(p.update(0, 20 * minute + 100), Presence::Back);
    }

    // The conversations where something was said, the most pressing first
    void recap()
    {
        Recap r;
        const QDateTime since(QDate(2026, 12, 7), QTime(14, 0));
        r.add(u"net"_s, u"Net"_s, u"#a"_s, false, false, since.addSecs(10));
        QVERIFY(r.isEmpty()); // not started
        QVERIFY(!r.isRunning());

        r.start(since);
        QVERIFY(r.isRunning());
        QCOMPARE(r.since(), since);
        r.add(u"net"_s, u"Net"_s, u"#busy"_s, false, false, since.addSecs(60));
        r.add(u"net"_s, u"Net"_s, u"#busy"_s, false, false, since.addSecs(70));
        r.add(u"net"_s, u"Net"_s, u"#busy"_s, false, false, since.addSecs(80));
        r.add(u"net"_s, u"Net"_s, u"bob"_s, true, false, since.addSecs(90));
        r.add(u"net"_s, u"Net"_s, u"#quiet"_s, false, false, since.addSecs(100));
        r.add(u"net"_s, u"Net"_s, u"#mention"_s, false, true, since.addSecs(110));
        r.add(u"net"_s, u"Net"_s, u"#MENTION"_s, false, false, since.addSecs(120));
        r.add(u"other"_s, u"Other"_s, u"#busy"_s, false, false, since.addSecs(130));
        // Played back by the server, from before the user left: not counted
        r.add(u"net"_s, u"Net"_s, u"#old"_s, false, true, since.addSecs(-30));

        const QList<Away::Entry> e = r.entries();
        QCOMPARE(e.size(), 5);
        QCOMPARE(e.at(0).conversation, u"#mention"_s);
        QCOMPARE(e.at(0).mentions, 1);
        QCOMPARE(e.at(0).messages, 2);
        QCOMPARE(e.at(0).last, since.addSecs(120));
        QCOMPARE(e.at(1).conversation, u"bob"_s);
        QVERIFY(e.at(1).privateConversation);
        QCOMPARE(e.at(2).conversation, u"#busy"_s);
        QCOMPARE(e.at(2).network, u"net"_s);
        QCOMPARE(e.at(2).messages, 3);
        // As many messages: the latest first
        QCOMPARE(e.at(3).conversation, u"#busy"_s);
        QCOMPARE(e.at(3).network, u"other"_s);
        QCOMPARE(e.at(3).networkName, u"Other"_s);
        QCOMPARE(e.at(4).conversation, u"#quiet"_s);

        r.clear();
        QVERIFY(r.isEmpty());
        QVERIFY(!r.isRunning());
    }

    // The time without input: from the tests' source when there is one
    void monitor()
    {
        qint64 idle = 4200;
        IdleMonitor::setSource([&idle] { return idle; });
        IdleMonitor monitor;
        QSignalSpy measured(&monitor, &IdleMonitor::measured);
        QVERIFY(!monitor.isStarted());
        monitor.start(20);
        QVERIFY(monitor.isStarted());
        QTRY_VERIFY(!measured.isEmpty());
        QCOMPARE(measured.constLast().at(0).toLongLong(), 4200);
        idle = -3;
        measured.clear();
        QTRY_VERIFY(!measured.isEmpty());
        QCOMPARE(measured.constLast().at(0).toLongLong(), 0);
        monitor.stop();
        QVERIFY(!monitor.isStarted());

        // The real one: some time, whatever it is
        IdleMonitor::setSource({});
        IdleMonitor real;
        QSignalSpy realMeasured(&real, &IdleMonitor::measured);
        real.start(20);
        QTRY_VERIFY(!realMeasured.isEmpty());
        QVERIFY(realMeasured.constFirst().at(0).toLongLong() >= 0);
    }

    // The settings, kept in adIRC.ini
    void settings()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(u"adIRC.ini"_s);
        {
            AutoAway away(file);
            QVERIFY(away.isEnabled());
            QCOMPARE(away.minutes(), 10);
            QVERIFY(away.message().isEmpty());
            QCOMPARE(away.awayMessage(), away.defaultMessage());
            QVERIFY(away.isRecapEnabled());
            QSignalSpy changed(&away, &AutoAway::settingsChanged);
            away.setEnabled(false);
            away.setMinutes(0);
            QCOMPARE(away.minutes(), AutoAway::MinMinutes);
            away.setMinutes(5000);
            QCOMPARE(away.minutes(), AutoAway::MaxMinutes);
            away.setMinutes(25);
            away.setMessage(u"  out for lunch "_s);
            QCOMPARE(away.message(), u"out for lunch"_s);
            QCOMPARE(away.awayMessage(), u"out for lunch"_s);
            away.setRecapEnabled(false);
            QCOMPARE(changed.size(), 6);
            away.setMinutes(25);
            QCOMPARE(changed.size(), 6);
        }
        const QSettings ini(file, QSettings::IniFormat);
        QCOMPARE(ini.value(u"away/auto"_s).toBool(), false);
        QCOMPARE(ini.value(u"away/minutes"_s).toInt(), 25);
        QCOMPARE(ini.value(u"away/message"_s).toString(), u"out for lunch"_s);
        QCOMPARE(ini.value(u"away/recap"_s).toBool(), false);
        AutoAway again(file);
        QVERIFY(!again.isEnabled());
        QCOMPARE(again.minutes(), 25);
        QCOMPARE(again.message(), u"out for lunch"_s);
        QVERIFY(!again.isRecapEnabled());
    }

    // Away after `minutes`, back at the first input: what was said meanwhile,
    // and just before the user was found away
    void leaveAndComeBack()
    {
        QTemporaryDir dir;
        qint64 idle = 0;
        IdleMonitor::setSource([&idle] { return idle; });
        AutoAway away(dir.filePath(u"adIRC.ini"_s));
        away.setMinutes(10);
        QSignalSpy awayChanged(&away, &AutoAway::awayChanged);
        QSignalSpy recapReady(&away, &AutoAway::recapReady);

        // Nothing counted before the interface starts it
        away.noteMessage(u"net"_s, u"Net"_s, u"#adirc"_s, false, said(QDateTime::currentDateTime()));
        away.start();
        QVERIFY(away.monitor()->isStarted());

        const QDateTime now = QDateTime::currentDateTime();
        // Said before the user's last input (10 min ago): not theirs to
        // catch up on
        away.noteMessage(u"net"_s, u"Net"_s, u"#adirc"_s, false, said(now.addSecs(-630)));
        // After it, before they are found away: counted
        away.noteMessage(u"net"_s, u"Net"_s, u"#adirc"_s, false, said(now.addSecs(-2 * 60), true));
        away.measured(9 * minute);
        QVERIFY(!away.isAway());
        away.measured(10 * minute);
        QVERIFY(away.isAway());
        QCOMPARE(awayChanged.size(), 1);
        away.noteMessage(u"net"_s, u"Net"_s, u"bob"_s, true, said(now));
        away.noteMessage(u"net"_s, u"Net"_s, u"#adirc"_s, false, said(now));
        away.measured(11 * minute);
        QVERIFY(away.isAway());

        away.measured(0);
        QVERIFY(!away.isAway());
        QCOMPARE(awayChanged.size(), 2);
        QCOMPARE(recapReady.size(), 1);
        const QVariantList recap = away.recap();
        QCOMPARE(recap.size(), 2);
        const QVariantMap first = recap.at(0).toMap();
        QCOMPARE(first.value(u"conversation"_s).toString(), u"#adirc"_s);
        QCOMPARE(first.value(u"mentions"_s).toInt(), 1);
        QCOMPARE(first.value(u"messages"_s).toInt(), 2);
        QCOMPARE(first.value(u"network"_s).toString(), u"net"_s);
        QCOMPARE(first.value(u"networkName"_s).toString(), u"Net"_s);
        const QVariantMap second = recap.at(1).toMap();
        QCOMPARE(second.value(u"conversation"_s).toString(), u"bob"_s);
        QVERIFY(second.value(u"private"_s).toBool());
        // From the last input
        QVERIFY(qAbs(away.recapSince().msecsTo(now.addSecs(-600))) < 5000);
        QVERIFY(away.recapUntil() >= now);

        // Back and away again with nothing said: no recap to show
        away.dismissRecap();
        QVERIFY(away.recap().isEmpty());
        away.measured(10 * minute);
        QVERIFY(away.isAway());
        away.measured(0);
        QCOMPARE(recapReady.size(), 1);
        QVERIFY(away.recap().isEmpty());

        // Without the recap: away all the same, nothing shown
        away.setRecapEnabled(false);
        QVERIFY(away.monitor()->isStarted());
        away.measured(10 * minute);
        away.noteMessage(u"net"_s, u"Net"_s, u"#adirc"_s, false, said(QDateTime::currentDateTime()));
        away.measured(0);
        QCOMPARE(awayChanged.size(), 6);
        QCOMPARE(recapReady.size(), 1);
        // Neither the servers told nor a recap: nothing measured
        away.setEnabled(false);
        QVERIFY(!away.monitor()->isStarted());
        away.setRecapEnabled(true);
        QVERIFY(away.monitor()->isStarted());
    }
};

QTEST_GUILESS_MAIN(TestAway)
#include "tst_away.moc"
