// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagemodel.h"

#include "ircformatter.h"
#include "logstore.h"
#include "nickcolor.h"

// The log database stores these values
static_assert(int(MessageModel::Message) == LogKind::Message && int(MessageModel::Action) == LogKind::Action
              && int(MessageModel::Notice) == LogKind::Notice && int(MessageModel::Join) == LogKind::Join
              && int(MessageModel::Part) == LogKind::Part && int(MessageModel::Quit) == LogKind::Quit
              && int(MessageModel::Nick) == LogKind::Nick && int(MessageModel::Kick) == LogKind::Kick
              && int(MessageModel::Mode) == LogKind::Mode && int(MessageModel::Topic) == LogKind::Topic
              && int(MessageModel::Netsplit) == LogKind::Netsplit && int(MessageModel::Netjoin) == LogKind::Netjoin);

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_lines.size());
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size())
        return {};
    const MessageLine &l = m_lines.at(index.row());
    switch (role) {
    case TimeRole:        return l.time;
    case TimeTextRole:    return l.time.toString(QStringLiteral("HH:mm"));
    case KindRole:        return l.kind;
    case SenderRole:      return l.sender;
    case SenderColorRole: return nickColor(l.sender);
    case TextRole:        return l.text;
    case HtmlRole:
        if (l.html.isEmpty() && l.kind != Separator && !l.text.isEmpty())
            l.html = IrcFormatter::toHtml(l.text);
        return l.html;
    case HighlightRole:   return l.highlight;
    case SelfRole:        return l.self;
    case QuietRole:       return l.quiet;
    case LinksRole:
        if (!l.linksFound) {
            if (l.kind != Separator && l.kind != Marker)
                l.links = IrcFormatter::links(l.text);
            l.linksFound = true;
        }
        return l.links;
    case PreviewOpenRole: return l.previewOpen;
    }
    return {};
}

bool MessageModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != PreviewOpenRole || !index.isValid() || index.row() >= m_lines.size())
        return false;
    MessageLine &l = m_lines[index.row()];
    if (l.previewOpen != value.toBool()) {
        l.previewOpen = value.toBool();
        emit dataChanged(index, index, {PreviewOpenRole});
    }
    return true;
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {TimeRole, "time"},
        {TimeTextRole, "timeText"},
        {KindRole, "kind"},
        {SenderRole, "sender"},
        {SenderColorRole, "senderColor"},
        {TextRole, "text"},
        {HtmlRole, "html"},
        {HighlightRole, "highlight"},
        {SelfRole, "self"},
        {QuietRole, "quiet"},
        {LinksRole, "links"},
        {PreviewOpenRole, "previewOpen"},
    };
}

static bool countsAsNew(const MessageLine &line)
{
    return !line.self
           && (line.kind == MessageModel::Message || line.kind == MessageModel::Action
               || line.kind == MessageModel::Notice);
}

MessageLine MessageModel::separator(const QDateTime &time)
{
    MessageLine l;
    l.time = time;
    l.kind = Separator;
    l.persist = false;
    return l;
}

void MessageModel::trim(int room)
{
    // In chunks, to keep removals rare
    if (m_lines.size() + room <= m_maxLines)
        return;
    const int drop = qMin<int>(qMax<int>(500, int(m_lines.size()) + room - m_maxLines), int(m_lines.size()));
    beginRemoveRows({}, 0, drop - 1);
    m_lines.remove(0, drop);
    endRemoveRows();
    if (m_markerRow >= 0) {
        m_markerRow -= drop;
        if (m_markerRow < 0) {
            m_markerRow = -1;
            m_newLines = 0;
        }
        emit markerChanged();
    }
}

