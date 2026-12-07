// SPDX-License-Identifier: GPL-3.0-or-later
#include "logstore.h"

#include "ircformatter.h"

#include <QAtomicInt>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include <algorithm>
#include <limits>

namespace {

constexpr int kSchemaVersion = 5;

QAtomicInt s_connectionId;

// meta: the time of the newest line logged on a network (LogStore::lastSeen)
QString seenKey(const QString &network)
{
    return QStringLiteral("seen:") + network;
}

const QString kColumns = QStringLiteral(
    "m.id, m.network, m.buffer, m.ts, m.kind, m.sender, COALESCE(m.raw, m.text), m.self, m.highlight, m.searchable,"
    " m.msgid, m.reply_to, m.reactions, m.redacted_by, m.redact_reason");
// The columns readEntry() reads: those a query adds come after them
constexpr int kColumnCount = 15;

// The lines meant for the user (LogStore::forUser): the messages, actions
// and notices of others, logged by adIRC, that mention the user or come
// from a private conversation: not the server's console ("*",
// IrcSession::serverLogName) nor a channel (#, &, !, +). The partial index
// messages_for_user holds them: a query uses it only when its condition is
// written the same.
static_assert(LogKind::Message == 0 && LogKind::Action == 1 && LogKind::Notice == 2 && LogOrigin::Live == 0);
const QString kForUser = QStringLiteral(
    "self = 0 AND origin = 0 AND kind IN (0, 1, 2)"
    " AND (highlight = 1 OR (buffer <> '*' AND substr(buffer, 1, 1) NOT IN ('#', '&', '!', '+')))");

LogEntry readEntry(const QSqlQuery &q)
{
    LogEntry e;
    e.id = q.value(0).toLongLong();
    e.network = q.value(1).toString();
    e.buffer = q.value(2).toString();
    e.time = QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong());
    e.kind = q.value(4).toInt();
    e.sender = q.value(5).toString();
    e.text = q.value(6).toString();
    e.self = q.value(7).toBool();
    e.highlight = q.value(8).toBool();
    e.searchable = q.value(9).toBool();
    e.msgid = q.value(10).toString();
    e.replyTo = q.value(11).toString();
    e.reactions = q.value(12).toString();
    e.redacted = !q.value(13).isNull();
    e.redactedBy = q.value(13).toString();
    e.redactReason = q.value(14).toString();
    return e;
}

struct ParsedQuery
{
    QStringList words;
    QStringList phrases;
    QString from;

    bool hasText() const { return !words.isEmpty() || !phrases.isEmpty(); }
};

bool hasWordCharacter(const QString &s)
{
    return std::any_of(s.cbegin(), s.cend(), [](QChar c) { return c.isLetterOrNumber(); });
}

