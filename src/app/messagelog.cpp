// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagelog.h"

#include <QSaveFile>
#include <QThread>
#include <QTimer>

namespace {
constexpr int kFlushDelayMs = 500;
constexpr int kMaxPending = 500;
} // namespace

// Lives in the log thread
class LogWorker : public QObject
{
public:
    LogStore store;

    bool start(const QString &path)
    {
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        m_timer->setInterval(kFlushDelayMs);
        connect(m_timer, &QTimer::timeout, this, [this] { flush(); });
        const bool ok = store.open(path);
        if (!ok)
            qWarning("adIRC: cannot open the log database %s: %s", qPrintable(path), qPrintable(store.lastError()));
        return ok;
    }

    void add(const LogEntry &entry)
    {
        m_pending.append(entry);
        if (m_pending.size() >= kMaxPending)
            flush();
        else if (m_timer && !m_timer->isActive())
            m_timer->start();
    }

    // The message is written first, if it waits
    void setReactions(const QString &network, const QString &buffer, const QDateTime &time, const QString &msgid,
                      const QString &reactions)
    {
        flush();
        if (store.isOpen() && !store.setReactions(network, buffer, time, msgid, reactions))
            qWarning("adIRC: cannot write to the log database: %s", qPrintable(store.lastError()));
    }

    // The message is written first, if it waits
    void redact(const QString &network, const QString &buffer, const QString &msgid, const QString &by,
                const QString &reason)
    {
        flush();
        if (store.isOpen() && !store.redact(network, buffer, msgid, by, reason))
            qWarning("adIRC: cannot write to the log database: %s", qPrintable(store.lastError()));
    }

    // Queries see everything appended before them
    void flush()
    {
        if (m_timer)
            m_timer->stop();
        if (m_pending.isEmpty())
            return;
        if (store.isOpen() && !store.append(m_pending))
            qWarning("adIRC: cannot write to the log database: %s", qPrintable(store.lastError()));
        m_pending.clear();
    }

    void stop()
    {
        flush();
        store.close();
        delete m_timer;
        m_timer = nullptr;
    }

private:
    QList<LogEntry> m_pending;
    QTimer *m_timer = nullptr;
};

MessageLog::MessageLog(const QString &path, QObject *parent)
    : QObject(parent)
    , m_path(path)
    , m_thread(new QThread(this))
    , m_worker(new LogWorker)
{
    m_thread->setObjectName(QStringLiteral("adIRC logs"));
    m_worker->moveToThread(m_thread);
    m_thread->start(QThread::LowPriority);

    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, path] {
        const bool ok = worker->start(path);
        const bool fullText = worker->store.hasFullTextSearch();
        QMetaObject::invokeMethod(this, [this, ok, fullText] {
            m_ready = ok;
            m_fullText = fullText;
            emit readyChanged();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

MessageLog::~MessageLog()
{
    // Write what is pending and close the database before the thread ends
    QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->stop(); }, Qt::BlockingQueuedConnection);
    m_thread->quit();
    m_thread->wait();
    delete m_worker;
}

void MessageLog::append(const LogEntry &entry)
{
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, entry] { worker->add(entry); }, Qt::QueuedConnection);
}

void MessageLog::setReactions(const QString &network, const QString &buffer, const QDateTime &time,
                              const QString &msgid, const QString &reactions)
{
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, network, buffer, time, msgid, reactions] {
        worker->setReactions(network, buffer, time, msgid, reactions);
    }, Qt::QueuedConnection);
}

void MessageLog::redact(const QString &network, const QString &buffer, const QString &msgid, const QString &by,
                        const QString &reason)
{
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, network, buffer, msgid, by, reason] {
        worker->redact(network, buffer, msgid, by, reason);
    }, Qt::QueuedConnection);
}

int MessageLog::requestRecent(const QString &network, const QString &buffer, int limit)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, network, buffer, limit] {
        worker->flush();
        const QList<LogEntry> entries = worker->store.recent(network, buffer, limit);
        QMetaObject::invokeMethod(this, [this, id, entries] { emit recentLoaded(id, entries); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestSearch(const LogSearchQuery &query)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, query] {
        worker->flush();
        const QList<LogHit> hits = worker->store.search(query);
        QMetaObject::invokeMethod(this, [this, id, hits] { emit searchFinished(id, hits); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestLastSeen(const QString &network)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, network] {
        worker->flush();
        const QDateTime time = worker->store.lastSeen(network);
        QMetaObject::invokeMethod(this, [this, id, time] { emit lastSeenLoaded(id, time); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestForUser(int limit)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, limit] {
        worker->flush();
        const QList<LogEntry> entries = worker->store.forUser(limit);
        QMetaObject::invokeMethod(this, [this, id, entries] { emit forUserLoaded(id, entries); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestWithLinks(const QString &network, const QString &buffer, int limit)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, network, buffer, limit] {
        worker->flush();
        const QList<LogEntry> entries = worker->store.withLinks(network, buffer, limit);
        QMetaObject::invokeMethod(this, [this, id, entries] { emit withLinksLoaded(id, entries); },
                                  Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestAroundLine(const QString &network, const QString &buffer, const QDateTime &time,
                                  const QString &sender, const QString &text, int before, int after)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, network, buffer, time, sender, text, before,
                                         after] {
        worker->flush();
        const qint64 line = worker->store.lineId(network, buffer, time, sender, text);
        const QList<LogEntry> entries = line ? worker->store.around(line, before, after) : QList<LogEntry>();
        QMetaObject::invokeMethod(this, [this, id, entries] { emit aroundLoaded(id, entries); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestAround(qint64 entryId, int before, int after)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, entryId, before, after] {
        worker->flush();
        const QList<LogEntry> entries = worker->store.around(entryId, before, after);
        QMetaObject::invokeMethod(this, [this, id, entries] { emit aroundLoaded(id, entries); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestConversations()
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id] {
        worker->flush();
        const QList<LogConversation> conversations = worker->store.conversations();
        QMetaObject::invokeMethod(this, [this, id, conversations] { emit conversationsLoaded(id, conversations); },
                                  Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestSpan(const LogRange &range)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, range] {
        worker->flush();
        const LogSpan span = worker->store.span(range);
        QMetaObject::invokeMethod(this, [this, id, span] { emit spanLoaded(id, span); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}

int MessageLog::requestExport(const LogRange &range, const LogExport::Options &options, const QString &path)
{
    const int id = ++m_lastRequest;
    QMetaObject::invokeMethod(m_worker, [this, worker = m_worker, id, range, options, path] {
        worker->flush();
        qint64 lines = 0;
        QString error;
        // Written beside, then put in the place of the file there
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            error = file.errorString();
        } else {
            LogExport::Writer writer(&file, options);
            const LogSpan span = worker->store.span(range);
            writer.begin(span.first, span.last);
            const bool read = worker->store.forEach(range, [&writer](const LogEntry &e) {
                writer.add(e);
                return true;
            });
            const bool written = writer.end();
            lines = writer.lines();
            if (!read) {
                error = worker->store.lastError();
                file.cancelWriting();
            } else if (!written || !file.commit()) {
                error = file.errorString();
            }
        }
        QMetaObject::invokeMethod(this, [this, id, lines, error] { emit exportFinished(id, lines, error); },
                                  Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    return id;
}
