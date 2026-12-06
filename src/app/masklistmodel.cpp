// SPDX-License-Identifier: GPL-3.0-or-later
#include "masklistmodel.h"

#include <algorithm>
#include <utility>

MaskListModel::MaskListModel(QChar mode, QObject *parent)
    : QAbstractListModel(parent)
    , m_mode(mode)
{
}

int MaskListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant MaskListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Entry &e = m_entries.at(m_rows.at(index.row()));
    switch (role) {
    case MaskRole:
        return e.mask;
    case SetByRole:
        return e.setBy;
    case SetByNickRole:
        return e.setBy.section(u'!', 0, 0);
    case TimeRole:
        return e.time;
    }
    return {};
}

QHash<int, QByteArray> MaskListModel::roleNames() const
{
    return {
        {MaskRole, "mask"},
        {SetByRole, "setBy"},
        {SetByNickRole, "setByNick"},
        {TimeRole, "time"},
    };
}

void MaskListModel::setFilter(const QString &filter)
{
    const QString trimmed = filter.trimmed();
    if (m_filter == trimmed)
        return;
    m_filter = trimmed;
    rebuild();
    emit filterChanged();
}

bool MaskListModel::contains(const QString &mask) const
{
    return indexIn(m_entries, mask) >= 0;
}

void MaskListModel::request()
{
    m_incoming.clear();
    m_receiving = false;
    setState(Loading);
}

void MaskListModel::receive(const Entry &entry)
{
    if (!m_receiving) {
        m_receiving = true;
        m_incoming.clear();
        setState(Loading);
    }
    if (indexIn(m_incoming, entry.mask) < 0)
        m_incoming << entry;
}

void MaskListModel::finish()
{
    // The newest first; those of unknown time last, in the server's order
    std::stable_sort(m_incoming.begin(), m_incoming.end(), [](const Entry &a, const Entry &b) {
        if (a.time.isValid() != b.time.isValid())
            return a.time.isValid();
        return a.time > b.time;
    });
    const qsizetype before = m_entries.size();
    m_entries = std::exchange(m_incoming, {});
    m_receiving = false;
    rebuild();
    setState(Loaded);
    if (m_entries.size() != before)
        emit countChanged();
}

void MaskListModel::refuse(const QString &error)
{
    m_incoming.clear();
    m_receiving = false;
    const bool hadEntries = !m_entries.isEmpty();
    m_entries.clear();
    rebuild();
    setState(Refused, error);
    if (hadEntries)
        emit countChanged();
}

void MaskListModel::reset()
{
    m_incoming.clear();
    m_receiving = false;
    const bool hadEntries = !m_entries.isEmpty();
    m_entries.clear();
    rebuild();
    setState(Unknown);
    if (hadEntries)
        emit countChanged();
}

void MaskListModel::added(const Entry &entry)
{
    if (m_state != Loaded && m_state != Loading)
        return;
    // It may come in the answer, or not, depending on when it was set
    if (m_receiving && indexIn(m_incoming, entry.mask) < 0)
        m_incoming.prepend(entry);
    if (m_state != Loaded || contains(entry.mask))
        return;
    m_entries.prepend(entry);
    for (int &row : m_rows)
        ++row;
    if (shown(entry)) {
        beginInsertRows({}, 0, 0);
        m_rows.prepend(0);
        endInsertRows();
    }
    emit countChanged();
}

void MaskListModel::removed(const QString &mask)
{
    if (const qsizetype i = indexIn(m_incoming, mask); i >= 0)
        m_incoming.removeAt(i);
    const qsizetype index = indexIn(m_entries, mask);
    if (index < 0)
        return;
    if (const qsizetype row = m_rows.indexOf(int(index)); row >= 0) {
        beginRemoveRows({}, int(row), int(row));
        m_rows.removeAt(row);
        endRemoveRows();
    }
    m_entries.removeAt(index);
    for (int &row : m_rows) {
        if (row > index)
            --row;
    }
    emit countChanged();
}

void MaskListModel::setState(State state, const QString &error)
{
    if (m_state == state && m_error == error)
        return;
    m_state = state;
    m_error = error;
    emit stateChanged();
}

bool MaskListModel::shown(const Entry &entry) const
{
    return m_filter.isEmpty() || entry.mask.contains(m_filter, Qt::CaseInsensitive)
           || entry.setBy.contains(m_filter, Qt::CaseInsensitive);
}

void MaskListModel::rebuild()
{
    beginResetModel();
    m_rows.clear();
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        if (shown(m_entries.at(i)))
            m_rows << int(i);
    }
    endResetModel();
}

qsizetype MaskListModel::indexIn(const QList<Entry> &entries, const QString &mask)
{
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries.at(i).mask.compare(mask, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}