// Words, "quoted phrases" and a from:nick filter
ParsedQuery parseQuery(const QString &text)
{
    static const QRegularExpression tokenRe(QStringLiteral(R"re("([^"]*)"?|(\S+))re"));
    ParsedQuery p;
    auto it = tokenRe.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.capturedStart(1) >= 0) {
            const QString phrase = m.captured(1).simplified();
            if (hasWordCharacter(phrase))
                p.phrases << phrase;
            continue;
        }
        const QString token = m.captured(2);
        if (token.startsWith(QLatin1String("from:"), Qt::CaseInsensitive)) {
            if (token.size() > 5)
                p.from = token.mid(5);
        } else if (hasWordCharacter(token)) {
            p.words << token;
        }
    }
    return p;
}

QString ftsQuoted(const QString &s)
{
    QString quoted = s;
    quoted.replace(u'"', QLatin1String("\"\""));
    return u'"' + quoted + u'"';
}

// Every token is quoted so that user input can never be FTS5 syntax
QString ftsExpression(const ParsedQuery &p)
{
    QStringList parts;
    for (qsizetype i = 0; i < p.words.size(); ++i) {
        QString part = ftsQuoted(p.words.at(i));
        if (i == p.words.size() - 1 && p.words.at(i).size() >= 2)
            part += u'*'; // search as you type
        parts << part;
    }
    for (const QString &phrase : p.phrases)
        parts << ftsQuoted(phrase);
    return parts.join(u' ');
}

QString likePattern(const QString &s)
{
    QString escaped = s;
    escaped.replace(u'\\', QLatin1String("\\\\"));
    escaped.replace(u'%', QLatin1String("\\%"));
    escaped.replace(u'_', QLatin1String("\\_"));
    return u'%' + escaped + u'%';
}

// Wraps case-insensitive occurrences of the needles with match markers
QString markPlain(const QString &text, const QStringList &needles)
{
    QList<std::pair<qsizetype, qsizetype>> ranges;
    for (const QString &needle : needles) {
        if (needle.isEmpty())
            continue;
        for (qsizetype from = text.indexOf(needle, 0, Qt::CaseInsensitive); from >= 0;
             from = text.indexOf(needle, from + needle.size(), Qt::CaseInsensitive)) {
            ranges.emplaceBack(from, from + needle.size());
        }
    }
    std::sort(ranges.begin(), ranges.end());

    QList<std::pair<qsizetype, qsizetype>> merged;
    for (const auto &r : std::as_const(ranges)) {
        if (!merged.isEmpty() && r.first <= merged.last().second)
            merged.last().second = qMax(merged.last().second, r.second);
        else
            merged.append(r);
    }

    QString out;
    qsizetype pos = 0;
    for (const auto &[start, end] : std::as_const(merged)) {
        out += text.mid(pos, start - pos);
        out += QChar(LogStore::MatchStart);
        out += text.mid(start, end - start);
        out += QChar(LogStore::MatchEnd);
        pos = end;
    }
    out += text.mid(pos);
    return out;
}

} // namespace

LogStore::LogStore() = default;

LogStore::~LogStore()
{
    close();
}

bool LogStore::open(const QString &path, bool allowFullText)
{
    close();
    m_connection = QStringLiteral("adirc-log-%1").arg(s_connectionId.fetchAndAddRelaxed(1));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
        db.setDatabaseName(path);
        m_open = db.open();
        if (!m_open)
            m_error = db.lastError().text();
    }
    if (!m_open) {
        QSqlDatabase::removeDatabase(m_connection);
        m_connection.clear();
        return false;
    }

    exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    // An import writes hundreds of megabytes through the write-ahead log:
    // do not keep a file that size once it has been checkpointed
    exec(QStringLiteral("PRAGMA journal_size_limit=67108864"));

    const bool schemaOk =
        exec(QStringLiteral("CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT)"))
        && exec(QStringLiteral("CREATE TABLE IF NOT EXISTS messages ("
                               " id INTEGER PRIMARY KEY,"
                               " network TEXT NOT NULL,"
                               " buffer TEXT NOT NULL,"
                               " buffer_key TEXT NOT NULL,"
                               " ts INTEGER NOT NULL,"
                               " kind INTEGER NOT NULL,"
                               " sender TEXT NOT NULL,"
                               " text TEXT NOT NULL," // without formatting codes
                               " raw TEXT,"           // original text, only when it differs
                               " self INTEGER NOT NULL DEFAULT 0,"
                               " highlight INTEGER NOT NULL DEFAULT 0,"
                               " searchable INTEGER NOT NULL DEFAULT 1,"
                               " origin INTEGER NOT NULL DEFAULT 0,"
                               " msgid TEXT,"      // IRCv3 msgid
                               " reply_to TEXT,"   // the msgid of the message it answers
                               " reactions TEXT,"
                               " redacted_by TEXT,"   // deleted (not NULL), by whom ("": unknown)
                               " redact_reason TEXT)"))
        && migrate();
    if (!schemaOk) {
        const QString error = m_error;
        close();
        m_error = error;
        return false;
    }
    exec(QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion));

    m_fts = false;
    if (allowFullText) {
        // External content table: the text lives in `messages` only
        if (!exec(QStringLiteral("CREATE VIRTUAL TABLE IF NOT EXISTS messages_fts USING fts5("
                                 "text, content='messages', content_rowid='id',"
                                 " tokenize='unicode61 remove_diacritics 2')"))) {
            exec(QStringLiteral("CREATE VIRTUAL TABLE IF NOT EXISTS messages_fts USING fts5("
                                "text, content='messages', content_rowid='id')"));
        }
        m_fts = exec(QStringLiteral("SELECT rowid FROM messages_fts WHERE messages_fts MATCH 'x' LIMIT 0"));
    }
    syncFullTextIndex();

    m_error.clear();
    return true;
}

