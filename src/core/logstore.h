// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariant>

#include <functional>

// The kinds of line that are stored (MessageModel::Kind has the same values)
namespace LogKind {
enum : int { Message, Action, Notice, Join, Part, Quit, Nick, Kick, Mode, Topic, Netsplit = 15, Netjoin };
}

// Where a line comes from
namespace LogOrigin {
enum : int {
    Live,    // logged by adIRC
    HexChat, // imported from HexChat's logs
};
}

// One line of a conversation as stored in the log database.
struct LogEntry
{
    qint64 id = 0;
    QString network;  // stable network key (the configured server host)
    QString buffer;   // channel or nick, as displayed
    QDateTime time;
    int kind = 0;     // LogKind
    QString sender;
    QString text;     // raw text, IRC formatting codes included
    bool self = false;
    bool highlight = false;
    bool searchable = true; // indexed for full-text search
    int origin = LogOrigin::Live; // written only
    // The server's id of the message (IRCv3 msgid), the id of the message it
    // answers (IRCv3 +reply), the reactions to it (as MessageModel writes
    // them): empty when it has none
    QString msgid;
    QString replyTo;
    QString reactions;
    // Deleted (IRCv3 draft/message-redaction): its text is gone. Who
    // deleted it (empty when unknown) and why (empty: no reason given).
    bool redacted = false;
    QString redactedBy;
    QString redactReason;
};

// A search result: the entry plus its plain text with the matches
// wrapped in LogStore::MatchStart / LogStore::MatchEnd.
struct LogHit
{
    LogEntry entry;
    QString marked;
};

// Some lines of a conversation: those of a period, and of these kinds
struct LogRange
{
    QString network;
    QString buffer;
    QDateTime from; // included; invalid: from the first line
    QDateTime to;   // excluded; invalid: to the last line
    // The arrivals, departures and nick changes (Join, Part, Quit, Nick,
    // Netsplit, Netjoin): the other kinds always
    bool arrivals = true;
};

// How many lines a range holds, and the times of the first and the last
struct LogSpan
{
    qint64 lines = 0;
    QDateTime first;
    QDateTime last;
};

// A conversation of the logs: its network, its name, its lines
struct LogConversation
{
    QString network;
    QString buffer;
    qint64 lines = 0;
    QDateTime first;
    QDateTime last;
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
//
// Lines are ordered by their time, not by insertion: imported history can
// be added after newer lines.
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

    // Writes the entries and the meta values in one transaction
    bool append(const QList<LogEntry> &entries, const QHash<QString, QString> &meta = {});

    // The reactions to a message logged (LogEntry::reactions), found by its
    // id and its time; empty: none
    bool setReactions(const QString &network, const QString &buffer, const QDateTime &time, const QString &msgid,
                      const QString &reactions);
    // A message of a conversation deleted (IRCv3 draft/message-redaction),
    // found by its id: its text and its reactions are forgotten, it is no
    // longer found by a search; who deleted it and why are kept
    bool redact(const QString &network, const QString &buffer, const QString &msgid, const QString &by,
                const QString &reason);

    // Last `limit` entries of a buffer, oldest first
    QList<LogEntry> recent(const QString &network, const QString &buffer, int limit) const;
    // The newest `limit` messages, actions and notices of a buffer that may
    // hold a link (an address with "://" or "www."), not deleted. Newest
    // first.
    QList<LogEntry> withLinks(const QString &network, const QString &buffer, int limit) const;

    // The entry `id` surrounded by its neighbours in the same buffer, oldest first
    QList<LogEntry> around(qint64 id, int before, int after) const;

    // Most recent matches first
    QList<LogHit> search(const LogSearchQuery &query) const;

    // The newest `limit` lines meant for the user that adIRC logged
    // (LogOrigin::Live): the messages, actions and notices of others that
    // mention them, and those of the private conversations. Newest first.
    QList<LogEntry> forUser(int limit) const;

    // The id of the line `sender` said at `time` in a conversation, its raw
    // text `text` (the newest of them), 0 when there is none
    qint64 lineId(const QString &network, const QString &buffer, const QDateTime &time, const QString &sender,
                  const QString &text) const;

    // The conversations logged, the servers' consoles left out, by network
    // then by name
    QList<LogConversation> conversations() const;

    // The lines of a range, and when they start and end
    LogSpan span(const LogRange &range) const;

    // Each line of a range, oldest first, until `each` returns false. False
    // when the database cannot be read (lastError()).
    bool forEach(const LogRange &range, const std::function<bool(const LogEntry &)> &each) const;

    // Time of the oldest line of a buffer that comes from `origin`, invalid when there is none
    QDateTime firstTime(const QString &network, const QString &buffer, int origin) const;

    // Time of the newest line adIRC logged on a network (LogOrigin::Live),
    // whatever the order they were written in: what was said after it was
    // missed. Kept by append(); invalid when there is none.
    QDateTime lastSeen(const QString &network) const;

    // Number of lines that come from `origin`
    qint64 count(int origin) const;

    // Deletes every line that comes from `origin` and the meta values whose
    // key starts with `metaPrefix`; returns the number of lines deleted, -1 on error
    qint64 removeOrigin(int origin, const QString &metaPrefix);

    QString metaValue(const QString &key) const;
    bool setMetaValue(const QString &key, const QString &value) const;

    // Moves the write-ahead log into the database and truncates it
    void checkpoint();

private:
    bool exec(const QString &sql, const QVariantList &values = {}) const;
    bool migrate();
    void syncFullTextIndex();
    // lastSeen() in milliseconds, -1 when there is none
    qint64 lastSeenMs(const QString &network) const;
    bool noteSeen(const QString &network, qint64 ms) const;

    QString m_connection;
    bool m_open = false;
    bool m_fts = false;
    mutable QString m_error;
    // The networks whose lastSeen() was there before this connection wrote to it
    mutable QSet<QString> m_seenChecked;
};
