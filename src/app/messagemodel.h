// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QSet>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <functional>

// The reactions to a message with one emoji, or a short text (IRCv3
// +draft/react): who reacted with it, in the order they came
struct MessageReaction
{
    QString emoji;
    QStringList nicks;
    // The nick the user reacted as, empty if they did not: theirs to take
    // back, whatever their nick is now
    QString self;

    bool operator==(const MessageReaction &other) const = default;
};

struct MessageLine
{
    QDateTime time;
    int kind = 0; // MessageModel::Kind
    QString sender;
    QString text; // raw text, with IRC formatting codes
    // The text in HTML: made when it is first shown, and again after a
    // change of theme (MessageModel::refreshHtml)
    mutable QString html;
    // Its web addresses (IrcFormatter::links): found when it is first shown
    mutable QStringList links;
    mutable bool linksFound = false;
    // The previews of its links are shown (MessageView)
    bool previewOpen = false;
    bool highlight = false;
    bool self = false;
    // Said by a bot (IRCv3 bot mode): not kept in the logs
    bool bot = false;
    bool persist = true; // written to the log database
    // An arrival, departure or nick change of someone who had not spoken
    // lately: the "smart" filter hides it (MessageFilter)
    bool quiet = false;
    // From the server's history (IRCv3 chathistory, a bouncer's playback):
    // said while the user was away, not announced as it comes
    bool replayed = false;
    // The server's id of the message (IRCv3 msgid), empty when it gave none
    QString msgid;
    // The message it answers (IRCv3 +reply): its msgid
    QString replyTo;
    // The reactions to it, in the order they came
    QList<MessageReaction> reactions;
    // Deleted (IRCv3 draft/message-redaction): its text is gone, a line says
    // so (MessageModel::redactedText). Who deleted it (empty when unknown)
    // and why (empty: no reason given).
    bool redacted = false;
    QString redactedBy;
    QString redactReason;
    // The message it answers, once found among the lines (MessageModel):
    // who said it, and its text without formatting
    mutable bool replyFound = false;
    mutable QString replySender;
    mutable QString replyText;
};

// The scrollback of one buffer. A Separator line is inserted before the
// first line of each day, a Marker line ("new messages") where the user
// left off.
class MessageModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Messages belong to a Buffer")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // The row of the Marker line, -1 if there is none
    Q_PROPERTY(int markerRow READ markerRow NOTIFY markerChanged)
    // Messages, actions and notices of others after it
    Q_PROPERTY(int newLines READ newLines NOTIFY markerChanged)