// Version 2: the origin of the lines (imports), lines ordered by time.
// Version 3: the ids of the messages, those they answer, their reactions.
// Version 4: the index of the lines meant for the user.
// Version 5: the messages deleted, by whom and why.
bool LogStore::migrate()
{
    QSet<QString> columns;
    {
        QSqlQuery q(QSqlDatabase::database(m_connection));
        if (!q.exec(QStringLiteral("PRAGMA table_info(messages)"))) {
            m_error = q.lastError().text();
            return false;
        }
        while (q.next())
            columns.insert(q.value(1).toString());
    }
    const std::pair<QLatin1StringView, QLatin1StringView> added[] = {
        {QLatin1StringView("origin"), QLatin1StringView("origin INTEGER NOT NULL DEFAULT 0")},
        {QLatin1StringView("msgid"), QLatin1StringView("msgid TEXT")},
        {QLatin1StringView("reply_to"), QLatin1StringView("reply_to TEXT")},
        {QLatin1StringView("reactions"), QLatin1StringView("reactions TEXT")},
        {QLatin1StringView("redacted_by"), QLatin1StringView("redacted_by TEXT")},
        {QLatin1StringView("redact_reason"), QLatin1StringView("redact_reason TEXT")},
    };
    for (const auto &[name, definition] : added) {
        if (!columns.contains(name) && !exec(QStringLiteral("ALTER TABLE messages ADD COLUMN ") + definition))
            return false;
    }
    return exec(QStringLiteral("CREATE INDEX IF NOT EXISTS messages_by_time ON messages(network, buffer_key, ts)"))
           && exec(QStringLiteral("DROP INDEX IF EXISTS messages_by_buffer"))
           && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS messages_for_user ON messages(ts) WHERE ") + kForUser);
}

void LogStore::close()
{
    if (m_connection.isEmpty())
        return;
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        if (db.isOpen())
            db.close();
    }
    QSqlDatabase::removeDatabase(m_connection);
    m_connection.clear();
    m_open = false;
    m_fts = false;
    m_seenChecked.clear();
}

// append() keeps the index up to date only while full-text search is
// available: rebuild it when the database was written without it.
void LogStore::syncFullTextIndex()
{
    const QString key = QStringLiteral("fts_synced");
    if (!m_fts) {
        setMetaValue(key, QStringLiteral("0"));
        return;
    }
    if (metaValue(key) == QLatin1String("1"))
        return;

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    db.transaction();
    exec(QStringLiteral("INSERT INTO messages_fts(messages_fts) VALUES('delete-all')"));
    exec(QStringLiteral("INSERT INTO messages_fts(rowid, text) SELECT id, text FROM messages WHERE searchable = 1"));
    setMetaValue(key, QStringLiteral("1"));
    db.commit();
}

