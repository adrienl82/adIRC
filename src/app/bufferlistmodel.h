// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

class Buffer;
class IrcSession;
Q_MOC_INCLUDE("buffer.h")

// Flat list of all buffers for the sidebar: each server followed by its
// channels, then its queries.
class BufferListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by Client")

public:
    enum Roles {
        BufferRole = Qt::UserRole + 1,
        NameRole,
        TypeRole,
        UnreadRole,
        MentionRole,
        ActiveRole,
        NetworkRole,
        MutedRole, // notifies nothing (Buffer::NotifyNothing)
    };

    explicit BufferListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // At `position` among the sessions, the end when -1
    void addSession(IrcSession *session, int position = -1);
    void removeSession(IrcSession *session);

    Q_INVOKABLE Buffer *bufferAt(int row) const;
    Q_INVOKABLE int indexOf(Buffer *buffer) const;

private:
    void rebuild();
    void bufferUpdated(Buffer *buffer);

    QList<IrcSession *> m_sessions;
    QList<Buffer *> m_rows;
};
