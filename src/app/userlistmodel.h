// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QtQml/qqmlregistration.h>

// What the network told about someone: JOIN, NAMES (userhost-in-names),
// WHO, extended-join, away-notify, account-notify, chghost, setname.
// One per nick for all the channels of a network (IrcSession).
struct UserInfo
{
    QString ident;
    QString host;
    QString account; // empty: not identified, or unknown
    QString realName;
    QString awayMessage;
    bool away = false;
    // A bot (IRCv3 bot mode: the bot tag, or the BOT flag of WHO)
    bool bot = false;
};

// Nick list of a channel, sorted by rank (~&@%+) then by name.
class UserListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Users belong to a Buffer")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles {
        NickRole = Qt::UserRole + 1,
        PrefixRole,   // the highest prefix symbol
        NickColorRole,
        PrefixesRole, // every prefix symbol, highest first
        ModesRole,    // their channel modes: "+ov"
        IdentRole,
        HostRole,
        AccountRole,
        RealNameRole,
        AwayRole,
        AwayMessageRole,
        RankRole,     // the mode of the highest prefix ("o", "v"...), "-" for none
        BotRole,
    };

    explicit UserListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_users.size()); }

    // Prefix symbols ordered from highest to lowest rank, e.g. "~&@%+", and
    // their modes, e.g. "qaohv"
    void setPrefixOrder(const QString &symbols, const QString &modes = {});

    // The session's information about people, looked up by lower-case nick
    void setUserInfo(const QHash<QString, UserInfo> *info) { m_info = info; }
    void infoChanged(const QString &nick);
    void allInfoChanged();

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

    // A member and what is known about them (the roles), empty if absent
    Q_INVOKABLE QVariantMap member(const QString &nick) const;
    // Members whose nick starts with `prefix`, by rank then name, with what
    // is known about them
    Q_INVOKABLE QVariantList matching(const QString &prefix, int limit = 50) const;
    QStringList nicks() const;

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
    QString modesOf(const QString &prefixes) const;
    QVariantMap toMap(const User &u) const;

    QList<User> m_users;
    QList<User> m_pending;
    bool m_namesInProgress = false;
    QString m_prefixOrder = QStringLiteral("@+");
    QString m_prefixModes = QStringLiteral("ov");
    const QHash<QString, UserInfo> *m_info = nullptr;
};