bool LogStore::append(const QList<LogEntry> &entries, const QHash<QString, QString> &meta)
{
    if (!m_open)
        return false;
    if (entries.isEmpty() && meta.isEmpty())
        return true;

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    if (!db.transaction()) {
        m_error = db.lastError().text();
        return false;
    }

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO messages(network, buffer, buffer_key, ts, kind, sender, text, raw, self, highlight, searchable,"
        " origin, msgid, reply_to, reactions, redacted_by, redact_reason)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    QSqlQuery index(db);
    if (m_fts)
        index.prepare(QStringLiteral("INSERT INTO messages_fts(rowid, text) VALUES (?, ?)"));

    // A null QString is bound as NULL: the columns are NOT NULL
    const auto notNull = [](const QString &s) { return s.isNull() ? QStringLiteral("") : s; };
    // NULL for none: the columns that most lines leave empty
    const auto orNull = [](const QString &s) { return s.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(s); };

    bool ok = true;
    QHash<QString, qint64> seen; // the newest line of each network, logged by adIRC
    for (const LogEntry &e : entries) {
        const QString plain = notNull(IrcFormatter::strip(e.text));
        const QDateTime time = e.time.isValid() ? e.time : QDateTime::currentDateTime();
        if (e.origin == LogOrigin::Live) {
            qint64 &newest = seen[e.network];
            newest = qMax(newest, time.toMSecsSinceEpoch());
        }
        insert.bindValue(0, notNull(e.network));
        insert.bindValue(1, notNull(e.buffer));
        insert.bindValue(2, notNull(e.buffer.toLower()));
        insert.bindValue(3, time.toMSecsSinceEpoch());
        insert.bindValue(4, e.kind);
        insert.bindValue(5, notNull(e.sender));
        insert.bindValue(6, plain);
        insert.bindValue(7, plain == e.text ? QVariant(QMetaType::fromType<QString>()) : QVariant(e.text));
        insert.bindValue(8, e.self ? 1 : 0);
        insert.bindValue(9, e.highlight ? 1 : 0);
        insert.bindValue(10, e.searchable ? 1 : 0);
        insert.bindValue(11, e.origin);
        insert.bindValue(12, orNull(e.msgid));
        insert.bindValue(13, orNull(e.replyTo));
        insert.bindValue(14, orNull(e.reactions));
        insert.bindValue(15, e.redacted ? QVariant(notNull(e.redactedBy)) : QVariant(QMetaType::fromType<QString>()));
        insert.bindValue(16, e.redacted ? orNull(e.redactReason) : QVariant(QMetaType::fromType<QString>()));
        if (!insert.exec()) {
            m_error = insert.lastError().text();
            ok = false;
            break;
        }
        if (m_fts && e.searchable && !e.redacted && !plain.isEmpty()) {
            index.bindValue(0, insert.lastInsertId());
            index.bindValue(1, plain);
            if (!index.exec()) {
                m_error = index.lastError().text();
                ok = false;
                break;
            }
        }
    }

    for (auto it = meta.cbegin(); ok && it != meta.cend(); ++it)
        ok = setMetaValue(it.key(), it.value());
    for (auto it = seen.cbegin(); ok && it != seen.cend(); ++it) {
        // From the lines logged before adIRC kept it, once
        if (!m_seenChecked.contains(it.key())) {
            lastSeenMs(it.key());
            m_seenChecked.insert(it.key());
        }
        ok = noteSeen(it.key(), it.value());
    }

    if (ok) {
        ok = db.commit();
        if (!ok)
            m_error = db.lastError().text();
    }
    if (!ok)
        db.rollback();
    return ok;
}

bool LogStore::setReactions(const QString &network, const QString &buffer, const QDateTime &time, const QString &msgid,
                            const QString &reactions)
{
    if (!m_open || msgid.isEmpty() || !time.isValid())
        return false;
    // By its time first: the index finds it
    return exec(QStringLiteral("UPDATE messages SET reactions = ? WHERE network = ? AND buffer_key = ? AND ts = ?"
                               " AND msgid = ?"),
                {reactions.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(reactions), network,
                 buffer.toLower(), time.toMSecsSinceEpoch(), msgid});
}

bool LogStore::redact(const QString &network, const QString &buffer, const QString &msgid, const QString &by,
                      const QString &reason)
{
    if (!m_open || msgid.isEmpty())
        return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    if (!db.transaction()) {
        m_error = db.lastError().text();
        return false;
    }
    // The lines of the conversation by the index, then those with this id
    QSqlQuery find(db);
    find.prepare(QStringLiteral("SELECT id, text, searchable FROM messages WHERE network = ? AND buffer_key = ?"
                                " AND msgid = ? AND redacted_by IS NULL"));
    find.bindValue(0, network);
    find.bindValue(1, buffer.toLower());
    find.bindValue(2, msgid);
    bool ok = find.exec();
    QList<std::pair<qint64, QString>> indexed;
    QList<qint64> ids;
    while (ok && find.next()) {
        ids << find.value(0).toLongLong();
        if (find.value(2).toBool() && !find.value(1).toString().isEmpty())
            indexed.append({find.value(0).toLongLong(), find.value(1).toString()});
    }
    if (!ok)
        m_error = find.lastError().text();
    // Out of the full-text index first: it is told the text it had
    if (ok && m_fts) {
        QSqlQuery unindex(db);
        unindex.prepare(QStringLiteral("INSERT INTO messages_fts(messages_fts, rowid, text) VALUES ('delete', ?, ?)"));
        for (const auto &[id, text] : std::as_const(indexed)) {
            unindex.bindValue(0, id);
            unindex.bindValue(1, text);
            if (!unindex.exec()) {
                m_error = unindex.lastError().text();
                ok = false;
                break;
            }
        }
    }
    if (ok && !ids.isEmpty()) {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE messages SET text = '', raw = NULL, searchable = 0, reactions = NULL,"
                                      " redacted_by = ?, redact_reason = ? WHERE id = ?"));
        for (const qint64 id : std::as_const(ids)) {
            update.bindValue(0, by.isNull() ? QStringLiteral("") : by);
            update.bindValue(1, reason.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(reason));
            update.bindValue(2, id);
            if (!update.exec()) {
                m_error = update.lastError().text();
                ok = false;
                break;
            }
        }
    }
    if (!ok) {
        db.rollback();
        return false;
    }
    if (!db.commit()) {
        m_error = db.lastError().text();
        return false;
    }
    return true;
}

