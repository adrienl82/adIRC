// SPDX-License-Identifier: GPL-3.0-or-later
#include "channellistfilter.h"

namespace {

// "##linux" next to "#linux", not before every "#a..."
QStringView sortName(const QString &name)
{
    qsizetype i = 0;
    while (i < name.size() - 1 && QStringView(u"#&!+").contains(name.at(i)))
        ++i;
    return QStringView(name).mid(i);
}

int compareNames(const QString &a, const QString &b)
{
    if (const int c = sortName(a).compare(sortName(b), Qt::CaseInsensitive))
        return c;
    return a.compare(b, Qt::CaseInsensitive);
}

} // namespace

ChannelListFilter::ChannelListFilter(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
    connect(this, &QAbstractItemModel::rowsInserted, this, &ChannelListFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &ChannelListFilter::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &ChannelListFilter::countChanged);
    connect(this, &QAbstractItemModel::layoutChanged, this, &ChannelListFilter::countChanged);
}

void ChannelListFilter::setChannels(ChannelListModel *channels)
{
    if (m_channels == channels)
        return;
    m_channels = channels;
    setSourceModel(channels);
    // Our own order: lessThan knows the direction
    sort(0, Qt::AscendingOrder);
    emit channelsChanged();
    emit countChanged();
}

void ChannelListFilter::setText(const QString &text)
{
    if (m_text == text)
        return;
    m_text = text;
    m_words = text.split(u' ', Qt::SkipEmptyParts);
    invalidateFilter();
    emit textChanged();
}

void ChannelListFilter::setMinUsers(int minUsers)
{
    if (m_minUsers == minUsers)
        return;
    m_minUsers = minUsers;
    invalidateFilter();
    emit minUsersChanged();
}

void ChannelListFilter::setSortKey(SortKey key)
{
    if (m_sortKey == key)
        return;
    m_sortKey = key;
    invalidate();
    emit sortChanged();
}

void ChannelListFilter::setAscending(bool ascending)
{
    if (m_ascending == ascending)
        return;
    m_ascending = ascending;
    invalidate();
    emit sortChanged();
}

QString ChannelListFilter::nameAt(int row) const
{
    return data(index(row, 0), ChannelListModel::NameRole).toString();
}

bool ChannelListFilter::filterAcceptsRow(int sourceRow, const QModelIndex &) const
{
    if (!m_channels)
        return false;
    const ChannelListModel::Entry &e = m_channels->entry(sourceRow);
    if (e.users < m_minUsers)
        return false;
    for (const QString &word : m_words) {
        if (!e.name.contains(word, Qt::CaseInsensitive) && !e.topic.contains(word, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

bool ChannelListFilter::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const ChannelListModel::Entry &a = m_channels->entry(left.row());
    const ChannelListModel::Entry &b = m_channels->entry(right.row());
    if (m_sortKey == ByUsers && a.users != b.users)
        return m_ascending ? a.users < b.users : a.users > b.users;
    const int c = compareNames(a.name, b.name);
    // Equal numbers of users: by name, always alphabetical
    return m_sortKey == ByName && !m_ascending ? c > 0 : c < 0;
}
