// SPDX-License-Identifier: GPL-3.0-or-later
#include "singleinstance.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <atomic>

namespace {

// adIRC started a second time, with the profile: its claim runs in a thread
// while this one, the first adIRC, answers if `answer`
SingleInstance::Claim secondStart(const QString &profile, int timeoutMs, bool answer, const QString &link = QString())
{
    SingleInstance::Claim claim = SingleInstance::Claim::Primary;
    std::atomic_bool done = false;
    QThread *thread = QThread::create([&] {
        SingleInstance second(profile);
        claim = second.claim(timeoutMs, link);
        done = true;
    });
    thread->start();
    if (answer) {
        const QDeadlineTimer deadline(timeoutMs + 5000);
        while (!done && !deadline.hasExpired())
            QTest::qWait(10);
    }
    thread->wait();
    delete thread;
    return claim;
}

} // namespace

class TestSingleInstance : public QObject
{
    Q_OBJECT

private slots:
    void serverName();
    void secondStartShowsTheFirst();
    void secondStartGivesItsLink();
    void firstDoesNotAnswer();
    void afterTheFirstQuits();
    void lockLeftByACrash();
    void otherProfile();
};

void TestSingleInstance::serverName()
{
    QTemporaryDir profile;
    QVERIFY(profile.isValid());
    const QString name = SingleInstance::serverName(profile.path());
    QVERIFY(name.startsWith(QLatin1String("adIRC-")));
    // However the folder is written
    QCOMPARE(SingleInstance::serverName(profile.path() + QLatin1Char('/')), name);
    QCOMPARE(SingleInstance::serverName(profile.path() + QLatin1String("/./")), name);
    QCOMPARE(SingleInstance::serverName(QDir::toNativeSeparators(profile.path())), name);
#ifdef Q_OS_WIN
    QCOMPARE(SingleInstance::serverName(profile.path().toUpper()), name);
#endif
    QTemporaryDir other;
    QVERIFY(SingleInstance::serverName(other.path()) != name);
}

void TestSingleInstance::secondStartShowsTheFirst()
{
    QTemporaryDir profile;
    SingleInstance first(profile.path());
    QCOMPARE(first.claim(1000), SingleInstance::Claim::Primary);
    QSignalSpy shown(&first, &SingleInstance::showRequested);

    QCOMPARE(secondStart(profile.path(), 5000, true), SingleInstance::Claim::Shown);
    QCOMPARE(shown.count(), 1);
    // And again
    QCOMPARE(secondStart(profile.path(), 5000, true), SingleInstance::Claim::Shown);
    QCOMPARE(shown.count(), 2);
}

void TestSingleInstance::secondStartGivesItsLink()
{
    QTemporaryDir profile;
    SingleInstance first(profile.path());
    QCOMPARE(first.claim(1000), SingleInstance::Claim::Primary);
    QSignalSpy shown(&first, &SingleInstance::showRequested);
    QSignalSpy link(&first, &SingleInstance::linkRequested);

    // Any character, a line break too, goes through on one line
    const QString url = QString::fromUtf8("irc://irc.example.org/%23café?key=a b\nc");
    QCOMPARE(secondStart(profile.path(), 5000, true, url), SingleInstance::Claim::Shown);
    QCOMPARE(shown.count(), 1);
    QCOMPARE(link.count(), 1);
    QCOMPARE(link.at(0).at(0).toString(), url);
}

void TestSingleInstance::firstDoesNotAnswer()
{
    // The first one hangs: the second one gives up rather than start
    QTemporaryDir profile;
    SingleInstance first(profile.path());
    QCOMPARE(first.claim(1000), SingleInstance::Claim::Primary);

    QElapsedTimer elapsed;
    elapsed.start();
    QCOMPARE(secondStart(profile.path(), 1500, false), SingleInstance::Claim::NoAnswer);
    QVERIFY(elapsed.elapsed() >= 1400);
    QVERIFY(elapsed.elapsed() < 5000);
}

void TestSingleInstance::afterTheFirstQuits()
{
    QTemporaryDir profile;
    {
        SingleInstance first(profile.path());
        QCOMPARE(first.claim(1000), SingleInstance::Claim::Primary);
    }
    SingleInstance again(profile.path());
    QCOMPARE(again.claim(1000), SingleInstance::Claim::Primary);
    QSignalSpy shown(&again, &SingleInstance::showRequested);
    QCOMPARE(secondStart(profile.path(), 5000, true), SingleInstance::Claim::Shown);
    QCOMPARE(shown.count(), 1);
}

void TestSingleInstance::lockLeftByACrash()
{
    // The lock of a process that is gone does not keep adIRC from starting
    QTemporaryDir profile;
    QFile lock(QDir(profile.path()).filePath(QStringLiteral("adIRC.lock")));
    QVERIFY(lock.open(QIODevice::WriteOnly));
    lock.write("2147483640\nadIRC\n\n");
    lock.close();

    SingleInstance instance(profile.path());
    QCOMPARE(instance.claim(2000), SingleInstance::Claim::Primary);
}

void TestSingleInstance::otherProfile()
{
    QTemporaryDir one;
    QTemporaryDir two;
    SingleInstance first(one.path());
    SingleInstance second(two.path());
    QCOMPARE(first.claim(1000), SingleInstance::Claim::Primary);
    QCOMPARE(second.claim(1000), SingleInstance::Claim::Primary);
}

QTEST_GUILESS_MAIN(TestSingleInstance)
#include "tst_singleinstance.moc"