QList<LogEntry> LogStore::recent(const QString &network, const QString &buffer, int limit) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ?"
                             " ORDER BY m.ts DESC, m.id DESC LIMIT ?")
                  .arg(kColumns));
    q.bindValue(0, network);
    q.bindValue(1, buffer.toLower());
    q.bindValue(2, limit);
    if (!q.exec()) {
        m_error = q.lastError().text();
        return out;
    }
    while (q.next())
        out.prepend(readEntry(q));
    return out;
}

QList<LogEntry> LogStore::withLinks(const QString &network, const QString &buffer, int limit) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ?"
                             " AND m.kind IN (%2, %3, %4) AND m.redacted_by IS NULL"
                             " AND (m.text LIKE ? OR m.text LIKE ?) ORDER BY m.ts DESC, m.id DESC LIMIT ?")
                  .arg(kColumns)
                  .arg(int(LogKind::Message))
                  .arg(int(LogKind::Action))
                  .arg(int(LogKind::Notice)));
    q.bindValue(0, network);
    q.bindValue(1, buffer.toLower());
    q.bindValue(2, QStringLiteral("%://%"));
    q.bindValue(3, QStringLiteral("%www.%"));
    q.bindValue(4, limit);
    if (!q.exec()) {
        m_error = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append(readEntry(q));
    return out;
}

QList<LogEntry> LogStore::around(qint64 id, int before, int after) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);

    QSqlQuery target(db);
    target.prepare(QStringLiteral("SELECT network, buffer_key, ts FROM messages WHERE id = ?"));
    target.bindValue(0, id);
    if (!target.exec() || !target.next())
        return out;
    const QString network = target.value(0).toString();
    const QString bufferKey = target.value(1).toString();
    const qint64 ts = target.value(2).toLongLong();

    // Ordered by (ts, id); the first condition on ts bounds the index range
    QSqlQuery older(db);
    older.setForwardOnly(true);
    older.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ?"
                                 " AND m.ts <= ? AND (m.ts < ? OR m.id < ?) ORDER BY m.ts DESC, m.id DESC LIMIT ?")
                      .arg(kColumns));
    older.bindValue(0, network);
    older.bindValue(1, bufferKey);
    older.bindValue(2, ts);
    older.bindValue(3, ts);
    older.bindValue(4, id);
    older.bindValue(5, before);
    if (older.exec()) {
        while (older.next())
            out.prepend(readEntry(older));
    }

    QSqlQuery newer(db);
    newer.setForwardOnly(true);
    newer.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ?"
                                 " AND m.ts >= ? AND (m.ts > ? OR m.id >= ?) ORDER BY m.ts ASC, m.id ASC LIMIT ?")
                      .arg(kColumns));
    newer.bindValue(0, network);
    newer.bindValue(1, bufferKey);
    newer.bindValue(2, ts);
    newer.bindValue(3, ts);
    newer.bindValue(4, id);
    newer.bindValue(5, after + 1);
    if (newer.exec()) {
        while (newer.next())
            out.append(readEntry(newer));
    }
    return out;
}