void MessageModel::append(MessageLine line)
{
    trim(1);

    // Not before someone's arrival the filter may hide (MessageFilter)
    const bool marker = m_markerArmed && line.kind != Separator && !line.quiet;
    const bool newDay = line.kind != Separator
                        && (m_lines.isEmpty() || m_lines.last().time.date() != line.time.date());
    const bool isNew = countsAsNew(line);
    const int row = int(m_lines.size());
    beginInsertRows({}, row, row + int(marker) + int(newDay));
    if (marker) {
        MessageLine m = separator(line.time);
        m.kind = Marker;
        m_lines.append(m);
    }
    if (newDay)
        m_lines.append(separator(line.time));
    m_lines.append(std::move(line));
    endInsertRows();

    if (marker) {
        m_markerArmed = false;
        m_markerRow = row;
        m_newLines = 0;
    }
    if (m_markerRow >= 0 && isNew)
        ++m_newLines;
    if (marker || (m_markerRow >= 0 && isNew))
        emit markerChanged();
    emit countChanged();
}

void MessageModel::armMarker()
{
    removeMarker();
    m_markerArmed = true;
}

void MessageModel::removeMarker()
{
    if (m_markerRow < 0)
        return;
    beginRemoveRows({}, m_markerRow, m_markerRow);
    m_lines.removeAt(m_markerRow);
    endRemoveRows();
    m_markerRow = -1;
    m_newLines = 0;
    emit markerChanged();
    emit countChanged();
}

void MessageModel::prependHistory(QList<MessageLine> lines)
{
    QList<MessageLine> block;
    block.reserve(lines.size() + 8);
    QDate day;
    for (MessageLine &l : lines) {
        if (l.kind == Separator)
            continue;
        if (l.time.date() != day) {
            day = l.time.date();
            block.append(separator(l.time));
        }
        block.append(std::move(l));
    }
    if (block.isEmpty())
        return;

    // The lines here already start with a separator, after the "new
    // messages" line perhaps (the server's history came before the logs):
    // drop it when it is the same day
    const int first = !m_lines.isEmpty() && m_lines.first().kind == Marker ? 1 : 0;
    if (first < m_lines.size() && m_lines.at(first).kind == Separator && m_lines.at(first).time.date() == day) {
        beginRemoveRows({}, first, first);
        m_lines.removeAt(first);
        endRemoveRows();
        if (m_markerRow > first)
            --m_markerRow;
    }

    const int added = int(block.size());
    beginInsertRows({}, 0, added - 1);
    block.append(std::move(m_lines));
    m_lines = std::move(block);
    endInsertRows();
    if (m_markerRow >= 0) {
        m_markerRow += added;
        emit markerChanged();
    }
    emit countChanged();
}

namespace {

// Where a line goes among others by time: a day's separator at the start of its day
QDateTime placeTime(const MessageLine &l)
{
    return l.kind == MessageModel::Separator ? l.time.date().startOfDay() : l.time;
}

bool isSpoken(const MessageLine &l)
{
    return l.kind == MessageModel::Message || l.kind == MessageModel::Action || l.kind == MessageModel::Notice;
}

// The same message, shown or logged when it came, and replayed by the
// server: a bouncer may keep whole seconds only
constexpr qint64 kSameMessageMs = 1000;

bool sameMessage(const MessageLine &a, const MessageLine &b)
{
    return a.kind == b.kind && a.text == b.text && a.sender.compare(b.sender, Qt::CaseInsensitive) == 0
           && qAbs(a.time.msecsTo(b.time)) <= kSameMessageMs;
}

} // namespace

bool MessageModel::hasSame(int row, const MessageLine &line) const
{
    // Compared with times rather than as durations: much faster with local times
    const QDateTime from = line.time.addMSecs(-kSameMessageMs);
    const QDateTime to = line.time.addMSecs(kSameMessageMs);
    for (int r = row - 1; r >= 0 && placeTime(m_lines.at(r)) >= from; --r) {
        if (sameMessage(m_lines.at(r), line))
            return true;
    }
    for (int r = row; r < m_lines.size() && placeTime(m_lines.at(r)) <= to; ++r) {
        if (sameMessage(m_lines.at(r), line))
            return true;
    }
    return false;
}

