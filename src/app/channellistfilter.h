// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "channellistmodel.h"

#include <QPointer>
#include <QSortFilterProxyModel>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

// The channels of a ChannelListModel that match a search, sorted
class ChannelListFilter : public QSortFilterProxyModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ChannelListModel *channels READ channels WRITE setChannels NOTIFY channelsChanged)
    // Words that the name or the topic must all contain, case ignored
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(int minUsers READ minUsers WRITE setMinUsers NOTIFY minUsersChanged)
    Q_PROPERTY(SortKey sortKey READ sortKey WRITE setSortKey NOTIFY sortChanged)
    Q_PROPERTY(bool ascending READ ascending WRITE setAscending NOTIFY sortChanged)
    // The channels shown
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    // By users: the most first; by name: alphabetical, the # left aside
    enum SortKey { ByUsers, ByName };
    Q_ENUM(SortKey)

    explicit ChannelListFilter(QObject *parent = nullptr);

    ChannelListModel *channels() const { return m_channels; }
    void setChannels(ChannelListModel *channels);
    QString text() const { return m_text; }
    void setText(const QString &text);
    int minUsers() const { return m_minUsers; }
    void setMinUsers(int minUsers);
    SortKey sortKey() const { return m_sortKey; }
    void setSortKey(SortKey key);
    bool ascending() const { return m_ascending; }
    void setAscending(bool ascending);
    int count() const { return rowCount(); }

    // The name of the channel at a row of this model
    Q_INVOKABLE QString nameAt(int row) const;

signals:
    void channelsChanged();
    void textChanged();
    void minUsersChanged();
    void sortChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QPointer<ChannelListModel> m_channels;
    QString m_text;
    QStringList m_words;
    int m_minUsers = 0;
    SortKey m_sortKey = ByUsers;
    bool m_ascending = false;
};
