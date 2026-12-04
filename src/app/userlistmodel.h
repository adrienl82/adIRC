// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

// Nick list of a channel, sorted by rank (~&@%+) then by name.
class UserListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Users belong to a Buffer")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles { NickRole = Qt::UserRole + 1, PrefixRole, NickColorRole };

    explicit UserListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_users.size()); }

    // Prefix symbols ordered from highest to lowest rank, e.g. "~&@%+"
    void setPrefixOrder(const QString &symbols);

    void add(const QString &nick, const QString &prefixes = {});
    bool remove(const QString &nick);
    bool rename(const QString &oldNick, const QString &newNick);
    void setPrefix(const QString &nick, QChar symbol, bool enabled);
    bool contains(const QString &nick) const { return indexOf(nick) >= 0; }
    void clear();

    // RPL_NAMREPLY entries ("@nick", "+nick!user@host"...), applied at endNames()
    void addNames(const QStringList &entries);
    void endNames();

    Q_INVOKABLE QStringList complete(const QString &prefix) const;

signals:
    void countChanged();

private:
    struct User
    {
        QString nick;
        QString prefixes; // sorted by rank
    };

    int rank(const User &u) const;
    bool lessThan(const User &a, const User &b) const;
    int indexOf(const QString &nick) const;
    void insertSorted(const User &user);
    QString sortedPrefixes(const QString &prefixes) const;

    QList<User> m_users;
    QList<User> m_pending;
    bool m_namesInProgress = false;
    QString m_prefixOrder = QStringLiteral("@+");
};
