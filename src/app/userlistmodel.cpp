// SPDX-License-Identifier: GPL-3.0-or-later
#include "userlistmodel.h"

#include "nickcolor.h"

#include <algorithm>

UserListModel::UserListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int UserListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_users.size());
}

QVariant UserListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_users.size())
        return {};
    const User &u = m_users.at(index.row());
    switch (role) {
    case NickRole:      return u.nick;
    case PrefixRole:    return u.prefixes.left(1);
    case NickColorRole: return nickColor(u.nick);
    case PrefixesRole:  return u.prefixes;
    case ModesRole:     return modesOf(u.prefixes);
    case RankRole: {
        const int r = rank(u);
        return r < m_prefixModes.size() ? QString(m_prefixModes.at(r)) : QStringLiteral("-");
    }
    }
    const UserInfo info = m_info ? m_info->value(u.nick.toLower()) : UserInfo();
    switch (role) {
    case IdentRole:       return info.ident;
    case HostRole:        return info.host;
    case AccountRole:     return info.account;
    case RealNameRole:    return info.realName;
    case AwayRole:        return info.away;
    case AwayMessageRole: return info.awayMessage;
    case BotRole:         return info.bot;
    }
    return {};
}

QHash<int, QByteArray> UserListModel::roleNames() const
{
    return {{NickRole, "nick"},          {PrefixRole, "prefix"},       {NickColorRole, "nickColor"},
            {PrefixesRole, "prefixes"},  {ModesRole, "modes"},         {IdentRole, "ident"},
            {HostRole, "host"},          {AccountRole, "account"},     {RealNameRole, "realName"},
            {AwayRole, "away"},          {AwayMessageRole, "awayMessage"}, {RankRole, "rank"}, {BotRole, "bot"}};
}

void UserListModel::setPrefixOrder(const QString &symbols, const QString &modes)
{
    if (!modes.isEmpty())
        m_prefixModes = modes;
    if (symbols.isEmpty() || symbols == m_prefixOrder)
        return;
    m_prefixOrder = symbols;
    beginResetModel();
    for (User &u : m_users)
        u.prefixes = sortedPrefixes(u.prefixes);
    std::sort(m_users.begin(), m_users.end(), [this](const User &a, const User &b) { return lessThan(a, b); });
    endResetModel();
}

int UserListModel::rank(const User &u) const
{
    if (u.prefixes.isEmpty())
        return int(m_prefixOrder.size());
    const qsizetype i = m_prefixOrder.indexOf(u.prefixes.at(0));
    return i < 0 ? int(m_prefixOrder.size()) : int(i);
}

bool UserListModel::lessThan(const User &a, const User &b) const
{
    const int ra = rank(a);
    const int rb = rank(b);
    if (ra != rb)
        return ra < rb;
    return a.nick.compare(b.nick, Qt::CaseInsensitive) < 0;
}

