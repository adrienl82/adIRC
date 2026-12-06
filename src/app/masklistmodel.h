// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QtQml/qqmlregistration.h>

// A list of masks of a channel: its bans (b), ban exceptions (e) or invite
// exceptions (I). What the server gave when asked (IrcSession::
// requestMaskList), then followed as masks are set and unset; the newest
// first.
class MaskListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Lists belong to a channel")
    Q_PROPERTY(QString mode READ mode CONSTANT)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    // Why the server would not give it (Refused)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // All of it, shown or not
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Shows only the masks that contain this, or whose author does (case
    // ignored)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)

public:
    enum State {
        Unknown, // never asked, or no longer known (the channel left)
        Loading, // asked, the answer not complete
        Loaded,
        Refused,
    };
    Q_ENUM(State)

    enum Roles {
        MaskRole = Qt::UserRole + 1,
        SetByRole,     // as the server gave it: a nick, nick!user@host or a server
        SetByNickRole, // the nick alone
        TimeRole,      // invalid when unknown
    };

    struct Entry
    {
        QString mask;
        QString setBy;
        QDateTime time;
    };

    explicit MaskListModel(QChar mode, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString mode() const { return QString(m_mode); }
    State state() const { return m_state; }
    QString error() const { return m_error; }
    int count() const { return int(m_entries.size()); }
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    // All of them, the newest first
    QList<Entry> entries() const { return m_entries; }
    bool contains(const QString &mask) const;

    // Asked of the server: Loading, the masks known kept until the answer
    void request();
    // The answer of the server, mask by mask, then its end. An answer that
    // was not asked for (the user's /mode #channel +b) replaces it too.
    void receive(const Entry &entry);
    void finish();
    void refuse(const QString &error);
    // No longer known (the channel left, the connection lost)
    void reset();

    // Set or unset since (MODE +b, -b): only on a list that is known
    void added(const Entry &entry);
    void removed(const QString &mask);

signals:
    void stateChanged();
    void countChanged();
    void filterChanged();

private:
    void setState(State state, const QString &error = {});
    bool shown(const Entry &entry) const;
    // m_rows anew, from m_entries and the filter
    void rebuild();
    static qsizetype indexIn(const QList<Entry> &entries, const QString &mask);

    QChar m_mode;
    State m_state = Unknown;
    QString m_error;
    QString m_filter;
    QList<Entry> m_entries;  // the newest first
    QList<Entry> m_incoming; // the answer being received
    bool m_receiving = false;
    QList<int> m_rows;       // the entries shown: their indexes in m_entries
};
