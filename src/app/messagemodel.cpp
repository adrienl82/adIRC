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

MessageLine MessageModel::separator(const QDateTime &time)
{
    MessageLine l;
    l.time = time;
    l.kind = Separator;
    l.persist = false;
    return l;
}

void MessageModel::prepare(MessageLine &line)
{
    if (line.html.isEmpty() && line.kind != Separator)
        line.html = IrcFormatter::toHtml(line.text);
}

void MessageModel::append(MessageLine line)
{
    prepare(line);

    // Trim the scrollback in chunks to keep removals rare
    if (m_lines.size() >= m_maxLines) {
        const int drop = qMin<int>(500, int(m_lines.size()));
        beginRemoveRows({}, 0, drop - 1);
        m_lines.remove(0, drop);
        endRemoveRows();
    }

    const bool newDay = line.kind != Separator
                        && (m_lines.isEmpty() || m_lines.last().time.date() != line.time.date());
    const int row = int(m_lines.size());
    beginInsertRows({}, row, newDay ? row + 1 : row);
    if (newDay)
        m_lines.append(separator(line.time));
    m_lines.append(std::move(line));
    endInsertRows();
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
        prepare(l);
        block.append(std::move(l));
    }
    if (block.isEmpty())
        return;

    // The live lines already start with a separator: drop it when it is the same day
    if (!m_lines.isEmpty() && m_lines.first().kind == Separator && m_lines.first().time.date() == day) {
        beginRemoveRows({}, 0, 0);
        m_lines.removeFirst();
        endRemoveRows();
    }

    beginInsertRows({}, 0, int(block.size()) - 1);
    block.append(std::move(m_lines));
    m_lines = std::move(block);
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
