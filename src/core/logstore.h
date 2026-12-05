// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QVariant>

// One line of a conversation as stored in the log database.
struct LogEntry
{
    qint64 id = 0;
    QString network;  // stable network key (the configured server host)
    QString buffer;   // channel or nick, as displayed
    QDateTime time;
    int kind = 0;     // MessageModel::Kind
    QString sender;
    QString text;     // raw text, IRC formatting codes included
    bool self = false;
    bool highlight = false;
    bool searchable = true; // indexed for full-text search
};

// A search result: the entry plus its plain text with the matches
// wrapped in LogStore::MatchStart / LogStore::MatchEnd.
struct LogHit
{
    LogEntry entry;
    QString marked;
};

struct LogSearchQuery
{
    QString text;    // words, "exact phrase", from:nick
    QString network; // empty: every network
    QString buffer;  // empty: every buffer
    int limit = 200;
};

// SQLite log storage with FTS5 full-text search (LIKE fallback when FTS5 is
// not available). Not thread-safe: create, use and destroy it in one thread.
class LogStore
{
public:
    static constexpr char16_t MatchStart = u'\x01';
    static constexpr char16_t MatchEnd = u'\x02';

    LogStore();
    ~LogStore();
    LogStore(const LogStore &) = delete;
    LogStore &operator=(const LogStore &) = delete;

    bool open(const QString &path, bool allowFullText = true);
    void close();
    bool isOpen() const { return m_open; }
    bool hasFullTextSearch() const { return m_fts; }
    QString lastError() const { return m_error; }

    bool append(const QList<LogEntry> &entries);

    // Last `limit` entries of a buffer, oldest first
    QList<LogEntry> recent(const QString &network, const QString &buffer, int limit) const;

    // The entry `id` surrounded by its neighbours in the same buffer, oldest first
    QList<LogEntry> around(qint64 id, int before, int after) const;

    // Most recent matches first
    QList<LogHit> search(const LogSearchQuery &query) const;

private:
    bool exec(const QString &sql, const QVariantList &values = {}) const;
    QString metaValue(const QString &key) const;
    void setMetaValue(const QString &key, const QString &value) const;
    void syncFullTextIndex();

    QString m_connection;
    bool m_open = false;
    bool m_fts = false;
    mutable QString m_error;
};