QList<LogHit> LogStore::search(const LogSearchQuery &query) const
{
    QList<LogHit> hits;
    if (!m_open)
        return hits;
    const ParsedQuery p = parseQuery(query.text);
    if (!p.hasText() && p.from.isEmpty())
        return hits;

    const bool useFts = m_fts && p.hasText();
    const QStringList needles = p.words + p.phrases;

    QString filters;
    QVariantList filterValues;
    if (!query.network.isEmpty()) {
        filters += QStringLiteral(" AND m.network = ?");
        filterValues << query.network;
    }
    if (!query.buffer.isEmpty()) {
        filters += QStringLiteral(" AND m.buffer_key = ?");
        filterValues << query.buffer.toLower();
    }
    if (!p.from.isEmpty()) {
        filters += QStringLiteral(" AND m.sender = ? COLLATE NOCASE");
        filterValues << p.from;
    }

    QString sql;
    QVariantList values;
    if (useFts) {
        // The newest matches (by time, not by id: imports add old lines
        // last), then the highlights of these only. CROSS JOIN keeps the
        // full-text index as the outer loop. The "+" keeps the ids out of
        // the index lookup: a lookup per id would read the matches of a
        // prefix again each time (seconds for "the*" in a big log).
        const QString expression = ftsExpression(p);
        sql = QStringLiteral("SELECT %1, highlight(messages_fts, 0, char(1), char(2))"
                             " FROM messages_fts CROSS JOIN messages m ON m.id = messages_fts.rowid"
                             " WHERE messages_fts MATCH ? AND +messages_fts.rowid IN ("
                             "SELECT m.id FROM messages_fts CROSS JOIN messages m ON m.id = messages_fts.rowid"
                             " WHERE messages_fts MATCH ?%2 ORDER BY m.ts DESC, m.id DESC LIMIT ?)"
                             " ORDER BY m.ts DESC, m.id DESC")
                  .arg(kColumns, filters);
        values << expression << expression << filterValues << query.limit;
    } else {
        sql = QStringLiteral("SELECT %1, m.text FROM messages m WHERE m.searchable = 1").arg(kColumns);
        for (const QString &needle : needles) {
            sql += QStringLiteral(" AND m.text LIKE ? ESCAPE '\\'");
            values << likePattern(needle);
        }
        sql += filters + QStringLiteral(" ORDER BY m.ts DESC, m.id DESC LIMIT ?");
        values << filterValues << query.limit;
    }

    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    if (!q.prepare(sql)) {
        m_error = q.lastError().text();
        return hits;
    }
    for (int i = 0; i < values.size(); ++i)
        q.bindValue(i, values.at(i));
    if (!q.exec()) {
        m_error = q.lastError().text();
        return hits;
    }
    while (q.next()) {
        LogHit hit;
        hit.entry = readEntry(q);
        const QString text = q.value(kColumnCount).toString();
        hit.marked = useFts ? text : markPlain(text, needles);
        hits << hit;
    }
    return hits;
}

bool LogStore::exec(const QString &sql, const QVariantList &values) const
{
    QSqlQuery q(QSqlDatabase::database(m_connection));
    if (!q.prepare(sql)) {
        m_error = q.lastError().text();
        return false;
    }
    for (int i = 0; i < values.size(); ++i)
        q.bindValue(i, values.at(i));
    if (!q.exec()) {
        m_error = q.lastError().text();
        return false;
    }
    return true;
}

QDateTime LogStore::lastSeen(const QString &network) const
{
    if (!m_open)
        return {};
    const qint64 ms = lastSeenMs(network);
    return ms < 0 ? QDateTime() : QDateTime::fromMSecsSinceEpoch(ms);
}

