// SPDX-License-Identifier: GPL-3.0-or-later
#include "linklist.h"

#include "buffer.h"
#include "ircformatter.h"
#include "ircsession.h"
#include "messagelog.h"

#include <algorithm>

namespace {

// The words of a message without its addresses: where the filter looks, so
// that a link is not found by another of the same message
QString withoutLinks(const QString &plain)
{
    QStringList words = plain.simplified().split(u' ', Qt::SkipEmptyParts);
    words.removeIf([](const QString &word) {
        return word.contains(QLatin1String("://")) || word.contains(QLatin1String("www."), Qt::CaseInsensitive);
    });
    return words.join(u' ');
}

} // namespace

LinkList::LinkList(MessageLog *log, QObject *parent)
    : LogLineList(log, parent)
{
    if (m_log)
        connect(m_log, &MessageLog::withLinksLoaded, this, &LinkList::onLoaded);
}

void LinkList::clear()
{
    closeContext();
    m_all.clear();
    m_keys.clear();
    m_network.clear();
    m_conversation.clear();
    const bool wasLoading = isLoading();
    m_loadRequest = 0; // what comes for another is not shown
    if (wasLoading)
        emit loadingChanged();
}

void LinkList::setBuffer(Buffer *buffer)
{
    // None (or the one closed): what was listed forgotten
    if (buffer && buffer == m_buffer)
        return;
    if (m_buffer)
        disconnect(m_buffer, nullptr, this, nullptr);
    clear();
    m_buffer = buffer;
    if (buffer) {
        // Closed: nothing to list
        connect(buffer, &QObject::destroyed, this, [this] { setBuffer(nullptr); });
        m_network = buffer->session() ? buffer->session()->logKey() : QString();
        m_conversation = IrcSession::logName(buffer);
        const MessageModel *model = buffer->messages();
        for (int r = model->count() - 1; r >= 0; --r) {
            const LogEntry e = entryOf(*model->lineAt(r));
            const QList<SearchResultModel::Row> rows = rowsOf(e);
            if (rows.isEmpty() || m_keys.contains(keyOf(e)))
                continue;
            m_keys.insert(keyOf(e));
            m_all += rows;
        }
        std::stable_sort(m_all.begin(), m_all.end(),
                         [](const SearchResultModel::Row &a, const SearchResultModel::Row &b) {
                             return a.entry.time > b.entry.time;
                         });
        if (m_all.size() > Kept)
            m_all.resize(Kept);
        if (m_log && !m_network.isEmpty()) {
            m_loadRequest = m_log->requestWithLinks(m_network, m_conversation, Loaded);
            emit loadingChanged();
        }
    }
    showRows();
    emit bufferChanged();
    emit totalChanged();
}

void LinkList::setFilter(const QString &filter)
{
    if (filter == m_filter)
        return;
    m_filter = filter;
    closeContext();
    showRows();
    emit filterChanged();
}

void LinkList::onLoaded(int requestId, const QList<LogEntry> &entries)
{
    if (requestId != m_loadRequest)
        return;
    m_loadRequest = 0;
    // With those of the lines here, each line once
    for (const LogEntry &e : entries) {
        const QString key = keyOf(e);
        if (m_keys.contains(key))
            continue;
        m_keys.insert(key);
        m_all += rowsOf(e);
    }
    std::stable_sort(m_all.begin(), m_all.end(),
                     [](const SearchResultModel::Row &a, const SearchResultModel::Row &b) {
                         return a.entry.time > b.entry.time;
                     });
    if (m_all.size() > Kept)
        m_all.resize(Kept);
    showRows();
    emit totalChanged();
    emit loadingChanged();
}

void LinkList::add(const Buffer *buffer, const MessageLine &line)
{
    if (!buffer || buffer != m_buffer)
        return;
    const LogEntry e = entryOf(line);
    const QList<SearchResultModel::Row> rows = rowsOf(e);
    const QString key = keyOf(e);
    if (rows.isEmpty() || m_keys.contains(key))
        return;
    m_keys.insert(key);
    // In its place by time (the history of a bouncer comes late), before
    // those of the same time; in the list shown, after those it shows
    // before
    int at = 0;
    int shownAt = 0;
    while (at < m_all.size() && m_all.at(at).entry.time > e.time) {
        if (matches(m_all.at(at)))
            ++shownAt;
        ++at;
    }
    for (const SearchResultModel::Row &row : rows) {
        m_all.insert(at++, row);
        if (matches(row))
            m_results->insert(shownAt++, row);
    }
    if (m_all.size() > Kept) {
        m_all.resize(Kept);
        m_results->truncate(int(std::count_if(m_all.cbegin(), m_all.cend(),
                                              [this](const SearchResultModel::Row &r) { return matches(r); })));
    }
    emit totalChanged();
}

void LinkList::remove(const QString &network, const QString &conversation, const QString &msgid)
{
    if (!m_buffer || msgid.isEmpty() || network != m_network
        || conversation.compare(m_conversation, Qt::CaseInsensitive) != 0)
        return;
    const auto before = m_all.size();
    m_all.removeIf([&msgid](const SearchResultModel::Row &r) { return r.entry.msgid == msgid; });
    if (m_all.size() == before)
        return;
    for (int r = m_results->count() - 1; r >= 0; --r) {
        if (m_results->rowAt(r)->entry.msgid == msgid)
            m_results->remove(r);
    }
    emit totalChanged();
}

LogEntry LinkList::entryOf(const MessageLine &line) const
{
    LogEntry e;
    e.network = m_network;
    e.buffer = m_conversation;
    e.time = line.time;
    e.kind = line.kind;
    e.sender = line.sender;
    e.text = line.text;
    e.self = line.self;
    e.highlight = line.highlight;
    e.msgid = line.msgid;
    e.redacted = line.redacted;
    return e;
}

QList<SearchResultModel::Row> LinkList::rowsOf(const LogEntry &entry) const
{
    QList<SearchResultModel::Row> rows;
    const bool said = entry.kind == LogKind::Message || entry.kind == LogKind::Action || entry.kind == LogKind::Notice;
    if (!said || entry.redacted)
        return rows;
    const QStringList links = IrcFormatter::allLinks(entry.text);
    for (const QString &link : links) {
        SearchResultModel::Row row = rowOf(entry);
        row.link = link;
        rows << row;
    }
    return rows;
}

bool LinkList::matches(const SearchResultModel::Row &row) const
{
    const QString filter = m_filter.trimmed();
    return filter.isEmpty() || row.link.contains(filter, Qt::CaseInsensitive)
           || row.entry.sender.contains(filter, Qt::CaseInsensitive)
           || withoutLinks(row.marked).contains(filter, Qt::CaseInsensitive);
}

void LinkList::showRows()
{
    QList<SearchResultModel::Row> shown;
    for (const SearchResultModel::Row &row : std::as_const(m_all)) {
        if (matches(row))
            shown << row;
    }
    m_results->setRows(std::move(shown));
}
