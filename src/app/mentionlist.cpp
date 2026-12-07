// SPDX-License-Identifier: GPL-3.0-or-later
#include "mentionlist.h"

#include "buffer.h"
#include "ircformatter.h"
#include "ircsession.h"
#include "messagelog.h"

#include <algorithm>

MentionList::MentionList(MessageLog *log, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_results(new SearchResultModel(this))
    , m_context(new MessageModel(this))
{
    if (m_log) {
        connect(m_log, &MessageLog::forUserLoaded, this, &MentionList::onLoaded);
        connect(m_log, &MessageLog::aroundLoaded, this, &MentionList::onAroundLoaded);
    }
}

void MentionList::load()
{
    if (m_loaded || !m_log)
        return;
    m_loaded = true;
    m_loadRequest = m_log->requestForUser(Loaded);
    emit loadingChanged();
}

QString MentionList::keyOf(const LogEntry &entry)
{
    return entry.network + u'\n' + entry.buffer.toLower() + u'\n' + QString::number(entry.time.toMSecsSinceEpoch())
           + u'\n' + entry.sender + u'\n' + entry.text;
}

SearchResultModel::Row MentionList::rowOf(const LogEntry &entry) const
{
    SearchResultModel::Row row;
    row.entry = entry;
    const QString name = m_networkNamer ? m_networkNamer(entry.network) : QString();
    row.networkLabel = name.isEmpty() ? entry.network : name;
    row.bufferLabel = entry.buffer == IrcSession::serverLogName() ? row.networkLabel : entry.buffer;
    row.marked = IrcFormatter::strip(entry.text);
    return row;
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

void MentionList::show(int row)
{
    const SearchResultModel::Row *r = m_results->rowAt(row);
    if (!r)
        return;
    const LogEntry entry = r->entry;
    Buffer *buffer = m_bufferFinder ? m_bufferFinder(entry.network, entry.buffer) : nullptr;
    if (buffer && buffer->messages()->rowOfLine(entry.time, entry.sender, entry.text) >= 0) {
        closeContext();
        emit lineRequested(buffer, entry.time, entry.sender, entry.text);
        return;
    }
    if (!m_log) {
        // Nothing else has it: its conversation
        closeContext();
        emit openRequested(entry.network, entry.buffer);
        return;
    }
    m_contextTime = entry.time;
    m_contextSender = entry.sender;
    m_contextText = entry.text;
    m_contextRequest = m_log->requestAroundLine(entry.network, entry.buffer, entry.time, entry.sender, entry.text,
                                                LogSearch::ContextLines, LogSearch::ContextLines);
    m_contextOpen = true;
    m_contextRow = -1;
    m_contextTitle = r->bufferLabel == r->networkLabel ? r->networkLabel
                                                       : QStringLiteral("%1 — %2").arg(r->bufferLabel, r->networkLabel);
    m_context->clear();
    emit contextChanged();
}

void MentionList::closeContext()
{
    if (!m_contextOpen)
        return;
    m_contextOpen = false;
    m_contextRequest = 0;
    m_contextRow = -1;
    m_context->clear();
    emit contextChanged();
}

void MentionList::onAroundLoaded(int requestId, const QList<LogEntry> &entries)
{
    if (requestId != m_contextRequest)
        return;
    m_context->clear();
    for (const LogEntry &e : entries) {
        m_context->append(LogSearch::contextLine(e));
        // The newest of the same time, sender and text, as found in the logs
        const bool spoken = e.kind == LogKind::Message || e.kind == LogKind::Action || e.kind == LogKind::Notice;
        if (spoken && e.time == m_contextTime && e.sender == m_contextSender && e.text == m_contextText)
            m_contextRow = m_context->count() - 1;
    }
    emit contextChanged();
}

void MentionList::openConversation(int row)
{
    if (const SearchResultModel::Row *r = m_results->rowAt(row))
        emit openRequested(r->entry.network, r->entry.buffer);
}
