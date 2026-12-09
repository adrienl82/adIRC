// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "aliases.h"
#include "buffer.h"
#include "channelmodes.h"
#include "ignorelist.h"
#include "ircconnection.h"
#include "logstore.h"
#include "netsplit.h"
#include "whois.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <functional>

class ChannelListModel;
class Highlighter;
class MessageLog;
Q_MOC_INCLUDE("channellistmodel.h")

// A configured network, as stored in the settings
struct ServerConfig
{
    IrcConnection::Settings connection; // connection.autojoin: the channels to be in
    QString name;                       // display name; empty: the network's own name
    QStringList commands;               // run after registration, before joining channels
    QStringList ignores;                // IgnoreList lines: "mask [type...]"
    QString logKey;                     // identifies the network in the log database
    // A network of a bouncer (soju), shown on its own: the logKey of the
    // bouncer's server, whose connection settings it takes
    // (connection.bouncerNetwork: its id there)
    QString bouncer;
    bool autoConnect = true;
    bool collapsed = false;             // folded in the sidebar
    // What the conversations set apart notify (Buffer::notifyLevel), by
    // lower-case name, open or not; none is NotifyDefault
    QHash<QString, Buffer::NotifyLevel> notifyLevels;
};

// One network: owns the connection and its buffers, turns protocol
// messages into buffer events and user input into protocol messages.
class IrcSession : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Sessions are created by the client")
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(QString host READ host NOTIFY configChanged)
    // The network's key in the logs
    Q_PROPERTY(QString logKey READ logKey CONSTANT)
    Q_PROPERTY(QString nick READ nick NOTIFY nickChanged)
    Q_PROPERTY(bool connected READ isConnected NOTIFY stateChanged)
    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(Buffer *serverBuffer READ serverBuffer CONSTANT)
    Q_PROPERTY(bool collapsed READ isCollapsed WRITE setCollapsed NOTIFY collapsedChanged)
    Q_PROPERTY(int unreadCount READ unreadCount NOTIFY unreadChanged)
    Q_PROPERTY(bool mention READ hasMention NOTIFY unreadChanged)
    // The channels of the network, as the last LIST gave them
    Q_PROPERTY(ChannelListModel *channelList READ channelList CONSTANT)
    // The certificate of the server that could not be verified, and why:
    // CertificateInfo::describe(), with errors, changed (not the one
    // trusted before), host and port. Empty once connected, or trusted.
    Q_PROPERTY(QVariantMap rejectedCertificate READ rejectedCertificate NOTIFY rejectedCertificateChanged)
    // A message can be answered (IRCv3 +reply), reacted to (+draft/react):
    // connected, the server passes these tags on (message-tags, and its
    // CLIENTTAGDENY does not refuse them)
    Q_PROPERTY(bool canReply READ canReply NOTIFY tagsChanged)
    Q_PROPERTY(bool canReact READ canReact NOTIFY tagsChanged)
    // A message with an id can be deleted (IRCv3 draft/message-redaction):
    // the server says who may
    Q_PROPERTY(bool canRedact READ canRedact NOTIFY tagsChanged)
    // Marked away by the server (RPL_NOWAWAY), and with what
    Q_PROPERTY(bool away READ isAway NOTIFY awayChanged)
    Q_PROPERTY(QString awayMessage READ awayMessage NOTIFY awayChanged)
    // A bouncer (soju) with networks of its own, connected and all of them
    // listed: [{id, label (the name, or the host), name, host, port, tls,
    // nickname, username, realname, state, error}], in the order of their ids
    Q_PROPERTY(bool bouncer READ isBouncer NOTIFY bouncerChanged)
    Q_PROPERTY(QVariantList bouncerNetworks READ bouncerNetworkList NOTIFY bouncerChanged)
    // One of those networks, shown on its own: its id ("" for a server),
    // whether the bouncer is connected to it ("connected", "connecting",
    // "disconnected", "" when not known) and why not
    Q_PROPERTY(QString bouncerNetwork READ bouncerNetwork CONSTANT)
    Q_PROPERTY(QString bouncerState READ bouncerState NOTIFY bouncerStateChanged)
    Q_PROPERTY(QString bouncerError READ bouncerError NOTIFY bouncerStateChanged)

