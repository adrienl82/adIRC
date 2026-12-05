// SPDX-License-Identifier: GPL-3.0-or-later
#include "logstore.h"

#include <QSqlDatabase>
#include <QTemporaryDir>
#include <QTest>

namespace {

const QString kNetwork = QStringLiteral("irc.example.org");

LogEntry entry(const QString &buffer, const QString &sender, const QString &text, bool searchable = true)
{
    static QDateTime clock = QDateTime::currentDateTime().addDays(-1);
    clock = clock.addSecs(1);
    LogEntry e;
    e.network = kNetwork;
    e.buffer = buffer;
    e.sender = sender;
    e.text = text;
    e.time = clock;
    e.searchable = searchable;
    return e;
}

QStringList texts(const QList<LogEntry> &entries)
{
    QStringList out;
    for (const LogEntry &e : entries)
        out << e.text;
    return out;
}

QStringList senders(const QList<LogHit> &hits)
{
    QStringList out;
    for (const LogHit &h : hits)
        out << h.entry.sender;
    return out;
}

QString marked(const QString &text)
{
    QString out = text;
    out.replace(QChar(LogStore::MatchStart), u'[');
    out.replace(QChar(LogStore::MatchEnd), u']');
    return out;
}

LogSearchQuery query(const QString &text, const QString &buffer = {})
{
    LogSearchQuery q;
    q.text = text;
    q.buffer = buffer;
    return q;
}

} // namespace

