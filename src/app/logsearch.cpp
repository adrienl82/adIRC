// SPDX-License-Identifier: GPL-3.0-or-later
#include "logsearch.h"

#include "ircformatter.h"
#include "ircsession.h"
#include "language.h"
#include "messagelog.h"
#include "nickcolor.h"

#include <QLocale>

namespace {

QString shortTime(const QDateTime &time)
{
    const QDate today = QDate::currentDate();
    // In the language of the interface, not the system's
    const QLocale locale(Language::current());
    if (time.date() == today)
        return time.toString(QStringLiteral("HH:mm"));
    if (time.date().year() == today.year())
        return locale.toString(time, QStringLiteral("d MMM HH:mm"));
    return locale.toString(time.date(), QStringLiteral("d MMM yyyy"));
}

// Plain text with LogStore match markers -> HTML
QString markedToHtml(const QString &marked)
{
    const QString open = QStringLiteral("<span style=\"background-color:%1; color:%2; font-weight:600\">")
                             .arg(IrcFormatter::themeColors().matchBackground, IrcFormatter::themeColors().match);
    QString out;
    QString chunk;
    bool inMatch = false;
    auto flush = [&] {
        out += chunk.toHtmlEscaped();
        chunk.clear();
    };
    for (const QChar c : marked) {
        if (c == QChar(LogStore::MatchStart)) {
            flush();
            if (!inMatch)
                out += open;
            inMatch = true;
        } else if (c == QChar(LogStore::MatchEnd)) {
            flush();
            if (inMatch)
                out += QStringLiteral("</span>");
            inMatch = false;
        } else {
            chunk += c;
        }
    }
    flush();
    if (inMatch)
        out += QStringLiteral("</span>");
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// SearchResultModel
// ---------------------------------------------------------------------------

SearchResultModel::SearchResultModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int SearchResultModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant SearchResultModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case TimeRole:        return r.entry.time;
    case TimeTextRole:    return shortTime(r.entry.time);
    case NetworkRole:     return r.networkLabel;
    case BufferRole:      return r.bufferLabel;
    case KindRole:        return r.entry.kind;
    case SenderRole:      return r.entry.sender;
    case SenderColorRole: return nickColor(r.entry.sender);
    case HtmlRole:        return markedToHtml(r.marked);
    case SelfRole:        return r.entry.self;
    case LinkRole:        return r.link;
    }
    return {};
}

QHash<int, QByteArray> SearchResultModel::roleNames() const
{
    return {
        {TimeRole, "time"},     {TimeTextRole, "timeText"}, {NetworkRole, "network"},
        {BufferRole, "buffer"}, {KindRole, "kind"},         {SenderRole, "sender"},
        {SenderColorRole, "senderColor"}, {HtmlRole, "html"}, {SelfRole, "self"},
        {LinkRole, "link"},
    };
}

const SearchResultModel::Row *SearchResultModel::rowAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? &m_rows.at(row) : nullptr;
}

void SearchResultModel::setRows(QList<Row> rows)
{
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    emit countChanged();
}

void SearchResultModel::insert(int row, const Row &r)
{
    row = qBound(0, row, int(m_rows.size()));
    beginInsertRows({}, row, row);
    m_rows.insert(row, r);
    endInsertRows();
    emit countChanged();
}

void SearchResultModel::remove(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    beginRemoveRows({}, row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

void SearchResultModel::truncate(int count)
{
    if (count < 0 || count >= m_rows.size())
        return;
    beginRemoveRows({}, count, int(m_rows.size()) - 1);
    m_rows.resize(count);
    endRemoveRows();
    emit countChanged();
}

void SearchResultModel::refreshHtml()
{
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1), {HtmlRole});
}

// ---------------------------------------------------------------------------
// LogSearch
// ---------------------------------------------------------------------------

LogSearch::LogSearch(MessageLog *log, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_results(new SearchResultModel(this))
    , m_context(new MessageModel(this))
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(250);
    connect(&m_debounce, &QTimer::timeout, this, &LogSearch::refresh);
    if (m_log) {
        connect(m_log, &MessageLog::searchFinished, this, &LogSearch::onSearchFinished);
        connect(m_log, &MessageLog::aroundLoaded, this, &LogSearch::onAroundLoaded);
        connect(m_log, &MessageLog::readyChanged, this, &LogSearch::fullTextChanged);
    }
}

