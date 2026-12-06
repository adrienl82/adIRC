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
              && int(MessageModel::Mode) == LogKind::Mode && int(MessageModel::Topic) == LogKind::Topic);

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
    }
    return {};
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

void MessageModel::append(MessageLine line)
{
    // Trim the scrollback in chunks to keep removals rare
    if (m_lines.size() >= m_maxLines) {
        const int drop = qMin<int>(500, int(m_lines.size()));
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

    // The live lines already start with a separator: drop it when it is the same day
    if (!m_lines.isEmpty() && m_lines.first().kind == Separator && m_lines.first().time.date() == day) {
        beginRemoveRows({}, 0, 0);
        m_lines.removeFirst();
        endRemoveRows();
        if (m_markerRow > 0)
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
