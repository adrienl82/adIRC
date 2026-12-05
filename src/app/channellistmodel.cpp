// SPDX-License-Identifier: GPL-3.0-or-later
#include "channellistmodel.h"

#include "ircformatter.h"

#include <QRegularExpression>

namespace {

// How long the replies wait before they are shown, in batches
constexpr int FlushMs = 150;

} // namespace

ChannelListModel::ChannelListModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(FlushMs);
    connect(&m_flushTimer, &QTimer::timeout, this, &ChannelListModel::flush);
}

int ChannelListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant ChannelListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const Entry &e = m_entries.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return e.name;
    case UsersRole:
        return e.users;
    case TopicRole:
        return e.topic;
    case JoinedRole:
        return isJoined(e.name);
    default:
        return {};
    }
}

QHash<int, QByteArray> ChannelListModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {UsersRole, "users"},
        {TopicRole, "topic"},
        {JoinedRole, "joined"},
    };
}

bool ChannelListModel::isJoined(const QString &name) const
{
    return m_joined.contains(name.toLower());
}

void ChannelListModel::begin()
{
    m_flushTimer.stop();
    m_pending.clear();
    // The list shown stays until the new one comes: a refusal keeps it
    m_replaced = false;
    m_error.clear();
    m_loading = true;
    emit loadingChanged();
}

void ChannelListModel::add(const QString &name, int users, const QString &topic)
{
    if (name.isEmpty())
        return;
    m_pending.append({name, qMax(users, 0), cleanTopic(topic)});
    if (!m_flushTimer.isActive())
        m_flushTimer.start();
}

void ChannelListModel::finish()
{
    // No channel at all
    if (!m_replaced && m_pending.isEmpty())
        replace();
    flush();
    m_loading = false;
    m_updated = QDateTime::currentDateTime();
    emit loadingChanged();
}

void ChannelListModel::fail(const QString &error)
{
    flush();
    m_loading = false;
    m_error = error;
    emit loadingChanged();
}

void ChannelListModel::setJoined(const QString &name, bool joined)
{
    const QString key = name.toLower();
    if (joined) {
        if (m_joined.contains(key))
            return;
        m_joined.insert(key);
    } else if (!m_joined.remove(key)) {
        return;
    }
    if (const auto row = m_rows.constFind(key); row != m_rows.cend()) {
        const QModelIndex i = index(*row);
        emit dataChanged(i, i, {JoinedRole});
    }
}

QString ChannelListModel::cleanTopic(const QString &topic)
{
    static const QRegularExpression modes(QStringLiteral("^\\[\\+[^\\]]*\\]\\s*"));
    return IrcFormatter::strip(topic).remove(modes).trimmed();
}

void ChannelListModel::replace()
{
    m_replaced = true;
    beginResetModel();
    m_entries.clear();
    m_rows.clear();
    endResetModel();
    emit totalChanged();
}

void ChannelListModel::flush()
{
    m_flushTimer.stop();
    if (m_pending.isEmpty())
        return;
    if (!m_replaced)
        replace();
    // The same channel twice: the last reply counts
    QList<Entry> added;
    added.reserve(m_pending.size());
    QHash<QString, qsizetype> addedRows;
    for (Entry &e : m_pending) {
        const QString key = e.name.toLower();
        if (const auto row = m_rows.constFind(key); row != m_rows.cend()) {
            m_entries[*row] = std::move(e);
            const QModelIndex i = index(*row);
            emit dataChanged(i, i);
        } else if (const auto at = addedRows.constFind(key); at != addedRows.cend()) {
            added[*at] = std::move(e);
        } else {
            addedRows.insert(key, added.size());
            added.append(std::move(e));
        }
    }
    m_pending.clear();
    if (added.isEmpty())
        return;

    const int first = int(m_entries.size());
    beginInsertRows({}, first, first + int(added.size()) - 1);
    for (Entry &e : added) {
        m_rows.insert(e.name.toLower(), int(m_entries.size()));
        m_entries.append(std::move(e));
    }
    endInsertRows();
    emit totalChanged();
}
