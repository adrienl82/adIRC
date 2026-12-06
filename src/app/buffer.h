// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "messagemodel.h"
#include "userlistmodel.h"

#include <QDateTime>
#include <QHash>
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
    // The unread messages meant for the user: those that mention them, and
    // all of those of a private conversation
    Q_PROPERTY(int mentionCount READ mentionCount NOTIFY unreadChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(UserListModel *users READ users CONSTANT)
    Q_PROPERTY(IrcSession *session READ session CONSTANT)
    // A direct chat (DCC): a Query named "=nick"
    Q_PROPERTY(bool directChat READ isDirectChat CONSTANT)

public:
    enum Type { Server, Channel, Query };
    Q_ENUM(Type)

    // The arrivals, departures and nick changes of people who have not
    // spoken in a channel for this long are "quiet" (MessageLine::quiet)
    static constexpr int ActiveSeconds = 600;

    Buffer(const QString &name, Type type, IrcSession *session, QObject *parent = nullptr);

    QString name() const { return m_name; }
    void setName(const QString &name);
    Type type() const { return m_type; }
    bool isDirectChat() const { return m_type == Query && m_name.startsWith(u'='); }

    QString topic() const { return m_topic; }
    QString topicText() const; // without formatting codes
    void setTopic(const QString &topic);

    int unreadCount() const { return m_unread; }
    bool mention() const { return m_mentions > 0; }
    int mentionCount() const { return m_mentions; }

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
    // Lines of the past (the server's history, a bouncer's playback), each
    // in its place by time, without those already here: unread like the
    // others, after the "new messages" line when the buffer is not shown.
    // Returns the lines added.
    QList<MessageLine> addHistory(const QList<MessageLine> &lines);

    // Whether a line is meant for the user: a message, action or notice of
    // someone else that mentions them, or any of a private conversation
    static bool isForUser(const MessageLine &line, bool privateConversation)
    {
        const bool spoken = line.kind == MessageModel::Message || line.kind == MessageModel::Action
                            || line.kind == MessageModel::Notice;
        return spoken && !line.self && (line.highlight || privateConversation);
    }

    // Whether someone spoke here in the ActiveSeconds before `time`
    bool spokeRecently(const QString &nick, const QDateTime &time) const;
    void renameSpeaker(const QString &from, const QString &to);
    // Who spoke last when in the history (lower-case nicks)
    void rememberSpeakers(const QHash<QString, QDateTime> &spoke);

signals:
    void nameChanged();
    void topicChanged();
    void unreadChanged();
    void activeChanged();
    void messageAdded(const MessageLine &line);

private:
    // Who spoke when (spokeRecently)
    void noteSpeaker(const MessageLine &line);
    // A message, action or notice of someone else, while the buffer is not shown
    bool countsAsUnread(const MessageLine &line) const;

    QString m_name;
    Type m_type;
    QString m_topic;
    int m_unread = 0;
    int m_mentions = 0;
    bool m_active = false;
    bool m_current = false;
    QHash<QString, QDateTime> m_lastSpoke; // by lower-case nick
    MessageModel *m_messages;
    UserListModel *m_users;
    IrcSession *m_session;
};