public:
    // Lines of history shown when a buffer is opened
    static constexpr int Backlog = 200;
    // The server's history (chathistory): messages asked at once (each
    // request waits its turn under flood control: few and large ones), those
    // shown of a conversation never seen here, and the most for one
    // conversation on connecting
    static constexpr int HistoryPage = 500;
    static constexpr int HistoryContext = 100;
    static constexpr int HistoryMax = 1000;

    IrcSession(const ServerConfig &config, MessageLog *log, QObject *parent = nullptr);

    QString name() const;
    QString host() const { return m_conn->settings().host; }
    // The encoding of the network's text (see TextEncoding)
    TextEncoding encoding() const { return m_conn->settings().encoding; }
    // What is said when characters went as "?", as the encoding does not
    // have them
    static QString unwritableNote(const TextEncoding &encoding);
    // Ours on the server; not connected, the one the next connection asks for
    QString nick() const;
    bool isConnected() const { return m_conn->state() == IrcConnection::Connected; }
    int state() const { return m_conn->state(); }
    QString logKey() const { return m_logKey; }

    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool collapsed);
    // Of the conversations not muted
    int unreadCount() const;
    bool hasMention() const;

    // What a channel or private conversation notifies (Buffer::notifyLevel),
    // kept for when it is open again; NotifyDefault forgets it
    void setNotifyLevel(Buffer *buffer, Buffer::NotifyLevel level);
    QHash<QString, Buffer::NotifyLevel> notifyLevels() const { return m_notifyLevels; }
    // As the settings write them: "#linux:none", "bob:all"...
    static QStringList formatNotifyLevels(const QHash<QString, Buffer::NotifyLevel> &levels);
    static QHash<QString, Buffer::NotifyLevel> parseNotifyLevels(const QStringList &entries);

    // The line of a netsplit in a channel: who quit, or (over) who came
    // back, all of them up to 15, otherwise the first 12 and how many others
    static QString splitText(bool over, const Netsplit &split, const QStringList &nicks);

    IrcConnection *connection() const { return m_conn; }
    Buffer *serverBuffer() const { return m_server; }
    ChannelListModel *channelList() const { return m_channelList; }
    // Asks the server for its channels (LIST), with the arguments of /list
    Q_INVOKABLE void requestChannelList(const QString &args = QString());
    QList<Buffer *> buffers() const { return m_buffers; }

    Buffer *findBuffer(const QString &name) const;
    Buffer *ensureBuffer(const QString &name, Buffer::Type type);
    void closeBuffer(Buffer *buffer);

    void sendInput(Buffer *buffer, const QString &text);
    // What sendInput() would send of this text to this buffer: its lines of
    // text (not the commands, nor the blank lines), and the messages they
    // make: one each (a long one in several), or one for all of them where
    // the server takes messages of several lines (IRCv3 draft/multiline),
    // more if they are too many for one
    struct Outgoing
    {
        int lines = 0;
        int messages = 0;
    };
    Outgoing outgoing(Buffer *buffer, const QString &text) const;

    // A line of a draft/multiline message as sent: its text, which follows
    // the line before it on the same line when `concat`
    struct MultilinePart
    {
        QString text;
        bool concat = false;

        bool operator==(const MultilinePart &) const = default;
    };
    // Lines of text as messages of several lines: each line of at most
    // lineBytes bytes (a longer one in several, concat), each message
    // within maxBytes and maxLines (0: no limit), without blank lines at
    // either end
    static QList<QList<MultilinePart>> multilineMessages(const QStringList &lines, int lineBytes, int maxBytes,
                                                         int maxLines);
    // A message of several lines received (a draft/multiline batch): its
    // lines joined, with the batch's tags. Each line as if alone when they
    // are not all PRIVMSGs or all NOTICEs, or are CTCP.
    static QList<IrcMessage> joinMultiline(const IrcMessage &start, const QList<IrcMessage> &lines);

    bool isChannel(const QString &name) const;

    // The channel modes of this network (ISUPPORT PREFIX and CHANMODES):
    // {mode, param ("nick", "mask", "value" or ""), symbol (ranks), description}
    Q_INVOKABLE QVariantList modeOptions() const;
    ChannelModeKinds modeKinds() const;

    // The settings of a channel (ChannelDialog). Its modes and when it was
    // created (Buffer::modes, created), asked of the server without showing
    // the answer
    Q_INVOKABLE void requestChannelModes(Buffer *channel);
    // One of its lists (Buffer::maskList), asked of the server likewise: "b"
    // bans, "e" ban exceptions, "I" invite exceptions
    Q_INVOKABLE void requestMaskList(Buffer *channel, const QString &mode);
    // A new topic; "" takes it away
    Q_INVOKABLE void setTopic(Buffer *channel, const QString &topic);
    // Sets or unsets a mode of a channel, with its value: the key, the
    // limit, a mask (the key known when it is unset without one)
    Q_INVOKABLE void setChannelMode(Buffer *channel, const QString &mode, bool set, const QString &value = QString());
    // The longest topic the server keeps, in bytes (ISUPPORT TOPICLEN); 0
    // when it did not say
    Q_INVOKABLE int topicLength() const;

    // DCC: a CTCP DCC request (or, `reply`, a CTCP reply) to someone
    void sendCtcp(const QString &nick, const QString &text, bool reply = false);
    // A line in a conversation (opened if need be): about DCC transfers
    Buffer *dccLine(const QString &bufferName, const QString &text, bool isError = false);
    // Our end of the connection, and our host as the server shows it
    QHostAddress localAddress() const { return m_conn->localAddress(); }
    QString ownHost() const;

    // The ignore masks that match someone of this network (empty: not ignored)
    Q_INVOKABLE QStringList ignoresOf(const QString &nick) const;
    // The ignore list: {mask, types ("everything" or "private notice"...)}
    Q_INVOKABLE QVariantList ignoreEntries() const;
    // Adds lines of an ignore list ("mask [type...]"): a mask already there
    // gets their types too. Returns how many changed the list.
    int addIgnores(const QStringList &lines);

    // Channels to join on (re)connection
    QStringList channelsToRestore() const { return m_autojoin; }

    ServerConfig config() const;
    // Returns true when the connection settings changed and need a reconnection
    bool applyConfig(const ServerConfig &config);
    // The secrets of the server (passwords, the proxy's too, commands on
    // connect), once read from the keychain
    void setSecrets(const QString &password, const QString &saslPassword, const QStringList &commands,
                    const QString &proxyPassword);
    // A line in the server's console
    void serverLine(const QString &text, bool isError = false);
    // A line of information (or an error) in one of the buffers, not logged
    void showLine(Buffer *buffer, const QString &text, bool isError = false);

    // adIRC's own commands (processCommand), in lower case, with their other
    // names (/j, /q...)
    static QStringList commandNames();
    // The personal commands (/alias), the client's, shared by its sessions
    void setAliases(Aliases *aliases) { m_aliases = aliases; }

    // What the scripts can do (ScriptManager). A message to a channel or to
    // someone, shown and logged as if typed (an action as with /me), or a
    // notice, each line of the text apart: false when not connected, or not
    // to a channel or a nick
    bool say(const QString &target, const QString &text, bool action = false);
    bool sendNotice(const QString &target, const QString &text);
    // The commands that the scripts add, run like adIRC's own: `run` returns
    // false when the command is not one of theirs; `names` lists them (/help)
    void setScriptCommands(const std::function<bool(Buffer *, const QString &, const QString &)> &run,
                           const std::function<QStringList()> &names);
    // The events that the scripts listen to ("message", "join", "raw"...):
    // only those are told (scriptEvent)
    void setScriptEvents(const QSet<QString> &types) { m_scriptEvents = types; }

    // What makes a message a highlight besides the nick (the notifier's), or
    // nothing
    void setHighlighter(const Highlighter *highlighter) { m_highlighter = highlighter; }

    // The friends, whose presence is followed on this network
    void setFriends(const QStringList &nicks);
    // What is known of a friend here: IrcConnection::Presence
    Q_INVOKABLE int presenceOf(const QString &nick) const;

    // Asks the server who someone is: whoisReceived() with the answer
    Q_INVOKABLE void whois(const QString &nick);

    // Creating an account on the network (IRCv3 draft/account-registration,
    // else NickServ REGISTER): what the server offers (connected, cap,
    // emailRequired, customAccountName, minPassword, maxPassword, nick)
    Q_INVOKABLE QVariantMap accountRegistration() const;
    // REGISTER, or NickServ REGISTER <password> <email>; the answers come
    // as registrationAnswered. The password is never shown nor logged.
    Q_INVOKABLE void registerAccount(const QString &account, const QString &email, const QString &password);
    // VERIFY, with the code the network sent (by e-mail...)
    Q_INVOKABLE void verifyAccount(const QString &account, const QString &code);
    // The channel or the nick of an irc:// link: the channel joined (with its
    // key) and shown, at once when registered, else once it is; the nick's
    // conversation opened; the server's console for none
    void openLinkTarget(const QString &target, bool user, const QString &key = QString());

    // The user read a conversation to its last message (shown, the window in
    // the foreground): the server is told, which tells the user's other
    // clients (draft/read-marker: soju, Ergo)
    void markRead(Buffer *buffer);

    bool canReply() const;
    bool canReact() const;
    // The user reacts to the message `msgid` of a conversation with `emoji`,
    // or takes back their reaction with it (+draft/react, +draft/unreact)
    Q_INVOKABLE void toggleReaction(Buffer *buffer, const QString &msgid, const QString &emoji);
    bool canRedact() const;
    // Asks the server to delete the message `msgid` of a conversation
    // (REDACT): it says so to everyone there, us included, or why not.
    // False when it cannot be asked.
    Q_INVOKABLE bool redact(Buffer *buffer, const QString &msgid);

    // The text being written in `buffer` changed (typed, or put there): the
    // conversation is told that the user is writing, has paused, or no
    // longer is (IRCv3 typing), at most every 3 s; nothing for a command.
    // Only where it reaches someone: a channel where the user may speak, a
    // person known to be on the network (in a channel with the user, a
    // friend online, or who wrote to them since connecting).
    void noteInput(Buffer *buffer, const QString &text);
    // The user no longer writes in `buffer` (another one shown): "done"
    // there, if it was told they were writing
    void leaveInput(Buffer *buffer);

    // Away from the computer (AutoAway): the server is told (AWAY with
    // `message`), and that the user is back; told again on each connection
    // while it lasts. An away of the user's own (/away) stays as it is, and
    // is told again on each connection too. The server's answers to these
    // are not shown.
    void setAutoAway(bool away, const QString &message);
    // What /away without a message says (the preferences' message)
    void setDefaultAwayMessage(const QString &message) { m_defaultAwayText = message; }
    bool isAway() const { return m_away; }
    QString awayMessage() const { return m_away ? m_awayText : QString(); }

    QVariantMap rejectedCertificate() const { return m_rejectedCertificate; }
    // The user trusts this certificate of the server (by its fingerprint),
    // or none any more
    void trustCertificate(const QString &fingerprint);
    void forgetCertificates();

    // The networks of a bouncer (soju.im/bouncer-networks), when this is the
    // connection to the bouncer itself: soju lists them after the welcome,
    // then tells what changes. isBouncer() once all came.
    bool isBouncer() const;
    QMap<QString, QHash<QString, QString>> bouncerNetworks() const { return m_bouncerNetworks; }
    QVariantList bouncerNetworkList() const;
    // Asks the bouncer to add a network, to change one (only the attributes
    // given: name, host, port, tls, nickname, username, realname, pass), to
    // remove one: bouncerReplied() or bouncerFailed() tells how it went
    Q_INVOKABLE void addBouncerNetwork(const QVariantMap &attributes);
    Q_INVOKABLE void changeBouncerNetwork(const QString &id, const QVariantMap &attributes);
    Q_INVOKABLE void removeBouncerNetwork(const QString &id);
    // When this is one of its networks: the bouncer's server (its logKey),
    // the network's id, and what the bouncer says of it
    QString bouncerKey() const { return m_bouncerKey; }
    QString bouncerNetwork() const { return m_conn->settings().bouncerNetwork; }
    QString bouncerState() const { return m_bouncerState; }
    QString bouncerError() const { return m_bouncerError; }
    void setBouncerState(const QString &state, const QString &error);

    // Name of a buffer in the log database
    static QString logName(const Buffer *buffer);
    static QString serverLogName() { return QStringLiteral("*"); }

