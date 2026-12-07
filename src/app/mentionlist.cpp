// SPDX-License-Identifier: GPL-3.0-or-later
#include "mentionlist.h"

#include "buffer.h"
#include "ircsession.h"
#include "messagelog.h"

#include <algorithm>

MentionList::MentionList(MessageLog *log, QObject *parent)
    : LogLineList(log, parent)
{
    if (m_log)
        connect(m_log, &MessageLog::forUserLoaded, this, &MentionList::onLoaded);
}

void MentionList::load()
{
    if (m_loaded || !m_log)
        return;
    m_loaded = true;
    m_loadRequest = m_log->requestForUser(Loaded);
    emit loadingChanged();
}

void MentionList::onLoaded(int requestId, const QList<LogEntry> &entries)
{
    if (requestId != m_loadRequest)
        return;
    m_loadRequest = 0;
    // Those that came meanwhile stay, without what the logs have of them
    QList<SearchResultModel::Row> rows;
    rows.reserve(m_results->count() + entries.size());
    for (int r = 0; r < m_results->count(); ++r)
        rows << *m_results->rowAt(r);
    for (const LogEntry &e : entries) {
        const QString key = keyOf(e);
        if (m_keys.contains(key))
            continue;
        m_keys.insert(key);
        rows << rowOf(e);
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const SearchResultModel::Row &a, const SearchResultModel::Row &b) {
                         return a.entry.time > b.entry.time;
                     });
    while (rows.size() > Kept)
        m_keys.remove(keyOf(rows.takeLast().entry));
    m_results->setRows(std::move(rows));
    emit loadingChanged();
}

void MentionList::add(const QString &network, const Buffer *buffer, const MessageLine &line)
{
    if (!buffer || !Buffer::isForUser(line, buffer->type() == Buffer::Query))
        return;
    LogEntry e;
    e.network = network;
    e.buffer = IrcSession::logName(buffer);
    e.time = line.time;
    e.kind = line.kind;
    e.sender = line.sender;
    e.text = line.text;
    e.highlight = line.highlight;
    e.msgid = line.msgid;
    const QString key = keyOf(e);
    if (m_keys.contains(key))
        return;
    m_keys.insert(key);

    // In its place by time (the history of a bouncer comes late), before
    // those of the same time
    int at = 0;
    while (at < m_results->count() && m_results->rowAt(at)->entry.time > e.time)
        ++at;
    m_results->insert(at, rowOf(e));
    for (int r = Kept; r < m_results->count(); ++r)
        m_keys.remove(keyOf(m_results->rowAt(r)->entry));
    m_results->truncate(Kept);
}

void MentionList::remove(const QString &network, const QString &conversation, const QString &msgid)
{
    if (conversation.isEmpty() || msgid.isEmpty())
        return;
    const QString name = conversation.toLower();
    for (int r = m_results->count() - 1; r >= 0; --r) {
        const LogEntry &e = m_results->rowAt(r)->entry;
        if (e.msgid == msgid && e.network == network && e.buffer.toLower() == name) {
            m_keys.remove(keyOf(e));
            m_results->remove(r);
        }
    }
}