public:
    // Stored in the log database: append new kinds at the end only
    // Netsplit, Netjoin: the departures, then the returns, of a netsplit in
    // one line (IrcSession). Warning: less than an Error (a standard reply
    // WARN), not logged either.
    enum Kind {
        Message, Action, Notice, Join, Part, Quit, Nick, Kick, Mode, Topic, Info, Error, Motd, Separator, Marker,
        Netsplit, Netjoin, Warning
    };
    Q_ENUM(Kind)

    enum Roles {
        TimeRole = Qt::UserRole + 1,
        TimeTextRole,
        KindRole,
        SenderRole,
        SenderColorRole,
        TextRole,
        HtmlRole,
        HighlightRole,
        SelfRole,
        QuietRole,
        LinksRole,
        // Writable (setData): the previews of the links are shown
        PreviewOpenRole,
        // The id of the message, "" when it has none (IRCv3 msgid)
        MsgidRole,
        // The message it answers: its id ("" when it answers none), who said
        // it and its text ("" until it is found among the lines)
        ReplyToRole,
        ReplySenderRole,
        ReplySenderColorRole,
        ReplyTextRole,
        // Its reactions: {emoji, count, nicks (who, "bob, carol"), mine}
        ReactionsRole,
        // Deleted: what it said is gone (MessageLine::redacted)
        RedactedRole,
        // The line as a screen reader says it (spokenText)
        SpokenRole,
        // Said by a bot (IRCv3 bot mode)
        BotRole,
    };

    // The reactions kept for a message: the kinds, and the length of one
    static constexpr int MaxReactionKinds = 20;
    static constexpr int MaxReactionLength = 64;

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_lines.size()); }
    // The line of `row`, nullptr past the lines
    const MessageLine *lineAt(int row) const { return row >= 0 && row < m_lines.size() ? &m_lines.at(row) : nullptr; }
    void append(MessageLine line);

    // Older lines (oldest first) loaded from the logs, inserted at the top
    void prependHistory(QList<MessageLine> lines);
    // Lines of the past (the server's history, a bouncer's playback), each
    // put in its place by time, with the day's separator it needs. Those
    // already here (the same message, the same second) are left out.
    // markNew: the "new messages" line goes before the first of the others'
    // messages, when there is none yet; readUpTo: not before those read
    // until then (on another device). Returns the lines added, oldest first.
    QList<MessageLine> insertLines(QList<MessageLine> lines, bool markNew = false, const QDateTime &readUpTo = {});
    // The time of the last message, action or notice before `before` (any
    // time when invalid); invalid when there is none
    QDateTime lastMessageTime(const QDateTime &before = {}) const;

    Q_INVOKABLE void clear();

    // The colors of the theme changed (IrcFormatter::setThemeColors): the
    // lines are shown in the new ones
    void refreshHtml();

    // The user stops looking at the buffer: the Marker line leaves its place
    // and goes before the next line that arrives
    void armMarker();
    // The user looks at the buffer again: the lines that arrive now are seen
    void disarmMarker() { m_markerArmed = false; }
    int markerRow() const { return m_markerRow; }
    int newLines() const { return m_newLines; }
    // Read up to `time` on another device: the "new messages" line, where
    // there is one, goes down before the first of the others' messages after
    // it; with none after it, the line waits for the next one, as armed
    void markReadUpTo(const QDateTime &time);
    // The lines after `time` that are `which`
    int countAfter(const QDateTime &time, const std::function<bool(const MessageLine &)> &which) const;

    // The row of the message with this id (the newest), -1 if there is none
    int rowOf(const QString &msgid) const;
    // The row of the message, action or notice `sender` said at `time`, its
    // raw text `text` (the newest), -1 if there is none
    int rowOfLine(const QDateTime &time, const QString &sender, const QString &text) const;
    // The message with this id, nullptr if there is none
    const MessageLine *message(const QString &msgid) const;
    // A reaction of `nick` to the message `msgid`, added or (!add) taken
    // back; self: the user's. Returns the message when its reactions changed:
    // not for a message that is not here, one already there or not there,
    // nor past the limits (MaxReactionKinds, MaxReactionLength).
    const MessageLine *react(const QString &msgid, const QString &emoji, const QString &nick, bool add, bool self);
    // Whether the user reacted to the message with `emoji`
    bool hasOwnReaction(const QString &msgid, const QString &emoji) const;
    // The message `msgid` deleted by `by` (its author, someone else, or ""
    // when unknown), for `reason`: its text, its reactions and its previews
    // are gone, the answers to it no longer quote it. Returns the message:
    // not for one that is not here, already deleted, or not a message,
    // action or notice.
    const MessageLine *redact(const QString &msgid, const QString &by, const QString &reason);
    // What a deleted message shows instead: who deleted it, when not its
    // author, and why
    static QString redactedText(const MessageLine &line);
    // A line as a screen reader says it, without formatting: who and what
    // ("alice: hello", "alice waves", "Notice from alice: hello"), the text
    // of the others. Nothing for a day's separator or the "new messages" line.
    static QString spokenText(const MessageLine &line);
    // The reactions as the logs keep them (LogEntry::reactions), and back
    static QString encodeReactions(const QList<MessageReaction> &reactions);
    static QList<MessageReaction> decodeReactions(const QString &text);

signals:
    void countChanged();
    void markerChanged();

private:
    static MessageLine separator(const QDateTime &time);
    void removeMarker();
    // Drops the oldest lines when there are too many
    void trim(int room);
    // The row of the same line near `row`, the place of one of this time;
    // -1 if there is none
    int sameRow(int row, const MessageLine &line) const;
    // Finds the message the line of `row` answers, once
    void findReply(int row) const;
    // The answers to these messages, not found until now, can be: shown
    void repliesFound(const QSet<QString> &msgids);

    QList<MessageLine> m_lines;
    int m_maxLines = 5000;
    int m_markerRow = -1;
    bool m_markerArmed = false;
    int m_newLines = 0;
};
