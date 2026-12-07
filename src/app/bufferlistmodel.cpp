// SPDX-License-Identifier: GPL-3.0-or-later
#include "bufferlistmodel.h"

#include "buffer.h"
#include "ircsession.h"

#include <algorithm>

BufferListModel::BufferListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int BufferListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant BufferListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    Buffer *b = m_rows.at(index.row());
    switch (role) {
    case BufferRole:  return QVariant::fromValue(b);
    case NameRole:    return b->name();
    case TypeRole:    return int(b->type());
    case UnreadRole:  return b->unreadCount();
    case MentionRole: return b->mention();
    case ActiveRole:  return b->isActive();
    case NetworkRole: return b->session()->name();
    case MutedRole:   return b->isMuted();
    }
    return {};
}

QHash<int, QByteArray> BufferListModel::roleNames() const
{
    return {
        {BufferRole, "buffer"}, {NameRole, "name"},     {TypeRole, "type"},       {UnreadRole, "unread"},
        {MentionRole, "mention"}, {ActiveRole, "active"}, {NetworkRole, "network"}, {MutedRole, "muted"},
    };
}

void BufferListModel::addSession(IrcSession *session, int position)
{
    if (position < 0 || position > m_sessions.size())
        position = int(m_sessions.size());
    m_sessions.insert(position, session);
    connect(session, &IrcSession::buffersChanged, this, &BufferListModel::rebuild);
    rebuild();
}

void BufferListModel::removeSession(IrcSession *session)
{
    m_sessions.removeAll(session);
    disconnect(session, nullptr, this, nullptr);
    rebuild();
}

Buffer *BufferListModel::bufferAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : nullptr;
}

int BufferListModel::indexOf(Buffer *buffer) const
{
    return int(m_rows.indexOf(buffer));
}

void BufferListModel::rebuild()
{
    beginResetModel();
    for (Buffer *b : std::as_const(m_rows))
        disconnect(b, nullptr, this, nullptr);
    m_rows.clear();

    for (IrcSession *s : std::as_const(m_sessions)) {
        m_rows << s->serverBuffer();
        QList<Buffer *> list = s->buffers();
        std::sort(list.begin(), list.end(), [](Buffer *a, Buffer *b) {
            if (a->type() != b->type())
                return a->type() < b->type(); // channels before queries
            return a->name().compare(b->name(), Qt::CaseInsensitive) < 0;
        });
        m_rows << list;
    }

    for (Buffer *b : std::as_const(m_rows)) {
        auto update = [this, b] { bufferUpdated(b); };
        connect(b, &Buffer::nameChanged, this, update);
        connect(b, &Buffer::unreadChanged, this, update);
        connect(b, &Buffer::notifyLevelChanged, this, update);
        connect(b, &Buffer::activeChanged, this, update);
    }
    endResetModel();
}

void BufferListModel::bufferUpdated(Buffer *buffer)
{
    const int row = int(m_rows.indexOf(buffer));
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}
