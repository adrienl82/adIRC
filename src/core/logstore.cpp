// SPDX-License-Identifier: GPL-3.0-or-later
#include "logstore.h"

#include "ircformatter.h"

#include <QAtomicInt>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include <algorithm>

namespace {

constexpr int kSchemaVersion = 1;

QAtomicInt s_connectionId;

const QString kColumns = QStringLiteral(
    "m.id, m.network, m.buffer, m.ts, m.kind, m.sender, COALESCE(m.raw, m.text), m.self, m.highlight, m.searchable");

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
                               " searchable INTEGER NOT NULL DEFAULT 1)"))
        && exec(QStringLiteral("CREATE INDEX IF NOT EXISTS messages_by_buffer ON messages(network, buffer_key)"));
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

bool LogStore::append(const QList<LogEntry> &entries)
{
    if (!m_open)
        return false;
    if (entries.isEmpty())
        return true;

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    if (!db.transaction()) {
        m_error = db.lastError().text();
        return false;
    }

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO messages(network, buffer, buffer_key, ts, kind, sender, text, raw, self, highlight, searchable)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    QSqlQuery index(db);
    if (m_fts)
        index.prepare(QStringLiteral("INSERT INTO messages_fts(rowid, text) VALUES (?, ?)"));

    bool ok = true;
    for (const LogEntry &e : entries) {
        const QString plain = IrcFormatter::strip(e.text);
        const QDateTime time = e.time.isValid() ? e.time : QDateTime::currentDateTime();
        insert.bindValue(0, e.network);
        insert.bindValue(1, e.buffer);
        insert.bindValue(2, e.buffer.toLower());
        insert.bindValue(3, time.toMSecsSinceEpoch());
        insert.bindValue(4, e.kind);
        insert.bindValue(5, e.sender);
        insert.bindValue(6, plain);
        insert.bindValue(7, plain == e.text ? QVariant(QMetaType::fromType<QString>()) : QVariant(e.text));
        insert.bindValue(8, e.self ? 1 : 0);
        insert.bindValue(9, e.highlight ? 1 : 0);
        insert.bindValue(10, e.searchable ? 1 : 0);
        if (!insert.exec()) {
            m_error = insert.lastError().text();
            ok = false;
            break;
        }
        if (m_fts && e.searchable && !plain.isEmpty()) {
            index.bindValue(0, insert.lastInsertId());
            index.bindValue(1, plain);
            if (!index.exec()) {
                m_error = index.lastError().text();
                ok = false;
                break;
            }
        }
    }

    if (ok)
        ok = db.commit();
    else
        db.rollback();
    return ok;
}

QList<LogEntry> LogStore::recent(const QString &network, const QString &buffer, int limit) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ?"
                             " ORDER BY m.id DESC LIMIT ?")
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

QList<LogEntry> LogStore::around(qint64 id, int before, int after) const
{
    QList<LogEntry> out;
    if (!m_open)
        return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);

    QSqlQuery target(db);
    target.prepare(QStringLiteral("SELECT network, buffer_key FROM messages WHERE id = ?"));
    target.bindValue(0, id);
    if (!target.exec() || !target.next())
        return out;
    const QString network = target.value(0).toString();
    const QString bufferKey = target.value(1).toString();

    QSqlQuery older(db);
    older.setForwardOnly(true);
    older.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ? AND m.id < ?"
                                 " ORDER BY m.id DESC LIMIT ?")
                      .arg(kColumns));
    older.bindValue(0, network);
    older.bindValue(1, bufferKey);
    older.bindValue(2, id);
    older.bindValue(3, before);
    if (older.exec()) {
        while (older.next())
            out.prepend(readEntry(older));
    }

    QSqlQuery newer(db);
    newer.setForwardOnly(true);
    newer.prepare(QStringLiteral("SELECT %1 FROM messages m WHERE m.network = ? AND m.buffer_key = ? AND m.id >= ?"
                                 " ORDER BY m.id ASC LIMIT ?")
                      .arg(kColumns));
    newer.bindValue(0, network);
    newer.bindValue(1, bufferKey);
    newer.bindValue(2, id);
    newer.bindValue(3, after + 1);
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
    QString sql;
    QVariantList values;
    if (useFts) {
        sql = QStringLiteral("SELECT %1, highlight(messages_fts, 0, char(1), char(2))"
                             " FROM messages_fts JOIN messages m ON m.id = messages_fts.rowid"
                             " WHERE messages_fts MATCH ?")
                  .arg(kColumns);
        values << ftsExpression(p);
    } else {
        sql = QStringLiteral("SELECT %1, m.text FROM messages m WHERE m.searchable = 1").arg(kColumns);
        for (const QString &needle : needles) {
            sql += QStringLiteral(" AND m.text LIKE ? ESCAPE '\\'");
            values << likePattern(needle);
        }
    }
    if (!query.network.isEmpty()) {
        sql += QStringLiteral(" AND m.network = ?");
        values << query.network;
    }
    if (!query.buffer.isEmpty()) {
        sql += QStringLiteral(" AND m.buffer_key = ?");
        values << query.buffer.toLower();
    }
    if (!p.from.isEmpty()) {
        sql += QStringLiteral(" AND m.sender = ? COLLATE NOCASE");
        values << p.from;
    }
    sql += useFts ? QStringLiteral(" ORDER BY messages_fts.rowid DESC LIMIT ?")
                  : QStringLiteral(" ORDER BY m.id DESC LIMIT ?");
    values << query.limit;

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
        const QString text = q.value(10).toString();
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

QString LogStore::metaValue(const QString &key) const
{
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT value FROM meta WHERE key = ?"));
    q.bindValue(0, key);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return {};
}

void LogStore::setMetaValue(const QString &key, const QString &value) const
{
    exec(QStringLiteral("INSERT OR REPLACE INTO meta(key, value) VALUES (?, ?)"), {key, value});
}