class TestLogStore : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_dbCount = 0;

    QString newPath() { return m_dir.filePath(QStringLiteral("log%1.sqlite").arg(++m_dbCount)); }

    // A store with the same conversation, full-text or LIKE based
    void fill(LogStore &store)
    {
        QVERIFY(store.append({
            entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("Je suis au café ce matin")),
            entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("Le développement avance bien")),
            entry(QStringLiteral("#chan"), QStringLiteral("erin"), QStringLiteral("\x03" "04colored\x03 text here")),
            entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("hidden secret"), false),
            entry(QStringLiteral("#chan"), QStringLiteral("carol"), QStringLiteral("a quick brown fox")),
            entry(QStringLiteral("#chan"), QStringLiteral("dave"), QStringLiteral("100% sure about a_b")),
            entry(QStringLiteral("#other"), QStringLiteral("dave"), QStringLiteral("café au lait, 1000 things, axb")),
        }));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QVERIFY2(QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE")), "Qt SQLite driver missing");
    }

    void recent()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        QList<LogEntry> batch;
        for (int i = 1; i <= 5; ++i)
            batch << entry(QStringLiteral("#Chan"), QStringLiteral("alice"), QString::number(i));
        batch << entry(QStringLiteral("#other"), QStringLiteral("bob"), QStringLiteral("elsewhere"));
        batch << entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("\x02" "bold\x02 move"));
        QVERIFY(store.append(batch));

        // Oldest first, buffer names are case-insensitive
        const QList<LogEntry> last = store.recent(kNetwork, QStringLiteral("#CHAN"), 3);
        QCOMPARE(texts(last), (QStringList{QStringLiteral("4"), QStringLiteral("5"), QStringLiteral("\x02" "bold\x02 move")}));
        QCOMPARE(last.first().buffer, QStringLiteral("#Chan"));
        QCOMPARE(last.first().sender, QStringLiteral("alice"));
        QCOMPARE(last.first().network, kNetwork);
        QVERIFY(last.first().id > 0);
        QVERIFY(last.at(0).time < last.at(1).time);

        QCOMPARE(store.recent(kNetwork, QStringLiteral("#chan"), 100).size(), 6);
        QVERIFY(store.recent(QStringLiteral("other.net"), QStringLiteral("#chan"), 100).isEmpty());
    }

    void fullTextSearch()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        if (!store.hasFullTextSearch())
            QSKIP("SQLite was built without FTS5");
        fill(store);

        // Accents are ignored, most recent first, matches are marked
        QList<LogHit> hits = store.search(query(QStringLiteral("cafe")));
        QCOMPARE(senders(hits), (QStringList{QStringLiteral("dave"), QStringLiteral("alice")}));
        QCOMPARE(marked(hits.last().marked), QStringLiteral("Je suis au [café] ce matin"));

        // Search as you type: the last word is a prefix
        hits = store.search(query(QStringLiteral("dévelo")));
        QCOMPARE(senders(hits), QStringList{QStringLiteral("bob")});
        QCOMPARE(marked(hits.first().marked), QStringLiteral("Le [développement] avance bien"));

        // Formatting codes are not indexed but kept for display
        hits = store.search(query(QStringLiteral("colored")));
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().entry.text, QStringLiteral("\x03" "04colored\x03 text here"));
        QCOMPARE(marked(hits.first().marked), QStringLiteral("[colored] text here"));

        QVERIFY(store.search(query(QStringLiteral("secret"))).isEmpty());

        // Scope
        QCOMPARE(senders(store.search(query(QStringLiteral("cafe"), QStringLiteral("#CHAN")))),
                 QStringList{QStringLiteral("alice")});
        LogSearchQuery elsewhere = query(QStringLiteral("cafe"));
        elsewhere.network = QStringLiteral("other.net");
        QVERIFY(store.search(elsewhere).isEmpty());

        // from:nick, alone or with words
        QCOMPARE(senders(store.search(query(QStringLiteral("from:ERIN")))), QStringList{QStringLiteral("erin")});
        QCOMPARE(store.search(query(QStringLiteral("from:bob avance"))).size(), 1);
        QVERIFY(store.search(query(QStringLiteral("from:alice avance"))).isEmpty());

        // Phrases
        QCOMPARE(store.search(query(QStringLiteral("\"quick brown\""))).size(), 1);
        QVERIFY(store.search(query(QStringLiteral("\"brown quick\""))).isEmpty());

        // Several words: all of them, in any order
        QCOMPARE(store.search(query(QStringLiteral("fox quick"))).size(), 1);
        QVERIFY(store.search(query(QStringLiteral("fox matin"))).isEmpty());

        // Limit
        LogSearchQuery one = query(QStringLiteral("cafe"));
        one.limit = 1;
        QCOMPARE(senders(store.search(one)), QStringList{QStringLiteral("dave")});

        // Nothing to search, or FTS5 syntax that must not leak through
        QVERIFY(store.search(query(QString())).isEmpty());
        QVERIFY(store.search(query(QStringLiteral("   "))).isEmpty());
        QVERIFY(store.search(query(QStringLiteral("?! ..."))).isEmpty());
        QCOMPARE(store.search(query(QStringLiteral("brown (fox"))).size(), 1);
        QVERIFY(store.search(query(QStringLiteral("fox AND NOT \"unbalanced"))).isEmpty());
        QCOMPARE(store.search(query(QStringLiteral("quick*"))).size(), 1);
    }

    void likeFallback()
    {
        LogStore store;
        QVERIFY2(store.open(newPath(), false), qPrintable(store.lastError()));
        QVERIFY(!store.hasFullTextSearch());
        fill(store);

        QList<LogHit> hits = store.search(query(QStringLiteral("Matin")));
        QCOMPARE(senders(hits), QStringList{QStringLiteral("alice")});
        QCOMPARE(marked(hits.first().marked), QStringLiteral("Je suis au café ce [matin]"));

        // LIKE wildcards are literal characters
        QCOMPARE(senders(store.search(query(QStringLiteral("100%")))), QStringList{QStringLiteral("dave")});
        QCOMPARE(store.search(query(QStringLiteral("a_b"))).size(), 1);

        QVERIFY(store.search(query(QStringLiteral("secret"))).isEmpty());
        QCOMPARE(marked(store.search(query(QStringLiteral("colored"))).first().marked),
                 QStringLiteral("[colored] text here"));
        QCOMPARE(senders(store.search(query(QStringLiteral("from:Carol")))), QStringList{QStringLiteral("carol")});
        QCOMPARE(store.search(query(QStringLiteral("cafe"))).size(), 0); // no accent folding without FTS5
        QCOMPARE(store.search(query(QStringLiteral("café"), QStringLiteral("#other"))).size(), 1);
    }

    void around()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        for (int i = 1; i <= 10; ++i) {
            QVERIFY(store.append({entry(QStringLiteral("#chan"), QStringLiteral("alice"), QString::number(i)),
                                  entry(QStringLiteral("#other"), QStringLiteral("bob"), QStringLiteral("noise"))}));
        }
        const QList<LogEntry> all = store.recent(kNetwork, QStringLiteral("#chan"), 100);
        QCOMPARE(all.size(), 10);

        QCOMPARE(texts(store.around(all.at(4).id, 2, 2)),
                 (QStringList{QStringLiteral("3"), QStringLiteral("4"), QStringLiteral("5"), QStringLiteral("6"),
                              QStringLiteral("7")}));
        QCOMPARE(texts(store.around(all.at(0).id, 3, 1)), (QStringList{QStringLiteral("1"), QStringLiteral("2")}));
        QCOMPARE(texts(store.around(all.at(9).id, 1, 5)), (QStringList{QStringLiteral("9"), QStringLiteral("10")}));
        QVERIFY(store.around(123456, 5, 5).isEmpty());
    }

    // Lines written while full-text search was unavailable are indexed on the next open
    void rebuildIndex()
    {
        const QString path = newPath();
        {
            LogStore store;
            QVERIFY(store.open(path));
            if (!store.hasFullTextSearch())
                QSKIP("SQLite was built without FTS5");
            QVERIFY(store.append({entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("first words"))}));
        }
        {
            LogStore store;
            QVERIFY(store.open(path, false));
            QVERIFY(store.append({entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("second words")),
                                  entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("private words"), false)}));
        }
        LogStore store;
        QVERIFY(store.open(path));
        QVERIFY(store.hasFullTextSearch());
        QCOMPARE(senders(store.search(query(QStringLiteral("words")))),
                 (QStringList{QStringLiteral("bob"), QStringLiteral("alice")}));
        QCOMPARE(store.search(query(QStringLiteral("second"))).size(), 1);
        QVERIFY(store.search(query(QStringLiteral("private"))).isEmpty());
    }

    void reopenKeepsData()
    {
        const QString path = newPath();
        {
            LogStore a;
            QVERIFY(a.open(path));
            LogStore b; // two connections at once
            QVERIFY(b.open(path));
            QVERIFY(a.append({entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("hello"))}));
            QCOMPARE(b.recent(kNetwork, QStringLiteral("#chan"), 10).size(), 1);
        }
        LogStore store;
        QVERIFY(store.open(path));
        QCOMPARE(texts(store.recent(kNetwork, QStringLiteral("#chan"), 10)), QStringList{QStringLiteral("hello")});
        store.close();
        QVERIFY(!store.isOpen());
        QVERIFY(store.recent(kNetwork, QStringLiteral("#chan"), 10).isEmpty());
        QVERIFY(!store.append({entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("closed"))}));
    }
};

QTEST_GUILESS_MAIN(TestLogStore)
#include "tst_logstore.moc"
