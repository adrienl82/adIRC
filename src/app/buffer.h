// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "masklistmodel.h"
#include "messagemodel.h"
#include "typing.h"
#include "userlistmodel.h"

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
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
    // Who set the topic (a nick, or nick!user@host) and when, as far as the
    // server said; empty and invalid otherwise
    Q_PROPERTY(QString topicSetBy READ topicSetBy NOTIFY topicChanged)
    Q_PROPERTY(QDateTime topicTime READ topicTime NOTIFY topicChanged)
    // The modes of a channel: each letter set, with its value for those that
    // have one ("k": the key, "l": the limit), "" for the others; not its
    // lists (bans...) nor its ranks. Known once the server told them all
    // (IrcSession::requestChannelModes), then followed as they change.
    Q_PROPERTY(QVariantMap modes READ modesMap NOTIFY modesChanged)
    Q_PROPERTY(bool modesKnown READ modesKnown NOTIFY modesChanged)
    // When the channel was created (with its modes), invalid if unknown
    Q_PROPERTY(QDateTime created READ created NOTIFY modesChanged)
    // The unread messages; none shown while the conversation is muted
    Q_PROPERTY(int unreadCount READ unreadCount NOTIFY unreadChanged)
    Q_PROPERTY(bool mention READ mention NOTIFY unreadChanged)
    // The unread messages meant for the user: those that mention them, and
    // all of those of a private conversation; or as its notifyLevel says
    Q_PROPERTY(int mentionCount READ mentionCount NOTIFY unreadChanged)
    // What of the conversation is for the user, chosen for it; Default: as
    // the settings have it
    Q_PROPERTY(NotifyLevel notifyLevel READ notifyLevel NOTIFY notifyLevelChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    // A channel the server did not let us into: why, as adIRC says it
    // ("" when not known); forgotten once in
    Q_PROPERTY(QString joinError READ joinError NOTIFY joinErrorChanged)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(UserListModel *users READ users CONSTANT)
    Q_PROPERTY(IrcSession *session READ session CONSTANT)
    // A direct chat (DCC): a Query named "=nick"
    Q_PROPERTY(bool directChat READ isDirectChat CONSTANT)
    // The message the user answers with what they send next here (IRCv3
    // +reply): its id, "" for none; who said it, and its text
    Q_PROPERTY(QString replyMsgid READ replyMsgid NOTIFY replyChanged)
    Q_PROPERTY(QString replySender READ replySender NOTIFY replyChanged)
    Q_PROPERTY(QString replyText READ replyText NOTIFY replyChanged)
    // Who is writing here now (IRCv3 typing), in the order they started
    Q_PROPERTY(QStringList typing READ typing NOTIFY typingChanged)

public:
    enum Type { Server, Channel, Query };
    Q_ENUM(Type)

    // What of a conversation is for the user (what alerts, and counts on
    // adIRC's icon): all its messages, its mentions, or nothing (muted: its
    // messages are not even counted as unread). Default: as the settings
    // choose, the mentions and all of a private conversation.
    enum NotifyLevel { NotifyDefault, NotifyAll, NotifyMentions, NotifyNothing };
    Q_ENUM(NotifyLevel)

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
    QString topicSetBy() const { return m_topicSetBy; }
    QDateTime topicTime() const { return m_topicTime; }
    // A topic, and who set it when (unknown when empty and invalid)
    void setTopic(const QString &topic, const QString &setBy = {}, const QDateTime &time = {});
    // Who set the topic (RPL_TOPICWHOTIME, after RPL_TOPIC)
    void setTopicAuthor(const QString &setBy, const QDateTime &time);

    QMap<QChar, QString> modes() const { return m_modes; }
    QVariantMap modesMap() const;
    bool modesKnown() const { return m_modesKnown; }
    // All of them, as the server told (RPL_CHANNELMODEIS): known
    void setModes(const QMap<QChar, QString> &modes);
    // One of them set or unset (MODE)
    void setMode(QChar mode, bool set, const QString &value = {});
    QDateTime created() const { return m_created; }
    void setCreated(const QDateTime &created);
    // A list of the channel: "b" its bans, "e" its ban exceptions, "I" its
    // invite exceptions (made when first asked for)
    Q_INVOKABLE MaskListModel *maskList(const QString &mode);
    MaskListModel *ensureMaskList(QChar mode);
    MaskListModel *existingMaskList(QChar mode) const { return m_maskLists.value(mode); }

    int unreadCount() const { return m_notifyLevel == NotifyNothing ? 0 : m_unread; }
    bool mention() const { return mentionCount() > 0; }
    int mentionCount() const;
    // Of the unread messages, counted even while muted: all of them, and
    // those that mention the user
    int allUnreadCount() const { return m_unread; }
    int highlightCount() const { return m_highlights; }

    NotifyLevel notifyLevel() const { return m_notifyLevel; }
    void setNotifyLevel(NotifyLevel level);
    bool isMuted() const { return m_notifyLevel == NotifyNothing; }

    // Joined (channel) / connected (server)
    bool isActive() const { return m_active; }
    void setActive(bool active);
    QString joinError() const { return m_joinError; }
    void setJoinError(const QString &reason);

    // The buffer currently shown to the user: does not accumulate unread
    // messages. Leaving it puts the "new messages" line before what comes next.
    void setCurrent(bool current);
    bool isCurrent() const { return m_current; }
    // Shown in a window of its own (a conversation detached): no unread
    // messages either, as long as it is
    void setShownApart(bool shown);
    bool isShownApart() const { return m_shownApart; }
    bool isShown() const { return m_current || m_shownApart; }

    // The time of the last message read, here or on another device of the
    // user (draft/read-marker); invalid when unknown
    QDateTime readMarker() const { return m_readUpTo; }
    // Read up to `time`: the messages until then are no longer unread nor
    // counted when they come from the server's history, and the "new
    // messages" line of a buffer not shown goes after them. Never back:
    // false when `time` is not later than the one known.
    bool markReadUpTo(const QDateTime &time);

    MessageModel *messages() const { return m_messages; }
    UserListModel *users() const { return m_users; }
    IrcSession *session() const { return m_session; }

    QString replyMsgid() const { return m_replyMsgid; }
    QString replySender() const { return m_replySender; }
    QString replyText() const { return m_replyText; }
    // What the user sends next answers the message `msgid`, one of the lines
    Q_INVOKABLE void replyTo(const QString &msgid);
    Q_INVOKABLE void cancelReply();
    // The message answered by what is sent now: no longer to answer
    QString takeReply();

    // Who is writing here now, from what they tell (IRCv3 typing):
    // "active" for a few seconds, until "done", a message of theirs (one
    // added here), or their leaving
    QStringList typing() const { return m_typing.writing(); }
    void noteTyping(const QString &nick, Typing::State state);
    // They no longer write here: their leaving, or a message of theirs
    void stopTyping(const QString &nick);
    void renameTyping(const QString &from, const QString &to);
    void clearTyping();

    void addMessage(const MessageLine &line);
    // Lines of the past (the server's history, a bouncer's playback), each
    // in its place by time, without those already here: unread like the
    // others, after the "new messages" line when the buffer is not shown.
    // Returns the lines added.
    QList<MessageLine> addHistory(const QList<MessageLine> &lines);

    // A message, action or notice of someone else
    static bool isSpokenByOthers(const MessageLine &line)
    {
        const bool spoken = line.kind == MessageModel::Message || line.kind == MessageModel::Action
                            || line.kind == MessageModel::Notice;
        return spoken && !line.self;
    }

    // Whether a line is meant for the user: a message, action or notice of
    // someone else that mentions them, or any of a private conversation
    static bool isForUser(const MessageLine &line, bool privateConversation)
    {
        return isSpokenByOthers(line) && !line.redacted && (line.highlight || privateConversation);
    }

    // Whether a line spoken by someone else is for the user: as chosen for
    // the conversation, or as the settings choose (Notifier's `mentions` and
    // `privateMessages`) for one left to them
    static bool wants(NotifyLevel level, bool privateConversation, bool highlight, bool mentions,
                      bool privateMessages)
    {
        switch (level) {
        case NotifyAll:
            return true;
        case NotifyMentions:
            return highlight;
        case NotifyNothing:
            return false;
        case NotifyDefault:
            break;
        }
        return (privateConversation && privateMessages) || (highlight && mentions);
    }

    // The level a conversation has in effect: its own, or the one the
    // settings give it
    static NotifyLevel effectiveLevel(NotifyLevel level, bool privateConversation, bool mentions,
                                      bool privateMessages)
    {
        if (level != NotifyDefault)
            return level;
        if (privateConversation && privateMessages)
            return NotifyAll;
        return mentions ? NotifyMentions : NotifyNothing;
    }

    // Whether someone spoke here in the ActiveSeconds before `time`
    bool spokeRecently(const QString &nick, const QDateTime &time) const;
    void renameSpeaker(const QString &from, const QString &to);
    // Who spoke last when in the history (lower-case nicks)
    void rememberSpeakers(const QHash<QString, QDateTime> &spoke);

signals:
    void nameChanged();
    void topicChanged();
    void modesChanged();
    void unreadChanged();
    void notifyLevelChanged();
    void activeChanged();
    void joinErrorChanged();
    void messageAdded(const MessageLine &line);
    // An error line: what the server refused here (a change of mode...)
    void errorAdded(const QString &text);
    void replyChanged();
    void typingChanged();

private:
    // Who spoke when (spokeRecently)
    void noteSpeaker(const MessageLine &line);
    // A message, action or notice of someone else, while the buffer is not
    // shown, and not read on another device
    bool countsAsUnread(const MessageLine &line) const;
    // typingChanged() if `changed`; the timer set for the next to expire
    void typingUpdated(bool changed);

    QString m_name;
    Type m_type;
    QString m_topic;
    QString m_topicSetBy;
    QDateTime m_topicTime;
    QMap<QChar, QString> m_modes;
    bool m_modesKnown = false;
    QDateTime m_created;
    QHash<QChar, MaskListModel *> m_maskLists;
    int m_unread = 0;
    int m_highlights = 0; // of m_unread, those that mention the user
    NotifyLevel m_notifyLevel = NotifyDefault;
    bool m_active = false;
    QString m_joinError;
    bool m_current = false;
    bool m_shownApart = false;
    QDateTime m_readUpTo;
    QString m_replyMsgid;
    QString m_replySender;
    QString m_replyText;
    QHash<QString, QDateTime> m_lastSpoke; // by lower-case nick
    Typing::People m_typing;
    QTimer m_typingTimer; // the next of m_typing whose time runs out
    MessageModel *m_messages;
    UserListModel *m_users;
    IrcSession *m_session;
};