int UserListModel::indexOf(const QString &nick) const
{
    for (int i = 0; i < m_users.size(); ++i) {
        if (m_users.at(i).nick.compare(nick, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

// "@+" -> "+ov"
QString UserListModel::modesOf(const QString &prefixes) const
{
    QString modes;
    for (QChar symbol : prefixes) {
        const qsizetype i = m_prefixOrder.indexOf(symbol);
        if (i >= 0 && i < m_prefixModes.size())
            modes += m_prefixModes.at(i);
    }
    return modes.isEmpty() ? modes : u'+' + modes;
}

void UserListModel::infoChanged(const QString &nick)
{
    const int row = indexOf(nick);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {IdentRole, HostRole, AccountRole, RealNameRole, AwayRole, AwayMessageRole, BotRole});
}

void UserListModel::allInfoChanged()
{
    if (!m_users.isEmpty())
        emit dataChanged(index(0), index(int(m_users.size()) - 1),
                         {IdentRole, HostRole, AccountRole, RealNameRole, AwayRole, AwayMessageRole, BotRole});
}

QVariantMap UserListModel::toMap(const User &u) const
{
    const UserInfo info = m_info ? m_info->value(u.nick.toLower()) : UserInfo();
    return {
        {QStringLiteral("nick"), u.nick},
        {QStringLiteral("prefix"), u.prefixes.left(1)},
        {QStringLiteral("prefixes"), u.prefixes},
        {QStringLiteral("modes"), modesOf(u.prefixes)},
        {QStringLiteral("nickColor"), nickColor(u.nick)},
        {QStringLiteral("ident"), info.ident},
        {QStringLiteral("host"), info.host},
        {QStringLiteral("account"), info.account},
        {QStringLiteral("realName"), info.realName},
        {QStringLiteral("away"), info.away},
        {QStringLiteral("awayMessage"), info.awayMessage},
        {QStringLiteral("bot"), info.bot},
    };
}

QVariantMap UserListModel::member(const QString &nick) const
{
    const int row = indexOf(nick);
    return row < 0 ? QVariantMap() : toMap(m_users.at(row));
}

QVariantList UserListModel::matching(const QString &prefix, int limit) const
{
    QVariantList out;
    for (const User &u : m_users) { // already by rank, then name
        if (!u.nick.startsWith(prefix, Qt::CaseInsensitive))
            continue;
        out << toMap(u);
        if (out.size() >= limit)
            break;
    }
    return out;
}

QStringList UserListModel::nicks() const
{
    QStringList out;
    out.reserve(m_users.size());
    for (const User &u : m_users)
        out << u.nick;
    return out;
}

QString UserListModel::sortedPrefixes(const QString &prefixes) const
{
    QString out;
    for (QChar c : m_prefixOrder) {
        if (prefixes.contains(c))
            out += c;
    }
    return out;
}

void UserListModel::insertSorted(const User &user)
{
    const auto it = std::lower_bound(m_users.cbegin(), m_users.cend(), user,
                                     [this](const User &a, const User &b) { return lessThan(a, b); });
    const int row = int(it - m_users.cbegin());
    beginInsertRows({}, row, row);
    m_users.insert(row, user);
    endInsertRows();
    emit countChanged();
}

void UserListModel::add(const QString &nick, const QString &prefixes)
{
    if (nick.isEmpty() || contains(nick))
        return;
    insertSorted({nick, sortedPrefixes(prefixes)});
}

bool UserListModel::remove(const QString &nick)
{
    const int row = indexOf(nick);
    if (row < 0)
        return false;
    beginRemoveRows({}, row, row);
    m_users.removeAt(row);
    endRemoveRows();
    emit countChanged();
    return true;
}

bool UserListModel::rename(const QString &oldNick, const QString &newNick)
{
    const int row = indexOf(oldNick);
    if (row < 0)
        return false;
    User user = m_users.at(row);
    user.nick = newNick;
    remove(oldNick);
    insertSorted(user);
    return true;
}

void UserListModel::setPrefix(const QString &nick, QChar symbol, bool enabled)
{
    const int row = indexOf(nick);
    if (row < 0)
        return;
    User user = m_users.at(row);
    if (enabled && !user.prefixes.contains(symbol))
        user.prefixes += symbol;
    else if (!enabled)
        user.prefixes.remove(symbol);
    user.prefixes = sortedPrefixes(user.prefixes);
    remove(nick);
    insertSorted(user);
}

void UserListModel::clear()
{
    beginResetModel();
    m_users.clear();
    endResetModel();
    m_pending.clear();
    m_namesInProgress = false;
    emit countChanged();
}

void UserListModel::addNames(const QStringList &entries)
{
    if (!m_namesInProgress) {
        m_pending.clear();
        m_namesInProgress = true;
    }
    for (const QString &entry : entries) {
        qsizetype i = 0;
        while (i < entry.size() && m_prefixOrder.contains(entry.at(i)))
            ++i;
        const QString nick = entry.mid(i).section(u'!', 0, 0);
        if (!nick.isEmpty())
            m_pending.append({nick, sortedPrefixes(entry.left(i))});
    }
}

void UserListModel::endNames()
{
    if (!m_namesInProgress)
        return;
    std::sort(m_pending.begin(), m_pending.end(), [this](const User &a, const User &b) { return lessThan(a, b); });
    beginResetModel();
    m_users = std::move(m_pending);
    endResetModel();
    m_pending.clear();
    m_namesInProgress = false;
    emit countChanged();
}

QStringList UserListModel::complete(const QString &prefix) const
{
    QStringList out;
    for (const User &u : m_users) {
        if (u.nick.startsWith(prefix, Qt::CaseInsensitive))
            out << u.nick;
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return out;
}