bool LogSearch::hasFullText() const
{
    return m_log && m_log->hasFullTextSearch();
}

void LogSearch::setText(const QString &text)
{
    if (m_text == text)
        return;
    m_text = text;
    emit textChanged();
    m_debounce.start();
}

void LogSearch::setScope(Scope scope)
{
    if (m_scope == scope)
        return;
    m_scope = scope;
    emit scopeChanged();
    refresh();
}

void LogSearch::setTarget(const QString &network, const QString &buffer, const QString &bufferLabel,
                          const QString &networkLabel)
{
    if (m_network == network && m_buffer == buffer && m_bufferLabel == bufferLabel && m_networkLabel == networkLabel)
        return;
    const bool scoped = m_scope == ThisBuffer || (m_scope == ThisNetwork && m_network != network);
    m_network = network;
    m_buffer = buffer;
    m_bufferLabel = bufferLabel;
    m_networkLabel = networkLabel;
    emit targetChanged();
    if (scoped && !m_text.trimmed().isEmpty())
        m_debounce.start();
}

QString LogSearch::networkName(const QString &key) const
{
    const QString name = m_networkNamer ? m_networkNamer(key) : QString();
    return name.isEmpty() ? key : name;
}

void LogSearch::setPending(int requestId)
{
    const bool wasBusy = isBusy();
    m_pending = requestId;
    if (wasBusy != isBusy() || requestId == 0)
        emit busyChanged();
}

void LogSearch::refresh()
{
    m_debounce.stop();
    closeContext();
    const QString text = m_text.trimmed();
    if (!m_log || text.isEmpty()) {
        m_searched = false;
        m_results->clear();
        setPending(0);
        return;
    }

    LogSearchQuery query;
    query.text = text;
    query.limit = 200;
    if (m_scope != AllNetworks)
        query.network = m_network;
    if (m_scope == ThisBuffer)
        query.buffer = m_buffer;
    setPending(m_log->requestSearch(query));
}

void LogSearch::onSearchFinished(int requestId, const QList<LogHit> &hits)
{
    if (requestId != m_pending)
        return; // superseded by a newer search

    QList<SearchResultModel::Row> rows;
    rows.reserve(hits.size());
    for (const LogHit &hit : hits) {
        SearchResultModel::Row row;
        row.entry = hit.entry;
        row.networkLabel = networkName(hit.entry.network);
        row.bufferLabel = hit.entry.buffer == IrcSession::serverLogName() ? row.networkLabel : hit.entry.buffer;
        row.marked = hit.marked;
        rows << row;
    }
    m_results->setRows(std::move(rows));
    m_searched = true;
    setPending(0);
}

void LogSearch::showContext(int row)
{
    const SearchResultModel::Row *r = m_results->rowAt(row);
    if (!r || !m_log)
        return;
    m_contextEntry = r->entry.id;
    m_contextRequest = m_log->requestAround(r->entry.id, ContextLines, ContextLines);
    m_contextOpen = true;
    m_contextRow = -1;
    m_contextTitle = r->bufferLabel == r->networkLabel ? r->networkLabel
                                                       : QStringLiteral("%1 — %2").arg(r->bufferLabel, r->networkLabel);
    m_context->clear();
    emit contextChanged();
}

void LogSearch::closeContext()
{
    if (!m_contextOpen)
        return;
    m_contextOpen = false;
    m_contextRequest = 0;
    m_contextRow = -1;
    m_context->clear();
    emit contextChanged();
}

void LogSearch::onAroundLoaded(int requestId, const QList<LogEntry> &entries)
{
    if (requestId != m_contextRequest)
        return;
    m_context->clear();
    for (const LogEntry &e : entries) {
        m_context->append(contextLine(e));
        if (e.id == m_contextEntry)
            m_contextRow = m_context->count() - 1;
    }
    emit contextChanged();
}

MessageLine LogSearch::contextLine(const LogEntry &entry)
{
    MessageLine l;
    l.time = entry.time;
    l.kind = entry.kind;
    l.sender = entry.sender;
    l.text = entry.text;
    l.self = entry.self;
    l.highlight = entry.highlight;
    l.persist = false;
    l.redacted = entry.redacted;
    l.redactedBy = entry.redactedBy;
    l.redactReason = entry.redactReason;
    return l;
}

void LogSearch::openResult(int row)
{
    if (const SearchResultModel::Row *r = m_results->rowAt(row))
        emit openRequested(r->entry.network, r->entry.buffer);
}
