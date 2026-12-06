// SPDX-License-Identifier: GPL-3.0-or-later
#include "secretstore.h"
#include "serversecrets.h"

#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <optional>
#include <tuple>

using namespace Qt::StringLiterals;
using Secrets = ServerSecrets::Secrets;

namespace {

// A keychain in memory: it answers later, in order, as the real ones do;
// or, held, when released
class FakeStore : public SecretStore
{
public:
    FakeStore()
        : SecretStore(u"adIRC-tests"_s)
    {
    }

    bool available = true;
    QHash<QString, QString> entries;
    QString failReads;       // reads fail so
    QString failWrites;      // writes fail so...
    int failWritesLeft = -1; // ...that many times (-1: always)
    bool hold = false;       // the operations wait for release()
    int reads = 0;
    int writes = 0;
    int removes = 0;

    bool isAvailable() const override { return available; }

    void release()
    {
        hold = false;
        const QList<std::function<void()>> held = std::exchange(m_held, {});
        for (const std::function<void()> &task : held)
            task();
    }

protected:
    void run(Operation operation, const QString &key, const QString &value, const Callback &done) override
    {
        auto task = [this, operation, key, value, done] {
            Result result;
            switch (operation) {
            case Operation::Read:
                ++reads;
                if (!failReads.isEmpty()) {
                    result.error = failReads;
                } else if (!entries.contains(key)) {
                    result.notFound = true;
                    result.error = u"not found"_s;
                } else {
                    result.ok = true;
                    result.value = entries.value(key);
                }
                break;
            case Operation::Write:
                ++writes;
                if (!failWrites.isEmpty() && failWritesLeft != 0) {
                    if (failWritesLeft > 0)
                        --failWritesLeft;
                    result.error = failWrites;
                } else {
                    entries.insert(key, value);
                    result.ok = true;
                }
                break;
            case Operation::Remove:
                ++removes;
                result.ok = entries.remove(key);
                result.notFound = !result.ok;
                if (result.notFound)
                    result.error = u"not found"_s;
                break;
            }
            done(result);
        };
        if (hold)
            m_held << task;
        else
            QTimer::singleShot(0, this, task);
    }

private:
    QList<std::function<void()>> m_held;
};

// What loaded() said
struct Loaded
{
    QList<std::tuple<QString, Secrets, QString>> calls;

    explicit Loaded(ServerSecrets &secrets)
    {
        QObject::connect(&secrets, &ServerSecrets::loaded,
                         [this](const QString &server, const Secrets &s, const QString &error) {
                             calls << std::make_tuple(server, s, error);
                         });
    }
};

Secrets sample()
{
    return {u"pass word"_s, u"sasl é 😀 \"q\""_s, {u"msg NickServ IDENTIFY tester s3cret"_s, u"mode tester +x"_s},
            u"proxy pass"_s};
}

} // namespace

class TestSecrets : public QObject
{
    Q_OBJECT

    // An operation of the real keychain, waited for
    static SecretStore::Result wait(const std::function<void(const SecretStore::Callback &)> &operation)
    {
        std::optional<SecretStore::Result> out;
        operation([&out](const SecretStore::Result &result) { out = result; });
        (void)QTest::qWaitFor([&out] { return out.has_value(); }, 10000);
        return out.value_or(SecretStore::Result{false, false, {}, u"no answer"_s});
    }

private slots:
    void encoding()
    {
        const QString text = ServerSecrets::encode(sample());
        QVERIFY(ServerSecrets::decode(text) == sample());
        // Empty fields are left out
        QCOMPARE(ServerSecrets::encode({u"p"_s, {}, {}}), uR"({"password":"p"})"_s);
        QCOMPARE(ServerSecrets::encode({{}, {}, {}, u"x"_s}), uR"({"proxyPassword":"x"})"_s);
        QVERIFY(!(Secrets{{}, {}, {}, u"x"_s}).isEmpty());
        QCOMPARE(ServerSecrets::encode({}), u"{}"_s);
        QVERIFY(ServerSecrets::decode(u"{}"_s) == Secrets());
        QVERIFY(!ServerSecrets::decode(u"not json"_s));
        QVERIFY(!ServerSecrets::decode(u"[1]"_s));
    }

