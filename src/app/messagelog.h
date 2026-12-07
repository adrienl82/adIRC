// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logexport.h"
#include "logstore.h"

#include <QObject>

class QThread;
class LogWorker;

// Asynchronous front-end of the log database: every SQLite access happens
// in a worker thread. Lines are written in batches; each request returns an
// id that comes back with its result signal.
class MessageLog : public QObject
{
    Q_OBJECT

public:
    explicit MessageLog(const QString &path, QObject *parent = nullptr);
    ~MessageLog() override;

    QString path() const { return m_path; }
    bool isReady() const { return m_ready; }
    bool hasFullTextSearch() const { return m_fullText; }

    void append(const LogEntry &entry);
    // The reactions to a message logged (LogStore::setReactions), after the
    // lines appended before
    void setReactions(const QString &network, const QString &buffer, const QDateTime &time, const QString &msgid,
                      const QString &reactions);
    // A message deleted (LogStore::redact), after the lines appended before
    void redact(const QString &network, const QString &buffer, const QString &msgid, const QString &by,
                const QString &reason);

    int requestRecent(const QString &network, const QString &buffer, int limit);
    int requestSearch(const LogSearchQuery &query);
    int requestAround(qint64 id, int before, int after);
    // The time of the newest line logged on a network (LogStore::lastSeen)
    int requestLastSeen(const QString &network);
    // The newest lines meant for the user (LogStore::forUser)
    int requestForUser(int limit);
    // The newest lines of a conversation that may hold a link
    // (LogStore::withLinks)
    int requestWithLinks(const QString &network, const QString &buffer, int limit);
    // The line `sender` said at `time` in a conversation (LogStore::lineId),
    // surrounded by its neighbours (LogStore::around): told by aroundLoaded
    int requestAroundLine(const QString &network, const QString &buffer, const QDateTime &time,
                          const QString &sender, const QString &text, int before, int after);
    // The conversations logged (LogStore::conversations)
    int requestConversations();
    // How many lines a range holds (LogStore::span)
    int requestSpan(const LogRange &range);
    // The lines of a range written to the file `path` (LogExport), which
    // takes the place of the one there once all is written: told by
    // exportFinished, with the lines written, or why it failed
    int requestExport(const LogRange &range, const LogExport::Options &options, const QString &path);

signals:
    void readyChanged();
    void recentLoaded(int requestId, const QList<LogEntry> &entries);
    void searchFinished(int requestId, const QList<LogHit> &hits);
    void aroundLoaded(int requestId, const QList<LogEntry> &entries);
    void lastSeenLoaded(int requestId, const QDateTime &time);
    void forUserLoaded(int requestId, const QList<LogEntry> &entries);
    void withLinksLoaded(int requestId, const QList<LogEntry> &entries);
    void conversationsLoaded(int requestId, const QList<LogConversation> &conversations);
    void spanLoaded(int requestId, const LogSpan &span);
    void exportFinished(int requestId, qint64 lines, const QString &error);

private:
    QString m_path;
    QThread *m_thread;
    LogWorker *m_worker;
    int m_lastRequest = 0;
    bool m_ready = false;
    bool m_fullText = false;
};