qint64 LogStore::lastSeenMs(const QString &network) const
{
    const QString stored = metaValue(seenKey(network));
    if (!stored.isEmpty())
        return stored.toLongLong();
    // Logged before adIRC kept it: the newest of the lines, once
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT MAX(ts) FROM messages WHERE network = ?"));
    q.bindValue(0, network);
    if (!q.exec() || !q.next() || q.value(0).isNull())
        return -1;
    const qint64 ms = q.value(0).toLongLong();
    noteSeen(network, ms);
    return ms;
}

// The newer of the two, whoever wrote the other
bool LogStore::noteSeen(const QString &network, qint64 ms) const
{
    return exec(QStringLiteral("INSERT INTO meta(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET"
                               " value = MAX(CAST(value AS INTEGER), CAST(excluded.value AS INTEGER))"),
                {seenKey(network), QString::number(ms)});
}

QList<LogEntry> LogStore::forUser(int limit) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    // Not those deleted since
    q.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE %2 AND m.redacted_by IS NULL"
                             " ORDER BY m.ts DESC, m.id DESC LIMIT ?")
                  .arg(kColumns, kForUser));
    q.bindValue(0, limit);
    if (!q.exec()) {
        m_error = q.lastError().text();
        return out;
    }
    while (q.next())
        out.append(readEntry(q));
    return out;
}

qint64 LogStore::lineId(const QString &network, const QString &buffer, const QDateTime &time,
                        const QString &sender, const QString &text) const
{
    if (!m_open)
        return 0;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT id FROM messages WHERE network = ? AND buffer_key = ? AND ts = ? AND sender = ?"
                             " AND COALESCE(raw, text) = ? ORDER BY id DESC LIMIT 1"));
    q.bindValue(0, network);
    q.bindValue(1, buffer.toLower());
    q.bindValue(2, time.toMSecsSinceEpoch());
    q.bindValue(3, sender);
    q.bindValue(4, text.isNull() ? QStringLiteral("") : text);
    if (!q.exec()) {
        m_error = q.lastError().text();
        return 0;
    }
    return q.next() ? q.value(0).toLongLong() : 0;
}

namespace {

// The condition of a range on the lines of `messages m`, and its values
QString rangeCondition(const LogRange &range, QVariantList &values)
{
    values = {range.network, range.buffer.toLower(),
              range.from.isValid() ? range.from.toMSecsSinceEpoch() : std::numeric_limits<qint64>::min(),
              range.to.isValid() ? range.to.toMSecsSinceEpoch() : std::numeric_limits<qint64>::max()};
    QString where = QStringLiteral("m.network = ? AND m.buffer_key = ? AND m.ts >= ? AND m.ts < ?");
    if (!range.arrivals) {
        where += QStringLiteral(" AND m.kind NOT IN (%1, %2, %3, %4, %5, %6)")
                     .arg(LogKind::Join)
                     .arg(LogKind::Part)
                     .arg(LogKind::Quit)
                     .arg(LogKind::Nick)
                     .arg(LogKind::Netsplit)
                     .arg(LogKind::Netjoin);
    }
    return where;
}

} // namespace

QList<LogConversation> LogStore::conversations() const
{
    QList<LogConversation> out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    // Counted on the index (network, buffer_key, ts); the name as last written
    if (!q.exec(QStringLiteral(
            "SELECT g.network, g.lines, g.first, g.last,"
            " (SELECT m.buffer FROM messages m WHERE m.network = g.network AND m.buffer_key = g.buffer_key"
            "  ORDER BY m.ts DESC LIMIT 1)"
            " FROM (SELECT network, buffer_key, COUNT(*) AS lines, MIN(ts) AS first, MAX(ts) AS last"
            "  FROM messages GROUP BY network, buffer_key) g"
            " WHERE g.buffer_key <> '*' ORDER BY g.network, g.buffer_key"))) {
        m_error = q.lastError().text();
        return out;
    }
    while (q.next()) {
        LogConversation c;
        c.network = q.value(0).toString();
        c.lines = q.value(1).toLongLong();
        c.first = QDateTime::fromMSecsSinceEpoch(q.value(2).toLongLong());
        c.last = QDateTime::fromMSecsSinceEpoch(q.value(3).toLongLong());
        c.buffer = q.value(4).toString();
        out << c;
    }
    return out;
}

