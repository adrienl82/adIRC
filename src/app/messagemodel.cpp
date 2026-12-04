// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagemodel.h"

#include "ircformatter.h"
#include "nickcolor.h"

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
    case HtmlRole:        return l.html;
    case HighlightRole:   return l.highlight;
    case SelfRole:        return l.self;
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
    };
}

void MessageModel::append(MessageLine line)
{
    if (line.html.isEmpty())
        line.html = IrcFormatter::toHtml(line.text);

    // Trim the scrollback in chunks to keep removals rare
    if (m_lines.size() >= m_maxLines) {
        const int drop = qMin<int>(500, int(m_lines.size()));
        beginRemoveRows({}, 0, drop - 1);
        m_lines.remove(0, drop);
        endRemoveRows();
    }

    const int row = int(m_lines.size());
    beginInsertRows({}, row, row);
    m_lines.append(std::move(line));
    endInsertRows();
    emit countChanged();
}

void MessageModel::clear()
{
    beginResetModel();
    m_lines.clear();
    endResetModel();
    emit countChanged();
}