signals:
    // An answer to registerAccount or verifyAccount: "success" (signed in to
    // the account), "verify" (a code to give), "failed" (code: why), or
    // "service" (what NickServ said)
    void registrationAnswered(const QString &state, const QString &account, const QString &code, const QString &text);
    void nameChanged();
    void nickChanged();
    void stateChanged();
    void tagsChanged();
    void awayChanged();
    void configChanged();
    void channelsChanged();
    void collapsedChanged();
    void unreadChanged();
    void notifyLevelsChanged();
    void buffersChanged();
    void bufferActivated(Buffer *buffer);
    void startupChannelJoined(Buffer *buffer);
    void bufferAboutToBeRemoved(Buffer *buffer);
    void closeRequested(Buffer *buffer);
    void ignoresChanged();
    // /list, or a LIST the user sent himself: the list is to be shown
    void channelListRequested();
    // A line added to one of the buffers (not the history from the logs)
    void messageAdded(Buffer *buffer, const MessageLine &line);
    // The message `msgid` of a conversation (its name in the logs) deleted
    // (draft/message-redaction), open or not
    void messageRedacted(const QString &conversation, const QString &msgid);
    // A conversation read up to `time` on another device of the user
    // (draft/read-marker)
    void readElsewhere(Buffer *buffer, const QDateTime &time);
    // DCC: a request (CTCP DCC) or a reply (a CTCP DCC notice) of someone
    void dccRequestReceived(const QString &nick, const QString &arguments);
    void dccReplyReceived(const QString &nick, const QString &arguments);
    // /dcc send (without a path: one is to be chosen), /dcc chat, /dcc
    void dccSendRequested(const QString &nick, const QString &path);
    void dccChatRequested(const QString &nick);
    void transfersRequested();
    // What the user types in a direct chat ("=nick")
    void directInput(Buffer *buffer, const QString &text, bool action);
    // Someone else changed nick
    void userRenamed(const QString &from, const QString &to);
    // The certificate of the server cannot be verified: not connected
    void certificateRejected();
    void rejectedCertificateChanged();
    // /notify nick, /unnotify nick: the friends list is to change
    void friendEdited(const QString &nick, bool add);
    // /friends: the friends are to be shown
    void friendsRequested();
    // /channel: the settings of a channel are to be shown
    void channelSettingsRequested(Buffer *channel);
    // Friends came online here (not those found online when connecting)
    void friendsCameOnline(const QStringList &nicks);
    // What is known of the friends here changed (presenceOf)
    void presenceChanged();
    // The answer to whois(): WhoisReply::toMap(), with channels as {name,
    // prefix, joined (we are there too)}, color (of the nick), and self
    void whoisReceived(const QVariantMap &whois);
    // The networks of the bouncer, or what is known of one, changed
    void bouncerChanged();
    void bouncerStateChanged();
    // The bouncer did what was asked of it: ADDNETWORK (`id`: the new
    // network), CHANGENETWORK or DELNETWORK
    void bouncerReplied(const QString &command, const QString &id);
    // It refused (FAIL BOUNCER): the command, why (INVALID_ATTRIBUTE...),
    // the attribute at fault when there is one, and its text
    void bouncerFailed(const QString &command, const QString &code, const QString &attribute, const QString &text);
    // Something happened on the network, of a type that the scripts listen
    // to (setScriptEvents): what they are told of it (ScriptManager). Not
    // the past (the server's history), nor what the ignored say; never a
    // password.
    void scriptEvent(const QString &type, const QVariantMap &event);

