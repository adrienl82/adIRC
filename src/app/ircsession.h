// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "ignorelist.h"
#include "ircconnection.h"
#include "logstore.h"
#include "whois.h"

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
    bool autoConnect = true;
    bool collapsed = false;             // folded in the sidebar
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

public:
    // Lines of history shown when a buffer is opened
    static constexpr int Backlog = 200;

    IrcSession(const ServerConfig &config, MessageLog *log, QObject *parent = nullptr);

    QString name() const;
    QString host() const { return m_conn->settings().host; }
    QString nick() const { return m_conn->nick(); }
    bool isConnected() const { return m_conn->state() == IrcConnection::Connected; }
    int state() const { return m_conn->state(); }
    QString logKey() const { return m_logKey; }

    bool isCollapsed() const { return m_collapsed; }
    void setCollapsed(bool collapsed);
    int unreadCount() const;
    bool hasMention() const;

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

    bool isChannel(const QString &name) const;

    // The channel modes of this network (ISUPPORT PREFIX and CHANMODES):
    // {mode, param ("nick", "mask", "value" or ""), symbol (ranks), description}
    Q_INVOKABLE QVariantList modeOptions() const;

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
    // The secrets of the server (passwords, commands on connect), once read
    // from the keychain
    void setSecrets(const QString &password, const QString &saslPassword, const QStringList &commands);
    // A line in the server's console
    void serverLine(const QString &text, bool isError = false);

    // What makes a message a highlight besides the nick (the notifier's), or
    // nothing
    void setHighlighter(const Highlighter *highlighter) { m_highlighter = highlighter; }

    // The friends, whose presence is followed on this network
    void setFriends(const QStringList &nicks);
    // What is known of a friend here: IrcConnection::Presence
    Q_INVOKABLE int presenceOf(const QString &nick) const;

    // Asks the server who someone is: whoisReceived() with the answer
    Q_INVOKABLE void whois(const QString &nick);

    QVariantMap rejectedCertificate() const { return m_rejectedCertificate; }
    // The user trusts this certificate of the server (by its fingerprint),
    // or none any more
    void trustCertificate(const QString &fingerprint);
    void forgetCertificates();

    // Name of a buffer in the log database
    static QString logName(const Buffer *buffer);
    static QString serverLogName() { return QStringLiteral("*"); }

signals:
    void nameChanged();
    void nickChanged();
    void stateChanged();
    void configChanged();
    void channelsChanged();
    void collapsedChanged();
    void unreadChanged();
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
    // Friends came online here (not those found online when connecting)
    void friendsCameOnline(const QStringList &nicks);
    // What is known of the friends here changed (presenceOf)
    void presenceChanged();
    // The answer to whois(): WhoisReply::toMap(), with channels as {name,
    // prefix, joined (we are there too)}, color (of the nick), and self
    void whoisReceived(const QVariantMap &whois);

private:
    Buffer *createBuffer(const QString &name, Buffer::Type type);
    void watchBuffer(Buffer *buffer);
    void requestHistory(Buffer *buffer);
    void onHistoryLoaded(int requestId, const QList<LogEntry> &entries);
    void logLine(const Buffer *buffer, const MessageLine &line);
    void updateName();
    void addAutojoin(const QString &channel);
    void removeAutojoin(const QString &channel);

    void handleMessage(const IrcMessage &m);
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
    void applyChannelModes(Buffer *buffer, const QStringList &args);
    void replyCtcp(const QString &nick, const QString &command, const QString &arg);
    void onStateChanged(IrcConnection::State state);
    void onRegistered();
    void runConnectCommands();

    void processLine(Buffer *buffer, const QString &line);
    void processCommand(Buffer *buffer, const QString &command, const QString &args);
    void sendText(const QString &target, const QString &text, bool action);
    void joinChannels(const QStringList &channels);

    MessageLine line(int kind, const QString &text, const QString &sender = {},
                     const QDateTime &time = {}) const;
    void info(Buffer *buffer, const QString &text);
    void error(Buffer *buffer, const QString &text);
    bool mentionsMe(const QString &text) const;
    bool isHighlight(const QString &address, const QString &text) const;
    void updateNickPattern();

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
    bool m_autoConnect = true;
    QVariantMap m_rejectedCertificate;
    bool m_collapsed = false;
    QRegularExpression m_nickPattern;
    const Highlighter *m_highlighter = nullptr;
    QStringList m_focusOnJoin;
    bool m_firstRegistration = true;
    bool m_focusNextJoin = false;
    // Friends found online once connected (MONITOR, then ISON), told in one line
    QStringList m_friendsFound;
    QTimer m_friendsFoundTimer;

    // ISUPPORT
    QString m_chanTypes = QStringLiteral("#&");
    QString m_prefixModes = QStringLiteral("ov");
    QString m_prefixSymbols = QStringLiteral("@+");
    QString m_chanModesA = QStringLiteral("beI");
    QString m_chanModesB = QStringLiteral("k");
    QString m_chanModesC = QStringLiteral("l");
    QString m_chanModesD = QStringLiteral("imnpst");
    bool m_whox = false;

    // What is known about the people of our channels, by lower-case nick
    QHash<QString, UserInfo> m_users;
    QSet<QString> m_whoOnJoin;  // channels just joined: WHO after NAMES
    QSet<QString> m_whoPending; // channels whose WHO replies are not shown

    // whois() asked, by lower-case nick: the replies until the end
    struct PendingWhois
    {
        int count = 0; // asked again before the answer
        WhoisReply reply;
    };
    QHash<QString, PendingWhois> m_whois;
};