LogSpan LogStore::span(const LogRange &range) const
{
    LogSpan out;
    if (!m_open)
        return out;
    QVariantList values;
    const QString where = rangeCondition(range, values);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT COUNT(*), MIN(m.ts), MAX(m.ts) FROM messages m WHERE ") + where);
    for (int i = 0; i < values.size(); ++i)
        q.bindValue(i, values.at(i));
    if (!q.exec() || !q.next()) {
        m_error = q.lastError().text();
        return out;
    }
    out.lines = q.value(0).toLongLong();
    if (out.lines > 0) {
        out.first = QDateTime::fromMSecsSinceEpoch(q.value(1).toLongLong());
        out.last = QDateTime::fromMSecsSinceEpoch(q.value(2).toLongLong());
    }
    return out;
}

bool LogStore::forEach(const LogRange &range, const std::function<bool(const LogEntry &)> &each) const
{
    if (!m_open) {
        m_error = QStringLiteral("The log database is not open");
        return false;
    }
    QVariantList values;
    const QString where = rangeCondition(range, values);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE %2 ORDER BY m.ts, m.id").arg(kColumns, where));
    for (int i = 0; i < values.size(); ++i)
        q.bindValue(i, values.at(i));
    if (!q.exec()) {
        m_error = q.lastError().text();
        return false;
    }
    while (q.next()) {
        if (!each(readEntry(q)))
            break;
    }
    return true;
}

QDateTime LogStore::firstTime(const QString &network, const QString &buffer, int origin) const
{
    if (!m_open)
        return {};
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT ts FROM messages WHERE network = ? AND buffer_key = ? AND origin = ?"
                             " ORDER BY ts LIMIT 1"));
    q.bindValue(0, network);
    q.bindValue(1, buffer.toLower());
    q.bindValue(2, origin);
    if (!q.exec()) {
        m_error = q.lastError().text();
        return {};
    }
    return q.next() ? QDateTime::fromMSecsSinceEpoch(q.value(0).toLongLong()) : QDateTime();
}

qint64 LogStore::count(int origin) const
{
    if (!m_open)
        return 0;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM messages WHERE origin = ?"));
    q.bindValue(0, origin);
    return q.exec() && q.next() ? q.value(0).toLongLong() : 0;
}

qint64 LogStore::removeOrigin(int origin, const QString &metaPrefix)
{
    if (!m_open)
        return -1;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    if (!db.transaction()) {
        m_error = db.lastError().text();
        return -1;
    }
    // The index of an external content table is told what to remove
    // (the rows that append() indexed) before the rows go away
    bool ok = !m_fts
              || exec(QStringLiteral("INSERT INTO messages_fts(messages_fts, rowid, text)"
                                     " SELECT 'delete', id, text FROM messages"
                                     " WHERE origin = ? AND searchable = 1 AND text <> ''"),
                      {origin});
    qint64 removed = 0;
    if (ok) {
        QSqlQuery remove(db);
        remove.prepare(QStringLiteral("DELETE FROM messages WHERE origin = ?"));
        remove.bindValue(0, origin);
        ok = remove.exec();
        if (ok)
            removed = remove.numRowsAffected();
        else
            m_error = remove.lastError().text();
    }
    if (ok && !metaPrefix.isEmpty())
        ok = exec(QStringLiteral("DELETE FROM meta WHERE substr(key, 1, length(?)) = ?"), {metaPrefix, metaPrefix});
    if (ok && !db.commit()) {
        m_error = db.lastError().text();
        ok = false;
    }
    if (!ok) {
        db.rollback();
        return -1;
    }
    return removed;
}

void LogStore::checkpoint()
{
    if (m_open)
        exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
}

QString LogStore::metaValue(const QString &key) const
{
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT value FROM meta WHERE key = ?"));
    q.bindValue(0, key);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return {};
}

bool LogStore::setMetaValue(const QString &key, const QString &value) const
{
    return exec(QStringLiteral("INSERT OR REPLACE INTO meta(key, value) VALUES (?, ?)"), {key, value});
}