private:
    Buffer *createBuffer(const QString &name, Buffer::Type type);
    void watchBuffer(Buffer *buffer);
    void requestHistory(Buffer *buffer);
    void onHistoryLoaded(int requestId, const QList<LogEntry> &entries);
    void onLastSeenLoaded(int requestId, const QDateTime &time);
    bool isLogPending(const Buffer *buffer) const;
    void logLine(const Buffer *buffer, const MessageLine &line);

    // The history kept by the server (IRCv3 chathistory: soju, Ergo) or a
    // bouncer (ZNC): what was said while we were away, each line in its place
    bool hasServerHistory() const;
    // IRCv3 batches: those of history are gathered, then added at once.
    // True when the message was one of them, or a BATCH.
    bool handleBatch(const IrcMessage &m);
    // draft/multiline: the lines of a message of several lines, joined once
    // all came (then in the history batch they are in, if they are). True
    // when the message was one of them, or their BATCH.
    bool handleMultiline(const IrcMessage &m);
    // IRCv3 standard replies (FAIL, WARN, NOTE <command> <code>
    // [<context>...] <description>): their description, in the console and
    // where they belong. True when the message was one of them.
    bool handleStandardReply(const IrcMessage &m, const QDateTime &time);
    // Where the user gave this command (its name, upper case) a moment ago,
    // null if they did not
    Buffer *askedIn(const QString &command) const;
    // Where the server takes messages of several lines: its limits, a line
    // of lineBytes fitting in one. False where it does not.
    bool multilineLimits(int lineBytes, int *maxBytes, int *maxLines) const;
    // Lines of text to a channel or a person as one message (a batch),
    // where the server takes messages of several lines: false otherwise, and
    // for a line alone
    bool sendMultiline(Buffer *buffer, const QStringList &lines);
    void finishBatch(const QString &type, const QStringList &params, const QList<IrcMessage> &messages);
    // The netsplit a QUIT or a JOIN belongs to: its IRCv3 batch of this
    // type (netsplit, netjoin) or, for a QUIT, its reason
    Netsplit splitOf(const IrcMessage &m, const QString &batchType) const;
    // Someone of a channel left in a netsplit, or came back: told in one
    // line per channel, once no more come for a moment
    struct SplitLine
    {
        QString channel;
        Netsplit split;
        QDateTime time; // of the first
        QStringList nicks;
        // Of a return: the modes the server gives back meanwhile, shown after
        QList<MessageLine> after;
    };
    static void addToSplitLine(QList<SplitLine> &lines, const QString &channel, const Netsplit &split,
                               const QString &nick, const QDateTime &time);
    // A line of the server about a channel where some come back from a
    // netsplit: kept to follow the line of their return. False when none do.
    bool holdAfterSplitLine(const QString &channel, const MessageLine &line);
    void waitForSplitLines();
    void showSplitLines();
    // The answer to our CHATHISTORY, rather than lines the server sends of itself
    bool isAnswer(const QString &batchType, const QString &target) const;
    // What was said in a conversation since its last line before this connection
    void requestServerHistory(Buffer *buffer);
    void fetchHistory(const QString &target, const QDateTime &after);
    void addServerHistory(const QString &target, const QString &batchType, const QList<IrcMessage> &messages);
    // Lines of the server's history in their conversation: the buffer, or null
    Buffer *showHistory(const QString &target, const QString &batchType, QList<MessageLine> lines);
    // A message of the server's history as it is shown: false for what is
    // not (the ignored, CTCP requests and DCC offers of the past, our own
    // identification)
    bool historyLine(const IrcMessage &m, MessageLine *line) const;
    // REDACT <target> <msgid> [<reason>]: the conversation it is about
    // (the person for a private message to us), empty when it says none
    QString redactedConversation(const IrcMessage &m) const;
    // Its buffer, null when none is open
    Buffer *redactedIn(const IrcMessage &m) const;
    // The message a REDACT deletes: in the lines of `buffer`, and in the
    // logs even when its lines no longer have it or none is open (null)
    void applyRedaction(Buffer *buffer, const IrcMessage &m);
    // ... out of the logs of a conversation (open or not) and of the
    // messages for the user
    void forgetRedacted(const QString &conversation, const QString &msgid, const QString &by,
                        const QString &reason);
    // The REDACTs of a batch of history: the lines of the batch they delete
    // are deleted before they are shown
    void redactLines(QList<MessageLine> &lines, const QList<IrcMessage> &redactions) const;
    // At the end of the welcome: the conversations with something new since
    // the last connection (CHATHISTORY TARGETS, ZNC's *playback)
    void requestMissed();
    // At most `wanted` messages, within what the server gives at once
    int historyLimit(int wanted) const;
    void resetServerHistory();
    // The read markers shared by the user's clients (draft/read-marker):
    // MARKREAD from the server, the one of a private conversation asked for
    // (those of the channels come when they are joined)
    bool hasReadMarkers() const;
    void handleReadMarker(const IrcMessage &m);
    // Whether the server passes the client tag `tag` (without its "+") on
    bool clientTagAllowed(const QString &tag) const;
    // TAGMSG: someone's typing, a reaction to a message, or a reaction
    // taken back
    void handleTagMessage(const IrcMessage &m);
    // Where the user's typing may be told (noteInput)
    bool takesTyping(const Buffer *buffer) const;
    // Someone is on the network, as far as adIRC knows: in a channel with
    // the user, a friend online, or who wrote to them since connecting
    bool isPresent(const QString &nick) const;
    // The typing notifications due, sent if the connection is free; the
    // timer set for the next ones
    void sendTyping();
    // A message of ours went to `target`: it ends our typing there
    void noteMessageSent(const QString &target);
    // An error about a conversation whose last line from us was a typing
    // notification (someone not there, a channel that refuses it): it is
    // not shown, and none is sent there again before a message
    bool answersTyping(const IrcMessage &m);
    // AWAY to the server: `message`, or back (""); `quiet`: its answer is
    // not shown
    void sendAway(const QString &message, bool quiet);
    // The server's answer (305, 306): whether it is not to be shown
    bool noteAwayReply(bool away);
    // Kept with the message, in the logs too
    void applyReaction(Buffer *buffer, const QString &msgid, const QString &emoji, const QString &nick, bool add,
                       bool self);
    // An answer to one of the user's messages is for them: the line is a
    // highlight (the message answered here, or among `others`)
    void noteAnswerToUser(MessageLine &line, const Buffer *buffer, const QList<MessageLine> &others = {}) const;
    void requestReadMarker(const QString &target);
    void updateName();
    void addAutojoin(const QString &channel);
    void removeAutojoin(const QString &channel);

    // soju's networks: their list (a batch), what changes, the answers to
    // what was asked. True when the message was one of these.
    bool handleBouncer(const IrcMessage &m);
    // The connection to the bouncer itself: it has their capability, and is
    // bound to none of them
    bool isBouncerConnection() const;

    void handleMessage(const IrcMessage &m);
    // A message received, or joined from the lines of a batch
    void processMessage(const IrcMessage &m);
    void handleTextMessage(const IrcMessage &m, bool notice);
    void handleIsupport(const IrcMessage &m);
    // A reply to whois(), not shown: true when it is one
    bool handleWhois(const IrcMessage &m);
    bool handleUserInfo(const IrcMessage &m);
    void updateUser(const QString &nick, const std::function<void(UserInfo &)> &change, bool notify = true);
    void notifyUser(const QString &nick);
    // nick!user@host as far as it is known ("nick!@" otherwise)
    QString addressOf(const QString &nick) const;
    void ignoreCommand(Buffer *buffer, const QString &args);
    void notifyCommand(Buffer *buffer, const QString &args, bool remove);
    void onPresenceChanged(const QStringList &nicks, bool online, bool initial);
    void unignoreCommand(Buffer *buffer, const QString &args);
    void forgetUser(const QString &nick);
    void forgetAbsentUsers();
    void requestWho(Buffer *channel);
    // A MODE on a channel: its ranks, modes and lists as they become
    void applyChannelModes(Buffer *buffer, const QStringList &args, const QString &source, const QDateTime &time);
    // The replies about a channel's modes, topic and lists: true when one
    // was handled and is not to be shown
    bool handleChannelReply(const IrcMessage &m);
    void replyCtcp(const QString &nick, const QString &command, const QString &arg);
    void onStateChanged(IrcConnection::State state);
    void onRegistered();
    void runConnectCommands();
    // A login sent to a service (Q, X, NickServ...), in the connect commands
    // or by the user: the channels that need it wait for its answer
    void noteLoginSent(const QString &target, const QString &text);
    // The service answered, or the server says we are logged in: the
    // channels waiting, and those refused for want of a login, are joined
    void loginAnswered();
    void onLoginTimeout();
    // Why a server reply refuses us a channel (ERR_CHANNELISFULL...), ""
    // when it does not
    static QString joinRefusal(int code, const QString &channel);

    void processLine(Buffer *buffer, const QString &line);
    // A line of text written in the buffer: sent to its channel or person
    void sayText(Buffer *buffer, const QString &message);
    void processCommand(Buffer *buffer, const QString &command, const QString &args);
    // replyTo: the message it answers (IRCv3 +reply), with its first part
    void sendText(const QString &target, const QString &text, bool action, const QString &replyTo = {});
    void joinChannels(const QStringList &channels);

    MessageLine line(int kind, const QString &text, const QString &sender = {},
                     const QDateTime &time = {}) const;
    bool scriptsHear(const QString &type) const { return m_scriptEvents.contains(type); }
    // Who did it and when, for the scripts: nick, user, host, self, time
    // (milliseconds since 1970)
    QVariantMap scriptEventOf(const IrcMessage &m) const;
    void info(Buffer *buffer, const QString &text);
    void error(Buffer *buffer, const QString &text);
    bool mentionsMe(const QString &text) const;
    bool isHighlight(const QString &address, const QString &text) const;
    void updateNickPattern();
    void notifyNick();

    IrcConnection *m_conn;
    Buffer *m_server;
    ChannelListModel *m_channelList;
    QList<Buffer *> m_buffers;
    QPointer<MessageLog> m_log;
    QHash<int, QPointer<Buffer>> m_historyRequests;
    QString m_logKey;
    QString m_customName;
    QString m_networkName; // ISUPPORT NETWORK
    QStringList m_autojoin;
    QStringList m_commands;
    IgnoreList m_ignores;
    QSet<QString> m_silentEcho; // "target text" of connect commands, not to be shown when echoed
    std::function<bool(Buffer *, const QString &, const QString &)> m_runScriptCommand;
    std::function<QStringList()> m_scriptCommandNames;
    QSet<QString> m_scriptEvents;
    bool m_autoConnect = true;
    QVariantMap m_rejectedCertificate;
    bool m_collapsed = false;
    QHash<QString, Buffer::NotifyLevel> m_notifyLevels;
    QRegularExpression m_nickPattern;
    QString m_shownNick; // nick(), as last told
    // The nick asked with /nick, and where: told there if refused
    QString m_nickAsked;
    QPointer<Buffer> m_nickAskedIn;
    // The buffer of the input being sent, and where each command was last
    // given (by its name, upper case), and when: the standard replies to it
    // are told there
    struct Asked {
        QPointer<Buffer> buffer;
        QElapsedTimer since;
    };
    QPointer<Buffer> m_inputIn;
    QHash<QString, Asked> m_askedIn;
    // Where lines went with "?" for characters the encoding does not have,
    // to be told once
    QList<QPointer<Buffer>> m_unwritableIn;
    void showUnwritable();
    const Highlighter *m_highlighter = nullptr;
    QStringList m_focusOnJoin;
    // The channel of a link opened before the registration, and its key
    QString m_linkChannel;
    QString m_linkKey;
    // An account being created: by NickServ (its answers for a minute)
    bool handleRegistration(const IrcMessage &m);
    QString m_registering;
    bool m_registeringByService = false;
    QElapsedTimer m_registeringSince;
    // The service whose answer to a login is awaited (lower-case nick, ""
    // for none), and the channels to join once it answered. After
    // kLoginWaitMs they are joined anyway. Its answers are heard a while
    // longer (m_loginLate), for the channels refused meanwhile
    QString m_loginService;
    QStringList m_joinAfterLogin;
    QTimer m_loginTimer;
    bool m_loginLate = false;
    // Channels refused for want of a login (477): joined again once
    // logged in
    QStringList m_needLogin;
    bool m_firstRegistration = true;
    bool m_focusNextJoin = false;
    // Friends found online once connected (MONITOR, then ISON), told in one line
    QStringList m_friendsFound;
    QTimer m_friendsFoundTimer;
    // Netsplits: the lines waiting to be shown (SplitLine), then who left
    // in one, by lower-case nick, with the channels they were in (lower
    // case), until they come back
    QList<SplitLine> m_splitQuits;
    QList<SplitLine> m_splitJoins;
    struct SplitAway
    {
        Netsplit split;
        QDateTime time;
        QStringList channels;
    };
    QHash<QString, SplitAway> m_splitAway;
    // The IRCv3 batches netsplit and netjoin not ended yet, by reference:
    // their type and servers
    QHash<QString, std::pair<QString, Netsplit>> m_splitBatches;
    QTimer m_splitTimer;
    QElapsedTimer m_splitWaiting;

    // ISUPPORT
    QString m_chanTypes = QStringLiteral("#&");
    // ISUPPORT BOT: the user mode and WHO flag of bots
    QChar m_botMode;
    QPointer<Aliases> m_aliases;
    int m_aliasDepth = 0;
    bool runAlias(Buffer *buffer, const QString &command, const QString &args);
    bool isBot(const IrcMessage &m, const QString &nick) const;
    QString m_prefixModes = QStringLiteral("ov");
    QString m_prefixSymbols = QStringLiteral("@+");
    QString m_chanModesA = QStringLiteral("beI");
    QString m_chanModesB = QStringLiteral("k");
    QString m_chanModesC = QStringLiteral("l");
    QString m_chanModesD = QStringLiteral("imnpst");
    bool m_whox = false;

    // What is known about the people of our channels, by lower-case nick
    QHash<QString, UserInfo> m_users;
    // IRCv3 typing: what each conversation is told of the user's, when the
    // next notifications are due, the conversations whose last line from us
    // was one (lower-case, when), those that refused one, and the people
    // who wrote to the user since connecting (lower-case)
    QHash<Buffer *, Typing::Outgoing> m_typingOut;
    QTimer m_typingTimer;
    QHash<QString, qint64> m_typingLast;
    QSet<QString> m_typingRefused;
    QSet<QString> m_heardFrom;
    // Away: as the server says (306, 305) and with what; the user's own
    // (/away), what adIRC wants (AutoAway), whether it told this
    // connection, and until when the server's answers to adIRC's AWAY
    // are not shown
    bool m_away = false;
    QString m_awayText;
    QString m_userAway;
    bool m_autoAway = false;
    QString m_autoAwayText;
    bool m_autoAwaySent = false;
    QString m_defaultAwayText;
    QList<QDeadlineTimer> m_quietAway;
    QSet<QString> m_whoOnJoin;  // channels just joined: WHO after NAMES
    QSet<QString> m_whoPending; // channels whose WHO replies are not shown
    // The settings of channels asked by adIRC, by lower-case channel: the
    // answers are not shown. Their modes (RPL_CHANNELMODEIS), then when they
    // were created (RPL_CREATIONTIME, which follows); their lists, in the
    // order they were asked.
    QSet<QString> m_modeRequests;
    QString m_creationRequest;
    QHash<QString, QList<QChar>> m_listRequests;

    // whois() asked, by lower-case nick: the replies until the end
    struct PendingWhois
    {
        int count = 0; // asked again before the answer
        WhoisReply reply;
    };
    QHash<QString, PendingWhois> m_whois;

    // The server's history
    struct Batch
    {
        QString type;
        QStringList params;
        QList<IrcMessage> messages;
    };
    QHash<QString, Batch> m_batches; // history batches not ended yet, by reference
    // The messages of several lines being received, by reference
    struct MultilineBatch
    {
        IrcMessage start; // the BATCH
        QList<IrcMessage> lines;
    };
    QHash<QString, MultilineBatch> m_multiline;
    int m_multilineSent = 0; // the reference of ours
    // A bouncer's playback, kept until the logs tell when the last line was
    QList<Batch> m_heldBatches;
    // Asked of the server, by lower-case target: from when, how many came
    struct HistoryFetch
    {
        QDateTime after;
        int received = 0;
        int limit = 0; // asked of the last request: when fewer came, no more are left
        QList<MessageLine> lines; // shown once all have come
        QList<IrcMessage> redactions; // their REDACTs, applied then
    };
    QHash<QString, HistoryFetch> m_historyFetches;
    QSet<QString> m_historyAsked; // lower-case targets, this connection
    // The time of the last message of a conversation before this connection
    // (invalid: none); not there yet for those whose logs are being read
    QHash<const Buffer *, QDateTime> m_historyAfter;
    QSet<const Buffer *> m_historyAfterLogs; // to be asked once their logs are read
    QDateTime m_lastSeen;     // the newest line logged on this network
    bool m_lastSeenKnown = false;
    int m_lastSeenRequest = 0;
    QDateTime m_seenBefore;   // m_lastSeen when this connection began
    bool m_seenBeforeKnown = false;
    QDateTime m_welcomeTime;  // 001
    bool m_missedAsked = false;
    bool m_missedWaiting = false; // for the logs to say when the last connection ended
    // Read up to when, by lower-case target, as the server said or was told
    // (this connection), for conversations not open yet too
    QHash<QString, QDateTime> m_readMarkers;
    QSet<QString> m_readMarkersAsked; // lower-case targets, this connection

    // The bouncer's networks, by id; the reference of the batch of their
    // list being received, and the ids in it; whether all of them came
    // since connected
    QMap<QString, QHash<QString, QString>> m_bouncerNetworks;
    QString m_bouncerBatch;
    QSet<QString> m_bouncerBatchIds;
    bool m_bouncerListed = false;
    // One of them: the bouncer's server, and what it says of this network
    QString m_bouncerKey;
    QString m_bouncerState;
    QString m_bouncerError;
};
