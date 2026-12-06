// SPDX-License-Identifier: GPL-3.0-or-later
#include "logstore.h"

#include <QSqlDatabase>
#include <QSqlQuery>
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

    // Imported history is written after newer lines: everything follows the time
    void orderedByTime()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        const QDateTime base = QDateTime::currentDateTime().addDays(-10);
        const auto at = [&](int seconds, const QString &text, int origin) {
            LogEntry e = entry(QStringLiteral("#chan"), QStringLiteral("alice"), text);
            e.time = base.addSecs(seconds);
            e.origin = origin;
            return e;
        };
        QVERIFY(store.append({at(100, QStringLiteral("live one"), LogOrigin::Live),
                              at(101, QStringLiteral("live two"), LogOrigin::Live)}));
        QVERIFY(store.append({at(1, QStringLiteral("old one"), LogOrigin::HexChat),
                              at(2, QStringLiteral("old two"), LogOrigin::HexChat),
                              at(2, QStringLiteral("old three"), LogOrigin::HexChat)},
                             {{QStringLiteral("import:test"), QStringLiteral("42")}}));
        QCOMPARE(store.metaValue(QStringLiteral("import:test")), QStringLiteral("42"));

        const QList<LogEntry> all = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(texts(all), (QStringList{QStringLiteral("old one"), QStringLiteral("old two"),
                                          QStringLiteral("old three"), QStringLiteral("live one"),
                                          QStringLiteral("live two")}));
        QCOMPARE(texts(store.recent(kNetwork, QStringLiteral("#chan"), 2)),
                 (QStringList{QStringLiteral("live one"), QStringLiteral("live two")}));
        QCOMPARE(texts(store.around(all.at(2).id, 2, 1)),
                 (QStringList{QStringLiteral("old one"), QStringLiteral("old two"), QStringLiteral("old three"),
                              QStringLiteral("live one")}));

        QCOMPARE(store.firstTime(kNetwork, QStringLiteral("#CHAN"), LogOrigin::Live), base.addSecs(100));
        QCOMPARE(store.firstTime(kNetwork, QStringLiteral("#chan"), LogOrigin::HexChat), base.addSecs(1));
        QVERIFY(!store.firstTime(kNetwork, QStringLiteral("#other"), LogOrigin::Live).isValid());
        QCOMPARE(store.count(LogOrigin::HexChat), qint64(3));

        // The newest matches first, whatever the order they were written in
        const auto searchTexts = [&](const QString &text) {
            QStringList out;
            for (const LogHit &h : store.search(query(text)))
                out << h.entry.text;
            return out;
        };
        QStringList expected{QStringLiteral("live two"), QStringLiteral("live one"), QStringLiteral("old three"),
                             QStringLiteral("old two"), QStringLiteral("old one")};
        if (store.hasFullTextSearch())
            QCOMPARE(searchTexts(QStringLiteral("o")).size(), 0); // one letter: no prefix search
        QCOMPARE(searchTexts(QStringLiteral("from:alice")), expected);
        if (store.hasFullTextSearch()) {
            QCOMPARE(searchTexts(QStringLiteral("on")), (QStringList{QStringLiteral("live one"), QStringLiteral("old one")}));
            LogSearchQuery limited = query(QStringLiteral("old"));
            limited.limit = 2;
            QStringList newest;
            for (const LogHit &h : store.search(limited))
                newest << h.entry.text;
            QCOMPARE(newest, (QStringList{QStringLiteral("old three"), QStringLiteral("old two")}));
        }

        // An import can be taken back out
        QCOMPARE(store.removeOrigin(LogOrigin::HexChat, QStringLiteral("import:")), qint64(3));
        QVERIFY(store.metaValue(QStringLiteral("import:test")).isEmpty());
        QCOMPARE(texts(store.recent(kNetwork, QStringLiteral("#chan"), 10)),
                 (QStringList{QStringLiteral("live one"), QStringLiteral("live two")}));
        if (store.hasFullTextSearch())
            QCOMPARE(searchTexts(QStringLiteral("old")), QStringList());
        QCOMPARE(searchTexts(QStringLiteral("live")), (QStringList{QStringLiteral("live two"), QStringLiteral("live one")}));
    }

    // The newest line logged on a network: what was said after it was missed
    void lastSeen()
    {
        const QString path = newPath();
        const QDateTime base = QDateTime::currentDateTime().addDays(-3);
        const auto at = [&](const QString &network, int seconds, int origin = LogOrigin::Live) {
            LogEntry e = entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("hi"));
            e.network = network;
            e.time = base.addSecs(seconds);
            e.origin = origin;
            return e;
        };
        const QString other = QStringLiteral("other.net");
        {
            LogStore store;
            QVERIFY2(store.open(path), qPrintable(store.lastError()));
            QVERIFY(!store.lastSeen(kNetwork).isValid());
            QVERIFY2(store.append({at(kNetwork, 10), at(kNetwork, 30), at(other, 50)}), qPrintable(store.lastError()));
            QCOMPARE(store.lastSeen(kNetwork), base.addSecs(30));
            QCOMPARE(store.lastSeen(other), base.addSecs(50));
            // Older lines (history put in its place) and imports do not take it back
            QVERIFY(store.append({at(kNetwork, 20), at(kNetwork, 40, LogOrigin::HexChat)}));
            QCOMPARE(store.lastSeen(kNetwork), base.addSecs(30));
            QVERIFY(store.append({at(kNetwork, 60)}));
            QCOMPARE(store.lastSeen(kNetwork), base.addSecs(60));
        }
        {
            // Kept with the logs
            LogStore store;
            QVERIFY(store.open(path));
            QCOMPARE(store.lastSeen(kNetwork), base.addSecs(60));
            QVERIFY(!store.lastSeen(QStringLiteral("new.net")).isValid());
        }
        {
            // Logs written before adIRC kept it
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("raw"));
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QVERIFY(QSqlQuery(db).exec(QStringLiteral("DELETE FROM meta WHERE key LIKE 'seen:%'")));
            db.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("raw"));
        LogStore store;
        QVERIFY(store.open(path));
        QVERIFY(store.metaValue(QStringLiteral("seen:") + kNetwork).isEmpty());
        // Their first new line: the newest of all is kept
        QVERIFY(store.append({at(other, 5)}));
        QCOMPARE(store.lastSeen(other), base.addSecs(50));
        QCOMPARE(store.lastSeen(kNetwork), base.addSecs(60));
        QVERIFY(!store.metaValue(QStringLiteral("seen:") + kNetwork).isEmpty());
    }

    // "PRIVMSG #chan :" and lines without a sender are written too
    void emptyValues()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        LogEntry e = entry(QStringLiteral("#chan"), QString(), QString());
        QVERIFY2(store.append({e}), qPrintable(store.lastError()));
        const QList<LogEntry> lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(lines.size(), 1);
        QVERIFY(lines.first().text.isEmpty());
        QVERIFY(lines.first().sender.isEmpty());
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
