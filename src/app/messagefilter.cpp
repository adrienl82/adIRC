// SPDX-License-Identifier: GPL-3.0-or-later
#include "messagefilter.h"

MessageFilter::MessageFilter(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    // The marker's row here moves with the rows shown before it
    connect(this, &QAbstractItemModel::rowsInserted, this, &MessageFilter::markerChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &MessageFilter::markerChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &MessageFilter::markerChanged);
    connect(this, &QAbstractItemModel::layoutChanged, this, &MessageFilter::markerChanged);
}

void MessageFilter::setMessages(MessageModel *messages)
{
    if (m_messages == messages)
        return;
    disconnect(m_markerConnection);
    m_messages = messages;
    setSourceModel(messages);
    if (messages)
        m_markerConnection = connect(messages, &MessageModel::markerChanged, this, &MessageFilter::markerChanged);
    emit messagesChanged();
    emit markerChanged();
}

void MessageFilter::setEvents(Events events)
{
    if (m_events == events)
        return;
    m_events = events;
    invalidateFilter();
    emit eventsChanged();
}

int MessageFilter::markerRow() const
{
    if (!m_messages || m_messages->markerRow() < 0)
        return -1;
    return mapFromSource(m_messages->index(m_messages->markerRow())).row();
}

int MessageFilter::rowOf(const QString &msgid) const
{
    const int row = m_messages ? m_messages->rowOf(msgid) : -1;
    return row < 0 ? -1 : mapFromSource(m_messages->index(row)).row();
}

int MessageFilter::rowOfLine(const QDateTime &time, const QString &sender, const QString &text) const
{
    const int row = m_messages ? m_messages->rowOfLine(time, sender, text) : -1;
    return row < 0 ? -1 : mapFromSource(m_messages->index(row)).row();
}

bool MessageFilter::shows(Events events, int kind, bool self, bool quiet)
{
    switch (kind) {
    case MessageModel::Join:
    case MessageModel::Part:
    case MessageModel::Quit:
    case MessageModel::Nick:
        return events == AllEvents || self || (events == ActiveEvents && !quiet);
    // One line for many: what made people leave, or come back
    case MessageModel::Netsplit:
    case MessageModel::Netjoin:
        return events != NoEvents;
    }
    return true;
}

bool MessageFilter::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    if (m_events == AllEvents || !m_messages)
        return true;
    const QModelIndex index = m_messages->index(sourceRow, 0, sourceParent);
    return shows(m_events, index.data(MessageModel::KindRole).toInt(), index.data(MessageModel::SelfRole).toBool(),
                 index.data(MessageModel::QuietRole).toBool());
}
