// SPDX-License-Identifier: GPL-3.0-or-later
#include "membersortmodel.h"

MemberSortModel::MemberSortModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
    setSortRole(UserListModel::NickRole);
    // A rank given or taken is a member removed, then added
    connect(this, &QAbstractItemModel::rowsInserted, this, &MemberSortModel::countsChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &MemberSortModel::countsChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &MemberSortModel::countsChanged);
}

void MemberSortModel::setMembers(UserListModel *members)
{
    if (m_members == members)
        return;
    m_members = members;
    setSourceModel(members);
    // Our own order: lessThan knows it
    sort(0, Qt::AscendingOrder);
    countsChanged();
    emit membersChanged();
}

void MemberSortModel::setOrder(const QString &order)
{
    if (m_order == order)
        return;
    m_order = order;
    // The present first: someone going away (the away role) moves at once
    setSortRole(order == QLatin1String("present") ? UserListModel::AwayRole : UserListModel::NickRole);
    invalidate();
    emit orderChanged();
}

QVariantMap MemberSortModel::rankCounts() const
{
    if (!m_counted) {
        m_counts.clear();
        if (const QAbstractItemModel *source = sourceModel()) {
            for (int row = 0; row < source->rowCount(); ++row) {
                const QString rank = source->index(row, 0).data(UserListModel::RankRole).toString();
                m_counts.insert(rank, m_counts.value(rank).toInt() + 1);
            }
        }
        m_counted = true;
    }
    return m_counts;
}

void MemberSortModel::countsChanged()
{
    m_counted = false;
    emit rankCountsChanged();
}

bool MemberSortModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (m_order == QLatin1String("name")) {
        const QString a = left.data(UserListModel::NickRole).toString();
        const QString b = right.data(UserListModel::NickRole).toString();
        if (const int c = a.compare(b, Qt::CaseInsensitive))
            return c < 0;
    } else if (m_order == QLatin1String("present")) {
        const bool leftAway = left.data(UserListModel::AwayRole).toBool();
        const bool rightAway = right.data(UserListModel::AwayRole).toBool();
        if (leftAway != rightAway)
            return rightAway;
    }
    // As the channel has them: by rank, then name
    return left.row() < right.row();
}
