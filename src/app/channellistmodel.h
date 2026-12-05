// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

// The channels of a network, as LIST gives them (322 replies, until 323).
// A large network has tens of thousands: they are added in batches.
class ChannelListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Each session has its channel list")
    Q_PROPERTY(bool loading READ isLoading NOTIFY loadingChanged)
    Q_PROPERTY(int total READ total NOTIFY totalChanged)
    // When the last list was complete; invalid until then
    Q_PROPERTY(QDateTime updated READ updated NOTIFY loadingChanged)
    // Why the last list stopped early (the server's words, or the connection lost)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        UsersRole,
        TopicRole, // without formatting
        JoinedRole,
    };

    struct Entry
    {
        QString name;
        int users = 0;
        QString topic;
    };

    explicit ChannelListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool isLoading() const { return m_loading; }
    int total() const { return int(m_entries.size()); }
    QDateTime updated() const { return m_updated; }
    QString error() const { return m_error; }

    const Entry &entry(int row) const { return m_entries.at(row); }
    bool isJoined(const QString &name) const;

    // A new list: it replaces the one shown once its first replies come
    void begin();
    // A 322 reply; the topic is shown without its formatting
    void add(const QString &name, int users, const QString &topic);
    void finish();
    // Stops the list where it is; refused, the list shown stays
    void fail(const QString &error);
    void setJoined(const QString &name, bool joined);

    // The topic as shown: no formatting, nor the channel modes that some
    // servers put first ("[+nt] ...")
    static QString cleanTopic(const QString &topic);

signals:
    void loadingChanged();
    void totalChanged();

private:
    void replace();
    void flush();

    QList<Entry> m_entries;
    QList<Entry> m_pending;
    QHash<QString, int> m_rows; // lower-case name -> row
    QSet<QString> m_joined;     // lower-case names
    QTimer m_flushTimer;
    QDateTime m_updated;
    QString m_error;
    bool m_loading = false;
    // The entries are those of the list being received
    bool m_replaced = true;
};