    void plainTextMovesToTheKeychain()
    {
        FakeStore store;
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);
        // Left in adIRC.ini by an older adIRC: nothing to wait for
        QVERIFY(secrets.load(u"irc.example.org"_s, sample(), false));
        // In adIRC.ini until they are in the keychain
        QVERIFY(!secrets.inKeychain(u"irc.example.org"_s));
        QTRY_VERIFY(secrets.inKeychain(u"irc.example.org"_s));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(store.entries.value(u"p1/irc.example.org"_s), ServerSecrets::encode(sample()));
        QVERIFY(secrets.readError(u"irc.example.org"_s).isEmpty());
        QCOMPARE(store.pending(), 0);
    }

    void plainTextWithoutKeychain()
    {
        FakeStore store;
        store.available = false;
        ServerSecrets secrets(&store, u"p1"_s);
        QVERIFY(secrets.load(u"s"_s, sample(), false));
        Secrets other = sample();
        other.password = u"new"_s;
        secrets.update(u"s"_s, other);
        QTest::qWait(10);
        QVERIFY(!secrets.inKeychain(u"s"_s));
        QCOMPARE(store.writes + store.reads + store.removes, 0);

        // Said to be in the keychain, with none here: told, not waited for
        QVERIFY(secrets.load(u"t"_s, {}, true));
        QCOMPARE(secrets.readError(u"t"_s), u"no keychain available"_s);
        QVERIFY(!secrets.isReading(u"t"_s));
        QVERIFY(secrets.inKeychain(u"t"_s));
    }

    void refusedMoveStaysInPlainText()
    {
        FakeStore store;
        store.failWrites = u"access refused"_s;
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);
        QSignalSpy failed(&secrets, &ServerSecrets::storeFailed);
        QVERIFY(secrets.load(u"s"_s, sample(), false));
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), u"s"_s);
        QCOMPARE(failed.at(0).at(1).toString(), u"access refused"_s);
        QVERIFY(!secrets.inKeychain(u"s"_s));
        // adIRC.ini has them still: nothing to save
        QCOMPARE(changed.count(), 0);
    }

    void readFromTheKeychain()
    {
        FakeStore store;
        store.entries.insert(u"p1/s"_s, ServerSecrets::encode(sample()));
        ServerSecrets secrets(&store, u"p1"_s);
        Loaded loaded(secrets);
        QVERIFY(!secrets.load(u"s"_s, {}, true));
        QVERIFY(secrets.inKeychain(u"s"_s));
        QVERIFY(secrets.isReading(u"s"_s));
        QTRY_COMPARE(loaded.calls.size(), 1);
        QVERIFY(!secrets.isReading(u"s"_s));
        QCOMPARE(std::get<0>(loaded.calls.at(0)), u"s"_s);
        QVERIFY(std::get<1>(loaded.calls.at(0)) == sample());
        QVERIFY(std::get<2>(loaded.calls.at(0)).isEmpty());
        QVERIFY(secrets.inKeychain(u"s"_s));
        QVERIFY(secrets.readError(u"s"_s).isEmpty());

        // The server dialog saved without changing them: not written again
        secrets.update(u"s"_s, sample());
        QTest::qWait(10);
        QCOMPARE(store.writes, 0);

        // A server without secrets: nothing read, nothing awaited
        QVERIFY(secrets.load(u"t"_s, {}, false));
        QVERIFY(!secrets.inKeychain(u"t"_s));
        QVERIFY(!secrets.isReading(u"t"_s));
        QCOMPARE(store.reads, 1);
    }

    void notFoundIsReported()
    {
        // A profile copied to another computer, the entry removed by hand
        FakeStore store;
        ServerSecrets secrets(&store, u"p1"_s);
        Loaded loaded(secrets);
        QVERIFY(!secrets.load(u"s"_s, {}, true));
        QTRY_COMPARE(loaded.calls.size(), 1);
        QCOMPARE(std::get<2>(loaded.calls.at(0)), u"not found"_s);
        QVERIFY(std::get<1>(loaded.calls.at(0)) == Secrets());
        QCOMPARE(secrets.readError(u"s"_s), u"not found"_s);
        QVERIFY(!secrets.isReading(u"s"_s));
        // adIRC.ini goes on saying that they are in the keychain: they may
        // be in the one of the first computer
        QVERIFY(secrets.inKeychain(u"s"_s));

        // Unreadable entry
        store.entries.insert(u"p1/t"_s, u"garbage"_s);
        QVERIFY(!secrets.load(u"t"_s, {}, true));
        QTRY_COMPARE(loaded.calls.size(), 2);
        QCOMPARE(secrets.readError(u"t"_s), u"unreadable entry"_s);
    }

    void unreadSecretsAreNotOverwritten()
    {
        FakeStore store;
        store.failReads = u"access refused"_s;
        store.entries.insert(u"p1/s"_s, ServerSecrets::encode(sample()));
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);
        QVERIFY(!secrets.load(u"s"_s, {}, true));
        QTRY_COMPARE(secrets.readError(u"s"_s), u"access refused"_s);

        // The server dialog saved with the fields it could not fill:
        // nothing is touched
        secrets.update(u"s"_s, {});
        QTest::qWait(10);
        QCOMPARE(store.writes + store.removes, 0);
        QVERIFY(secrets.inKeychain(u"s"_s));
        QCOMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(sample()));
        QCOMPARE(changed.count(), 0);
        QCOMPARE(secrets.readError(u"s"_s), u"access refused"_s);

        // Given anew: they replace those not read
        const Secrets fresh{{}, u"new sasl"_s, {}};
        secrets.update(u"s"_s, fresh);
        QVERIFY(secrets.readError(u"s"_s).isEmpty());
        QVERIFY(secrets.inKeychain(u"s"_s));
        QTRY_COMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(fresh));
    }

    void givenWhileReading()
    {
        // The keychain waits for the user (to unlock it): meanwhile, the
        // user gives other secrets
        FakeStore store;
        store.hold = true;
        store.entries.insert(u"p1/s"_s, ServerSecrets::encode(sample()));
        ServerSecrets secrets(&store, u"p1"_s);
        Loaded loaded(secrets);
        QVERIFY(!secrets.load(u"s"_s, {}, true));
        const Secrets given{u"given"_s, {}, {}};
        QVERIFY(secrets.isReading(u"s"_s));
        secrets.update(u"s"_s, given);
        // Those given can be used at once
        QVERIFY(!secrets.isReading(u"s"_s));
        store.release();
        QCOMPARE(loaded.calls.size(), 1);
        QVERIFY(std::get<1>(loaded.calls.at(0)) == given);
        QCOMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(given));
        QVERIFY(secrets.inKeychain(u"s"_s));
    }

    void updates()
    {
        FakeStore store;
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);

        // A new server with secrets: in the keychain, which adIRC.ini says at once
        secrets.update(u"s"_s, sample());
        QVERIFY(secrets.inKeychain(u"s"_s));
        QCOMPARE(changed.count(), 1);
        QTRY_COMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(sample()));

        // Unchanged: nothing
        secrets.update(u"s"_s, sample());
        QTest::qWait(10);
        QCOMPARE(store.writes, 1);
        QCOMPARE(changed.count(), 1);

        Secrets other = sample();
        other.commands.clear();
        secrets.update(u"s"_s, other);
        QTRY_COMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(other));

        // None left: out of the keychain, and of adIRC.ini
        secrets.update(u"s"_s, {});
        QVERIFY(!secrets.inKeychain(u"s"_s));
        QTRY_VERIFY(!store.entries.contains(u"p1/s"_s));

        // A server without any
        secrets.update(u"t"_s, {});
        QVERIFY(!secrets.inKeychain(u"t"_s));
        QCOMPARE(store.pending(), 0);
    }

    void refusedUpdateStaysInPlainText()
    {
        FakeStore store;
        store.failWrites = u"access refused"_s;
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);
        QSignalSpy failed(&secrets, &ServerSecrets::storeFailed);
        secrets.update(u"s"_s, sample());
        QVERIFY(secrets.inKeychain(u"s"_s));
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!secrets.inKeychain(u"s"_s));
        // Said in the keychain, then in plain text
        QCOMPARE(changed.count(), 2);
    }

    void clearedWhileMoving()
    {
        // The secrets left in adIRC.ini are being moved when the user
        // clears them: the keychain does not keep them
        FakeStore store;
        store.hold = true;
        ServerSecrets secrets(&store, u"p1"_s);
        QVERIFY(secrets.load(u"s"_s, sample(), false));
        secrets.update(u"s"_s, {});
        store.release();
        QVERIFY(!store.entries.contains(u"p1/s"_s));
        QVERIFY(!secrets.inKeychain(u"s"_s));
    }

    void lastWriteWins()
    {
        FakeStore store;
        store.hold = true;
        store.failWrites = u"busy"_s;
        store.failWritesLeft = 1;
        ServerSecrets secrets(&store, u"p1"_s);
        QSignalSpy failed(&secrets, &ServerSecrets::storeFailed);
        const Secrets first{u"one"_s, {}, {}};
        const Secrets second{u"two"_s, {}, {}};
        secrets.update(u"s"_s, first);
        secrets.update(u"s"_s, second);
        store.release();
        // The first one failed, but it was outdated
        QCOMPARE(failed.count(), 0);
        QVERIFY(secrets.inKeychain(u"s"_s));
        QCOMPARE(store.entries.value(u"p1/s"_s), ServerSecrets::encode(second));
    }

    void removeAndForget()
    {
        FakeStore store;
        store.entries.insert(u"p1/s"_s, ServerSecrets::encode(sample()));
        store.entries.insert(u"p1/t"_s, ServerSecrets::encode(sample()));
        ServerSecrets secrets(&store, u"p1"_s);
        Loaded loaded(secrets);

        // Removed before the keychain answers
        store.hold = true;
        QVERIFY(!secrets.load(u"s"_s, {}, true));
        secrets.remove(u"s"_s);
        store.release();
        QVERIFY(!store.entries.contains(u"p1/s"_s));
        QCOMPARE(loaded.calls.size(), 0);
        QVERIFY(!secrets.inKeychain(u"s"_s));

        // Not readable, and given up
        store.failReads = u"access refused"_s;
        QVERIFY(!secrets.load(u"t"_s, {}, true));
        QTRY_COMPARE(loaded.calls.size(), 1);
        QSignalSpy changed(&secrets, &ServerSecrets::changed);
        secrets.forget(u"t"_s);
        QCOMPARE(changed.count(), 1);
        QVERIFY(!secrets.inKeychain(u"t"_s));
        QVERIFY(secrets.readError(u"t"_s).isEmpty());
        QTRY_VERIFY(!store.entries.contains(u"p1/t"_s));
    }

    void profilesKeepApart()
    {
        FakeStore store;
        ServerSecrets a(&store, u"aaaa1111"_s);
        ServerSecrets b(&store, u"bbbb2222"_s);
        QCOMPARE(a.keyOf(u"irc.libera.chat"_s), u"aaaa1111/irc.libera.chat"_s);
        a.update(u"irc.libera.chat"_s, sample());
        b.update(u"irc.libera.chat"_s, {u"other"_s, {}, {}});
        QTRY_COMPARE(store.entries.size(), 2);
        b.remove(u"irc.libera.chat"_s);
        QTRY_COMPARE(store.entries.size(), 1);
        QCOMPARE(store.entries.value(u"aaaa1111/irc.libera.chat"_s), ServerSecrets::encode(sample()));
    }

    // The system's keychain itself, with an entry of its own
    void realKeychain()
    {
#ifndef Q_OS_WIN
        QSKIP("Windows only: elsewhere the keychain may ask the user");
#else
        if (qEnvironmentVariableIsSet("CI"))
            QSKIP("Not on CI machines");
        SecretStore store(u"adIRC-tests"_s);
        QVERIFY(store.isAvailable());
        const QString key = u"tst_secrets"_s;
        const QString value = ServerSecrets::encode(sample());

        // Left by a run cut short
        wait([&](const SecretStore::Callback &done) { store.remove(key, done); });
        const SecretStore::Result written = wait([&](const SecretStore::Callback &done) { store.write(key, value, done); });
        QVERIFY2(written.ok, qPrintable(written.error));
        const SecretStore::Result read = wait([&](const SecretStore::Callback &done) { store.read(key, done); });
        QVERIFY2(read.ok, qPrintable(read.error));
        QCOMPARE(read.value, value);
        const SecretStore::Result removed = wait([&](const SecretStore::Callback &done) { store.remove(key, done); });
        QVERIFY2(removed.ok, qPrintable(removed.error));
        const SecretStore::Result gone = wait([&](const SecretStore::Callback &done) { store.read(key, done); });
        QVERIFY(!gone.ok);
        QVERIFY(gone.notFound);
        QCOMPARE(gone.error, u"not found"_s);
        QCOMPARE(store.pending(), 0);
#endif
    }
};

QTEST_GUILESS_MAIN(TestSecrets)
#include "tst_secrets.moc"
