// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "userlistmodel.h"

#include <QPointer>
#include <QSortFilterProxyModel>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// The members of a channel in the order of the list (view/memberSort):
// by status, as the channel has them (by rank, then name); in sections,
// the same, under the title of each rank; by name; or the present first,
// the away ones at the end (each part by status)
class MemberSortModel : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(UserListModel *members READ members WRITE setMembers NOTIFY membersChanged)
    // "status", "sections", "name" or "present" (anything else: "status")
    Q_PROPERTY(QString order READ order WRITE setOrder NOTIFY orderChanged)
    // How many members have each rank (the rank role: "o", "v"... "-")
    Q_PROPERTY(QVariantMap rankCounts READ rankCounts NOTIFY rankCountsChanged)

public:
    explicit MemberSortModel(QObject *parent = nullptr);

    UserListModel *members() const { return m_members; }
    void setMembers(UserListModel *members);
    QString order() const { return m_order; }
    void setOrder(const QString &order);
    QVariantMap rankCounts() const;

signals:
    void membersChanged();
    void orderChanged();
    void rankCountsChanged();

protected:
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    void countsChanged();

    QPointer<UserListModel> m_members;
    QString m_order = QStringLiteral("status");
    // Counted when asked, once after each change
    mutable QVariantMap m_counts;
    mutable bool m_counted = false;
};
