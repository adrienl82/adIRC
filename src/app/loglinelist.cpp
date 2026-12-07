// SPDX-License-Identifier: GPL-3.0-or-later
#include "loglinelist.h"

#include "buffer.h"
#include "ircformatter.h"
#include "ircsession.h"
#include "messagelog.h"

LogLineList::LogLineList(MessageLog *log, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_results(new SearchResultModel(this))
    , m_context(new MessageModel(this))
{
    if (m_log)
        connect(m_log, &MessageLog::aroundLoaded, this, &LogLineList::onAroundLoaded);
}

QString LogLineList::keyOf(const LogEntry &entry)
{
    return entry.network + u'\n' + entry.buffer.toLower() + u'\n' + QString::number(entry.time.toMSecsSinceEpoch())
           + u'\n' + entry.sender + u'\n' + entry.text;
}

SearchResultModel::Row LogLineList::rowOf(const LogEntry &entry) const
{
    SearchResultModel::Row row;
    row.entry = entry;
    const QString name = m_networkNamer ? m_networkNamer(entry.network) : QString();
    row.networkLabel = name.isEmpty() ? entry.network : name;
    row.bufferLabel = entry.buffer == IrcSession::serverLogName() ? row.networkLabel : entry.buffer;
    row.marked = IrcFormatter::strip(entry.text);
    return row;
}

void LogLineList::show(int row)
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

void LogLineList::closeContext()
{
    if (!m_contextOpen)
        return;
    m_contextOpen = false;
    m_contextRequest = 0;
    m_contextRow = -1;
    m_context->clear();
    emit contextChanged();
}

void LogLineList::onAroundLoaded(int requestId, const QList<LogEntry> &entries)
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

void LogLineList::openConversation(int row)
{
    if (const SearchResultModel::Row *r = m_results->rowAt(row))
        emit openRequested(r->entry.network, r->entry.buffer);
}
