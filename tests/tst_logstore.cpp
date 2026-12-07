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

LogEntry entryOf(const QString &buffer, const QString &sender, const QString &text, int kind)
{
    LogEntry e = entry(buffer, sender, text);
    e.kind = kind;
    return e;
}

bool hasIndex(const QString &path, const QString &name)
{
    const QString connection = QStringLiteral("indexes");
    bool found = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        if (db.open()) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name = ?"));
            q.bindValue(0, name);
            found = q.exec() && q.next() && q.value(0).toInt() == 1;
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return found;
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

    // IRCv3: the id of a message, the one it answers, the reactions to it
    void idsRepliesAndReactions()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        LogEntry asked = entry(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("who wants tea?"));
        asked.msgid = QStringLiteral("Ab;c d\\1");
        asked.reactions = QStringLiteral(R"([{"emoji":"👍","nicks":["bob"]}])");
        LogEntry answer = entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("me!"));
        answer.msgid = QStringLiteral("2");
        answer.replyTo = asked.msgid;
        const LogEntry plain = entry(QStringLiteral("#chan"), QStringLiteral("carol"), QStringLiteral("hi"));
        QVERIFY2(store.append({asked, answer, plain}), qPrintable(store.lastError()));

        const QList<LogEntry> lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines.at(0).msgid, asked.msgid);
        QVERIFY(lines.at(0).replyTo.isEmpty());
        QCOMPARE(lines.at(0).reactions, asked.reactions);
        QCOMPARE(lines.at(1).msgid, QStringLiteral("2"));
        QCOMPARE(lines.at(1).replyTo, asked.msgid);
        QVERIFY(lines.at(1).reactions.isEmpty());
        QVERIFY(lines.at(2).msgid.isEmpty());
        QVERIFY(lines.at(2).replyTo.isEmpty());

        // Read by the other queries alike
        const QList<LogEntry> around = store.around(lines.at(1).id, 5, 5);
        QCOMPARE(around.size(), 3);
        QCOMPARE(around.at(1).replyTo, asked.msgid);
        const QList<LogHit> hits = store.search(query(QStringLiteral("tea")));
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().entry.msgid, asked.msgid);
        QCOMPARE(marked(hits.first().marked), QStringLiteral("who wants [tea]?"));
    }

    // The reactions to a message change after it was logged
    void setReactions()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        LogEntry message = entry(QStringLiteral("#Chan"), QStringLiteral("alice"), QStringLiteral("lunch?"));
        message.msgid = QStringLiteral("m1");
        LogEntry same = entry(QStringLiteral("#other"), QStringLiteral("alice"), QStringLiteral("lunch?"));
        same.msgid = QStringLiteral("m1");
        same.time = message.time; // another conversation, same id and time
        QVERIFY(store.append({message, same}));
        const auto reactions = [&store](const QString &buffer) {
            return store.recent(kNetwork, buffer, 1).first().reactions;
        };

        const QString two = QStringLiteral(R"([{"emoji":"🍕","nicks":["bob","carol"],"self":"carol"}])");
        QVERIFY(store.setReactions(kNetwork, QStringLiteral("#CHAN"), message.time, QStringLiteral("m1"), two));
        QCOMPARE(reactions(QStringLiteral("#chan")), two);
        QVERIFY(reactions(QStringLiteral("#other")).isEmpty());

        // Another message: not this one
        store.setReactions(kNetwork, QStringLiteral("#chan"), message.time, QStringLiteral("m2"), QStringLiteral("[]"));
        store.setReactions(kNetwork, QStringLiteral("#chan"), message.time.addMSecs(1), QStringLiteral("m1"),
                           QStringLiteral("[]"));
        store.setReactions(QStringLiteral("other.net"), QStringLiteral("#chan"), message.time, QStringLiteral("m1"),
                           QStringLiteral("[]"));
        QCOMPARE(reactions(QStringLiteral("#chan")), two);

        // None left
        QVERIFY(store.setReactions(kNetwork, QStringLiteral("#chan"), message.time, QStringLiteral("m1"), QString()));
        QVERIFY(reactions(QStringLiteral("#chan")).isEmpty());
        QVERIFY(!store.setReactions(kNetwork, QStringLiteral("#chan"), message.time, QString(), two));
        store.close();
        QVERIFY(!store.setReactions(kNetwork, QStringLiteral("#chan"), message.time, QStringLiteral("m1"), two));
    }

    // A message deleted (draft/message-redaction): its text and its
    // reactions forgotten, no longer found nor listed for the user; who
    // deleted it and why kept. With the full-text index, and without.
    void redact_data()
    {
        QTest::addColumn<bool>("fullText");
        QTest::newRow("full text") << true;
        QTest::newRow("like") << false;
    }

    void redact()
    {
        QFETCH(bool, fullText);
        LogStore store;
        QVERIFY2(store.open(newPath(), fullText), qPrintable(store.lastError()));
        QCOMPARE(store.hasFullTextSearch(), fullText);
        LogEntry message = entry(QStringLiteral("#Chan"), QStringLiteral("alice"), QStringLiteral("my \x02secret\x02 plan"));
        message.msgid = QStringLiteral("m1");
        message.reactions = QStringLiteral(R"([{"emoji":"👍","nicks":["bob"]}])");
        LogEntry other = entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("another secret"));
        other.msgid = QStringLiteral("m2");
        LogEntry elsewhere = entry(QStringLiteral("#other"), QStringLiteral("alice"), QStringLiteral("secret elsewhere"));
        elsewhere.msgid = QStringLiteral("m1"); // another conversation, the same id
        LogEntry privately = entry(QStringLiteral("alice"), QStringLiteral("alice"), QStringLiteral("a private secret"));
        privately.msgid = QStringLiteral("p1");
        QVERIFY(store.append({message, other, elsewhere, privately}));
        const auto found = [&store] {
            QStringList out;
            for (const LogHit &hit : store.search(query(QStringLiteral("secret"))))
                out << hit.entry.text;
            return out;
        };
        QCOMPARE(found().size(), 4);

        QVERIFY2(store.redact(kNetwork, QStringLiteral("#CHAN"), QStringLiteral("m1"), QStringLiteral("alice"),
                              QStringLiteral("oops")),
                 qPrintable(store.lastError()));
        QList<LogEntry> lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(lines.size(), 2);
        QVERIFY(lines.first().redacted);
        QVERIFY(lines.first().text.isEmpty());
        QVERIFY(lines.first().reactions.isEmpty());
        QCOMPARE(lines.first().redactedBy, QStringLiteral("alice"));
        QCOMPARE(lines.first().redactReason, QStringLiteral("oops"));
        QCOMPARE(lines.first().msgid, QStringLiteral("m1"));
        QVERIFY(!lines.last().redacted);
        QVERIFY(lines.last().redactedBy.isEmpty());
        QCOMPARE(found(), (QStringList{QStringLiteral("a private secret"), QStringLiteral("secret elsewhere"),
                                       QStringLiteral("another secret")}));

        // Not again: who deleted it first stays; one that is not there
        QVERIFY(store.redact(kNetwork, QStringLiteral("#chan"), QStringLiteral("m1"), QStringLiteral("bob"), QString()));
        QCOMPARE(store.recent(kNetwork, QStringLiteral("#chan"), 10).first().redactedBy, QStringLiteral("alice"));
        QVERIFY(store.redact(kNetwork, QStringLiteral("#chan"), QStringLiteral("nope"), QStringLiteral("bob"), QString()));
        QVERIFY(!store.redact(kNetwork, QStringLiteral("#chan"), QString(), QStringLiteral("bob"), QString()));

        // A private message: no longer listed for the user; by someone
        // unknown, without a reason
        QCOMPARE(texts(store.forUser(10)), QStringList{QStringLiteral("a private secret")});
        QVERIFY(store.redact(kNetwork, QStringLiteral("alice"), QStringLiteral("p1"), QString(), QString()));
        QVERIFY(store.forUser(10).isEmpty());
        lines = store.recent(kNetwork, QStringLiteral("alice"), 10);
        QVERIFY(lines.first().redacted);
        QVERIFY(lines.first().redactedBy.isEmpty());
        QVERIFY(lines.first().redactReason.isEmpty());

        // Logged deleted: read back so, never found
        LogEntry gone = entry(QStringLiteral("#chan"), QStringLiteral("carol"), QString());
        gone.msgid = QStringLiteral("m3");
        gone.redacted = true;
        gone.redactedBy = QStringLiteral("dave");
        gone.redactReason = QStringLiteral("spam");
        QVERIFY(store.append({gone}));
        lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines.last().redacted);
        QCOMPARE(lines.last().redactedBy, QStringLiteral("dave"));
        QCOMPARE(lines.last().redactReason, QStringLiteral("spam"));
        QCOMPARE(found().size(), 2);
    }

    // The lines of a conversation that may hold a link: its messages,
    // actions and notices with "://" or "www.", not deleted; newest first
    void withLinks()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        LogEntry gone = entryOf(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("https://gone.example"),
                                LogKind::Message);
        gone.msgid = QStringLiteral("g1");
        QVERIFY(store.append({
            entryOf(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("see https://a.example"),
                    LogKind::Message),
            entryOf(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("no link"), LogKind::Message),
            entryOf(QStringLiteral("#chan"), QStringLiteral("carol"), QStringLiteral("reads WWW.B.example"),
                    LogKind::Action),
            entryOf(QStringLiteral("#chan"), QStringLiteral("dave"), QStringLiteral("ftp://c.example"), LogKind::Notice),
            entryOf(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("topic with https://t.example"),
                    LogKind::Topic),
            entryOf(QStringLiteral("#other"), QStringLiteral("erin"), QStringLiteral("https://elsewhere.example"),
                    LogKind::Message),
            gone,
            entryOf(QStringLiteral("#Chan"), QStringLiteral("frank"), QStringLiteral("irc://d.example/#x"),
                    LogKind::Message),
        }));
        QVERIFY(store.redact(kNetwork, QStringLiteral("#chan"), QStringLiteral("g1"), QStringLiteral("bob"), QString()));

        QCOMPARE(texts(store.withLinks(kNetwork, QStringLiteral("#CHAN"), 10)),
                 (QStringList{QStringLiteral("irc://d.example/#x"), QStringLiteral("ftp://c.example"),
                              QStringLiteral("reads WWW.B.example"), QStringLiteral("see https://a.example")}));
        QCOMPARE(texts(store.withLinks(kNetwork, QStringLiteral("#chan"), 2)),
                 (QStringList{QStringLiteral("irc://d.example/#x"), QStringLiteral("ftp://c.example")}));
        QVERIFY(store.withLinks(QStringLiteral("elsewhere"), QStringLiteral("#chan"), 10).isEmpty());
        store.close();
        QVERIFY(store.withLinks(kNetwork, QStringLiteral("#chan"), 10).isEmpty());
    }

    // A database of version 2 gets the columns of version 3, the index of
    // version 4 and the columns of version 5, its lines kept
    void fromVersion2()
    {
        const QString path = newPath();
        const QString connection = QStringLiteral("version2");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral(
                "CREATE TABLE messages (id INTEGER PRIMARY KEY, network TEXT NOT NULL, buffer TEXT NOT NULL,"
                " buffer_key TEXT NOT NULL, ts INTEGER NOT NULL, kind INTEGER NOT NULL, sender TEXT NOT NULL,"
                " text TEXT NOT NULL, raw TEXT, self INTEGER NOT NULL DEFAULT 0, highlight INTEGER NOT NULL DEFAULT 0,"
                " searchable INTEGER NOT NULL DEFAULT 1, origin INTEGER NOT NULL DEFAULT 0)")));
            QVERIFY(q.exec(QStringLiteral("INSERT INTO messages(network, buffer, buffer_key, ts, kind, sender, text)"
                                          " VALUES ('%1', '#chan', '#chan', 1000, 0, 'alice', 'old line')")
                               .arg(kNetwork)));
            QVERIFY(q.exec(QStringLiteral("INSERT INTO messages(network, buffer, buffer_key, ts, kind, sender, text)"
                                          " VALUES ('%1', 'alice', 'alice', 2000, 0, 'alice', 'old private line')")
                               .arg(kNetwork)));
            QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 2")));
            db.close();
        }
        QSqlDatabase::removeDatabase(connection);

        LogStore store;
        QVERIFY2(store.open(path), qPrintable(store.lastError()));
        LogEntry answer = entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("new line"));
        answer.msgid = QStringLiteral("x");
        answer.replyTo = QStringLiteral("y");
        QVERIFY2(store.append({answer}), qPrintable(store.lastError()));
        const QList<LogEntry> lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(texts(lines), (QStringList{QStringLiteral("old line"), QStringLiteral("new line")}));
        QVERIFY(lines.first().msgid.isEmpty());
        QVERIFY(!lines.first().redacted);
        QVERIFY(lines.first().redactedBy.isEmpty());
        QCOMPARE(lines.last().msgid, QStringLiteral("x"));
        QCOMPARE(lines.last().replyTo, QStringLiteral("y"));
        // The lines meant for the user, with their index
        QCOMPARE(texts(store.forUser(10)), QStringList{QStringLiteral("old private line")});
        store.close();
        QVERIFY(hasIndex(path, QStringLiteral("messages_for_user")));

        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        QVERIFY(db.open());
        {
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("PRAGMA user_version")) && q.next());
            QCOMPARE(q.value(0).toInt(), 5);
        }
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
    }

    // The lines meant for the user: those of others that mention them, and
    // those of the private conversations, logged by adIRC; newest first
    void forUser()
    {
        const QString path = newPath();
        LogStore store;
        QVERIFY2(store.open(path), qPrintable(store.lastError()));
        QVERIFY(hasIndex(path, QStringLiteral("messages_for_user")));

        LogEntry mention = entryOf(QStringLiteral("#chan"), QStringLiteral("alice"), QStringLiteral("adrien: hi"),
                                   LogKind::Message);
        mention.highlight = true;
        LogEntry ownMention = entryOf(QStringLiteral("#chan"), QStringLiteral("adrien"), QStringLiteral("adrien!"),
                                      LogKind::Message);
        ownMention.self = true;
        ownMention.highlight = true;
        LogEntry own = entryOf(QStringLiteral("alice"), QStringLiteral("adrien"), QStringLiteral("mine"),
                               LogKind::Message);
        own.self = true;
        LogEntry imported = entryOf(QStringLiteral("carol"), QStringLiteral("carol"), QStringLiteral("from HexChat"),
                                    LogKind::Message);
        imported.origin = LogOrigin::HexChat;
        LogEntry consoleMention = entryOf(QStringLiteral("*"), QStringLiteral("server"), QStringLiteral("to adrien"),
                                          LogKind::Notice);
        consoleMention.highlight = true;
        LogEntry highlightedJoin = entryOf(QStringLiteral("#chan"), QStringLiteral("adrien_"), QStringLiteral("joined"),
                                           LogKind::Join);
        highlightedJoin.highlight = true;
        QVERIFY(store.append({
            mention,
            entryOf(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("in the channel"), LogKind::Message),
            entryOf(QStringLiteral("alice"), QStringLiteral("alice"), QStringLiteral("in private"), LogKind::Message),
            ownMention,
            own,
            imported,
            entryOf(QStringLiteral("*"), QStringLiteral("alice"), QStringLiteral("a notice"), LogKind::Notice),
            consoleMention,
            entryOf(QStringLiteral("alice"), QStringLiteral("alice"), QStringLiteral("waves"), LogKind::Action),
            entryOf(QStringLiteral("Bob"), QStringLiteral("Bob"), QStringLiteral("a private notice"), LogKind::Notice),
            entryOf(QStringLiteral("alice"), QStringLiteral("alice"), QStringLiteral("has quit"), LogKind::Quit),
            highlightedJoin,
            entryOf(QStringLiteral("&local"), QStringLiteral("dave"), QStringLiteral("local channel"), LogKind::Message),
            entryOf(QStringLiteral("!12345chan"), QStringLiteral("dave"), QStringLiteral("safe channel"), LogKind::Message),
            entryOf(QStringLiteral("+modeless"), QStringLiteral("dave"), QStringLiteral("modeless channel"),
                    LogKind::Message),
            entryOf(QStringLiteral("=dave"), QStringLiteral("dave"), QStringLiteral("direct chat"), LogKind::Message),
        }));

        const QList<LogEntry> lines = store.forUser(100);
        QCOMPARE(texts(lines), (QStringList{QStringLiteral("direct chat"), QStringLiteral("a private notice"),
                                           QStringLiteral("waves"), QStringLiteral("in private"),
                                           QStringLiteral("to adrien"), QStringLiteral("adrien: hi")}));
        QCOMPARE(lines.last().buffer, QStringLiteral("#chan"));
        QCOMPARE(lines.last().sender, QStringLiteral("alice"));
        QVERIFY(lines.last().highlight);
        QVERIFY(lines.last().id > 0);
        QCOMPARE(texts(store.forUser(2)), (QStringList{QStringLiteral("direct chat"), QStringLiteral("a private notice")}));
        // In the order of their time, whatever the order they were written in
        LogEntry late = entryOf(QStringLiteral("erin"), QStringLiteral("erin"), QStringLiteral("said earlier"),
                                LogKind::Message);
        late.time = mention.time.addMSecs(500);
        QVERIFY(store.append({late}));
        QCOMPARE(texts(store.forUser(100)).mid(4),
                 (QStringList{QStringLiteral("to adrien"), QStringLiteral("said earlier"), QStringLiteral("adrien: hi")}));

        store.close();
        QVERIFY(store.forUser(10).isEmpty());
    }

    // A line found by its conversation, its time, who said it and its text
    void lineId()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        const LogEntry first = entry(QStringLiteral("#Chan"), QStringLiteral("alice"), QStringLiteral("one"));
        LogEntry second = first;
        second.text = QStringLiteral("two");
        const LogEntry third = entry(QStringLiteral("#chan"), QStringLiteral("bob"), QStringLiteral("\x02three\x02"));
        QVERIFY(store.append({first, second, third}));
        const QList<LogEntry> lines = store.recent(kNetwork, QStringLiteral("#chan"), 10);
        QCOMPARE(texts(lines),
                 (QStringList{QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("\x02three\x02")}));

        // Each of the same time and sender by its text, the newest of the
        // same text; the raw text, its formatting codes included
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#CHAN"), first.time, QStringLiteral("alice"),
                              QStringLiteral("one")),
                 lines.at(0).id);
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#chan"), first.time, QStringLiteral("alice"),
                              QStringLiteral("two")),
                 lines.at(1).id);
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#chan"), third.time, QStringLiteral("bob"),
                              QStringLiteral("\x02three\x02")),
                 lines.at(2).id);
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#chan"), third.time, QStringLiteral("bob"),
                              QStringLiteral("three")),
                 0);
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#chan"), third.time, QStringLiteral("alice"),
                              QStringLiteral("\x02three\x02")),
                 0);
        QCOMPARE(store.lineId(kNetwork, QStringLiteral("#chan"), third.time.addMSecs(1), QStringLiteral("bob"),
                              QStringLiteral("\x02three\x02")),
                 0);
        QCOMPARE(store.lineId(QStringLiteral("other.net"), QStringLiteral("#chan"), third.time, QStringLiteral("bob"),
                              QStringLiteral("\x02three\x02")),
                 0);
        const QList<LogEntry> around = store.around(
            store.lineId(kNetwork, QStringLiteral("#chan"), first.time, QStringLiteral("alice"), QStringLiteral("one")),
            1, 1);
        QCOMPARE(texts(around), (QStringList{QStringLiteral("one"), QStringLiteral("two")}));
    }

    // The conversations logged, and the lines of a period
    void conversationsAndRanges()
    {
        LogStore store;
        QVERIFY2(store.open(newPath()), qPrintable(store.lastError()));
        QVERIFY(store.conversations().isEmpty());
        const QDateTime base(QDate(2026, 3, 1), QTime(9, 0));
        const QString other = QStringLiteral("irc.other.net");
        const auto at = [&](int minutes, const QString &network, const QString &buffer, int kind, const QString &text) {
            LogEntry e = entryOf(buffer, QStringLiteral("alice"), text, kind);
            e.network = network;
            e.time = base.addSecs(60 * minutes);
            return e;
        };
        const int day = 60 * 24;
        QVERIFY(store.append({
            at(0, kNetwork, QStringLiteral("#chan"), LogKind::Join, QStringLiteral("alice has joined")),
            at(1, kNetwork, QStringLiteral("#chan"), LogKind::Message, QStringLiteral("one")),
            at(2, kNetwork, QStringLiteral("*"), LogKind::Notice, QStringLiteral("console")),
            at(day, kNetwork, QStringLiteral("#Chan"), LogKind::Nick, QStringLiteral("alice is now known as al")),
            at(day + 1, kNetwork, QStringLiteral("#Chan"), LogKind::Kick, QStringLiteral("bob was kicked")),
            at(day + 2, kNetwork, QStringLiteral("#Chan"), LogKind::Message, QStringLiteral("two")),
            at(3, kNetwork, QStringLiteral("bob"), LogKind::Message, QStringLiteral("private")),
            at(4, other, QStringLiteral("#chan"), LogKind::Quit, QStringLiteral("carol has quit")),
        }));

        // By network then name, the consoles left out, the names as last
        // written
        const QList<LogConversation> all = store.conversations();
        QCOMPARE(all.size(), 3);
        QCOMPARE(all.at(0).network, kNetwork);
        QCOMPARE(all.at(0).buffer, QStringLiteral("#Chan"));
        QCOMPARE(all.at(0).lines, qint64(5));
        QCOMPARE(all.at(0).first, base);
        QCOMPARE(all.at(0).last, base.addSecs(60 * (day + 2)));
        QCOMPARE(all.at(1).network, kNetwork);
        QCOMPARE(all.at(1).buffer, QStringLiteral("bob"));
        QCOMPARE(all.at(1).lines, qint64(1));
        QCOMPARE(all.at(2).network, other);
        QCOMPARE(all.at(2).buffer, QStringLiteral("#chan"));

        LogRange range;
        range.network = kNetwork;
        range.buffer = QStringLiteral("#CHAN");
        LogSpan span = store.span(range);
        QCOMPARE(span.lines, qint64(5));
        QCOMPARE(span.first, base);
        QCOMPARE(span.last, base.addSecs(60 * (day + 2)));
        // From (included) to (excluded)
        range.from = QDateTime(QDate(2026, 3, 2), QTime(0, 0));
        span = store.span(range);
        QCOMPARE(span.lines, qint64(3));
        QCOMPARE(span.first, base.addSecs(60 * day));
        range.to = base.addSecs(60 * (day + 2));
        QCOMPARE(store.span(range).lines, qint64(2));
        range.from = {};
        range.to = QDateTime(QDate(2026, 3, 2), QTime(0, 0));
        QCOMPARE(store.span(range).lines, qint64(2));

        // Without the arrivals, departures and nick changes: the kick kept
        range.to = {};
        range.arrivals = false;
        QCOMPARE(store.span(range).lines, qint64(3));
        QStringList seen;
        QVERIFY(store.forEach(range, [&](const LogEntry &e) {
            seen << e.text;
            return true;
        }));
        QCOMPARE(seen, (QStringList{QStringLiteral("one"), QStringLiteral("bob was kicked"), QStringLiteral("two")}));

        // In the order of the time, until told to stop
        range.arrivals = true;
        seen.clear();
        QVERIFY(store.forEach(range, [&](const LogEntry &e) {
            seen << e.text;
            return seen.size() < 2;
        }));
        QCOMPARE(seen, (QStringList{QStringLiteral("alice has joined"), QStringLiteral("one")}));

        // Nothing there
        range.buffer = QStringLiteral("#nothing");
        span = store.span(range);
        QCOMPARE(span.lines, qint64(0));
        QVERIFY(!span.first.isValid());
        QVERIFY(store.forEach(range, [](const LogEntry &) { return true; }));
        store.close();
        QVERIFY(store.conversations().isEmpty());
        QVERIFY(!store.forEach(range, [](const LogEntry &) { return true; }));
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
