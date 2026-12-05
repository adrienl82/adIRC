// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "messagemodel.h"
#include "userlistmodel.h"

#include <QObject>
#include <QtQml/qqmlregistration.h>

class IrcSession;
Q_MOC_INCLUDE("ircsession.h")

// A conversation: the server console, a channel or a private query.
class Buffer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Buffers are created by sessions")
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(Type type READ type CONSTANT)
    Q_PROPERTY(QString topic READ topic NOTIFY topicChanged)
    Q_PROPERTY(QString topicText READ topicText NOTIFY topicChanged)
    Q_PROPERTY(int unreadCount READ unreadCount NOTIFY unreadChanged)
    Q_PROPERTY(bool mention READ mention NOTIFY unreadChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(UserListModel *users READ users CONSTANT)
    Q_PROPERTY(IrcSession *session READ session CONSTANT)

public:
    enum Type { Server, Channel, Query };
    Q_ENUM(Type)

    Buffer(const QString &name, Type type, IrcSession *session, QObject *parent = nullptr);

    QString name() const { return m_name; }
    void setName(const QString &name);
    Type type() const { return m_type; }

    QString topic() const { return m_topic; }
    QString topicText() const; // without formatting codes
    void setTopic(const QString &topic);

    int unreadCount() const { return m_unread; }
    bool mention() const { return m_mention; }

    // Joined (channel) / connected (server)
    bool isActive() const { return m_active; }
    void setActive(bool active);

    // The buffer currently shown to the user: does not accumulate unread
    // messages. Leaving it puts the "new messages" line before what comes next.
    void setCurrent(bool current);
    bool isCurrent() const { return m_current; }

    MessageModel *messages() const { return m_messages; }
    UserListModel *users() const { return m_users; }
    IrcSession *session() const { return m_session; }

    void addMessage(const MessageLine &line);

signals:
    void nameChanged();
    void topicChanged();
    void unreadChanged();
    void activeChanged();
    void messageAdded(const MessageLine &line);

private:
    QString m_name;
    Type m_type;
    QString m_topic;
    int m_unread = 0;
    bool m_mention = false;
    bool m_active = false;
    bool m_current = false;
    MessageModel *m_messages;
    UserListModel *m_users;
    IrcSession *m_session;
};