QList<MessageLine> MessageModel::insertLines(QList<MessageLine> lines, bool markNew, const QDateTime &readUpTo)
{
    std::stable_sort(lines.begin(), lines.end(),
                     [](const MessageLine &a, const MessageLine &b) { return a.time < b.time; });
    QList<MessageLine> added;
    for (MessageLine &line : lines) {
        if (line.kind == Separator || line.kind == Marker || !line.time.isValid())
            continue;
        // After every line that is not later
        int row = int(m_lines.size());
        while (row > 0 && placeTime(m_lines.at(row - 1)) > line.time)
            --row;
        if (isSpoken(line) && hasSame(row, line))
            continue;

        // The day of the line before (a separator has its own)
        QDate before;
        for (int r = row - 1; r >= 0 && !before.isValid(); --r) {
            if (m_lines.at(r).kind != Marker)
                before = m_lines.at(r).time.date();
        }
        const bool newDay = before != line.time.date();
        const bool marker = (m_markerArmed || (markNew && m_markerRow < 0)) && countsAsNew(line) && !line.quiet
                            && (!readUpTo.isValid() || line.time > readUpTo);

        beginInsertRows({}, row, row + int(marker) + int(newDay));
        int at = row;
        if (marker) {
            MessageLine m = separator(line.time);
            m.kind = Marker;
            m_lines.insert(at++, m);
        }
        if (newDay)
            m_lines.insert(at++, separator(line.time));
        m_lines.insert(at, line);
        endInsertRows();

        const int inserted = int(marker) + int(newDay) + 1;
        if (marker) {
            m_markerArmed = false;
            m_markerRow = row;
            m_newLines = 1;
            emit markerChanged();
        } else if (m_markerRow >= row) {
            m_markerRow += inserted;
            emit markerChanged();
        } else if (m_markerRow >= 0 && countsAsNew(line)) {
            ++m_newLines;
            emit markerChanged();
        }
        added << line;
    }
    if (!added.isEmpty()) {
        trim(0);
        emit countChanged();
    }
    return added;
}

void MessageModel::markReadUpTo(const QDateTime &time)
{
    if (m_markerRow < 0 || !time.isValid())
        return;
    const int from = m_markerRow;
    // The first of the others' messages after it, below the line
    int row = from + 1;
    while (row < m_lines.size() && !(countsAsNew(m_lines.at(row)) && m_lines.at(row).time > time))
        ++row;
    if (row == m_lines.size()) {
        // All of them read: the line waits for what comes next
        removeMarker();
        m_markerArmed = true;
        return;
    }
    // Above the separator of its day, as when it comes
    int to = row;
    if (to - 1 > from && m_lines.at(to - 1).kind == Separator)
        --to;
    if (to == from + 1)
        return; // right above it already

    MessageLine marker = m_lines.at(from);
    beginRemoveRows({}, from, from);
    m_lines.removeAt(from);
    endRemoveRows();
    // One row up, the line out of its place
    const int at = to - 1;
    marker.time = m_lines.at(at).time;
    beginInsertRows({}, at, at);
    m_lines.insert(at, marker);
    endInsertRows();
    m_markerRow = at;
    m_newLines = 0;
    for (int r = at + 1; r < m_lines.size(); ++r) {
        if (countsAsNew(m_lines.at(r)))
            ++m_newLines;
    }
    emit markerChanged();
}

int MessageModel::countAfter(const QDateTime &time, const std::function<bool(const MessageLine &)> &which) const
{
    int count = 0;
    for (const MessageLine &l : m_lines) {
        if (l.kind != Separator && l.kind != Marker && l.time > time && which(l))
            ++count;
    }
    return count;
}

QDateTime MessageModel::lastMessageTime(const QDateTime &before) const
{
    QDateTime last;
    for (const MessageLine &l : m_lines) {
        if (isSpoken(l) && (!before.isValid() || l.time < before) && (!last.isValid() || l.time > last))
            last = l.time;
    }
    return last;
}

void MessageModel::refreshHtml()
{
    if (m_lines.isEmpty())
        return;
    for (const MessageLine &l : std::as_const(m_lines))
        l.html.clear();
    emit dataChanged(index(0), index(int(m_lines.size()) - 1), {HtmlRole});
}

void MessageModel::clear()
{
    beginResetModel();
    m_lines.clear();
    endResetModel();
    m_markerArmed = false;
    if (m_markerRow >= 0) {
        m_markerRow = -1;
        m_newLines = 0;
        emit markerChanged();
    }
    emit countChanged();
}
