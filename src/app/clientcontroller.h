// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "bufferlistmodel.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include "aliases.h"
#include "clientconfig.h"
#include "stspolicies.h"
#include <QtQml/qqmlregistration.h>

class Announcer;
class AutoAway;
class ConversationExport;
class DccManager;
class IrcSession;
class LinkList;
class LinkPreviewer;
class LogSearch;
class MentionList;
class MessageLog;
class Notifier;
class ScriptManager;
class SecretStore;
class ServerSecrets;
class SpellChecker;
struct ServerConfig;
Q_MOC_INCLUDE("announcer.h")
Q_MOC_INCLUDE("conversationexport.h")
Q_MOC_INCLUDE("dccmanager.h")
Q_MOC_INCLUDE("ircsession.h")
Q_MOC_INCLUDE("linklist.h")
Q_MOC_INCLUDE("linkpreviewer.h")
Q_MOC_INCLUDE("logsearch.h")
Q_MOC_INCLUDE("mentionlist.h")
Q_MOC_INCLUDE("notifier.h")
Q_MOC_INCLUDE("scriptmanager.h")
Q_MOC_INCLUDE("spellchecker.h")

// Entry point for the QML UI ("Client" singleton): sessions, current
// buffer, user input, logs and persistence of the server list.
class ClientController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Client)
    QML_SINGLETON
    Q_PROPERTY(BufferListModel *buffers READ buffers CONSTANT)
    Q_PROPERTY(Buffer *currentBuffer READ currentBuffer WRITE setCurrentBuffer NOTIFY currentBufferChanged)
    Q_PROPERTY(QList<IrcSession *> sessions READ sessions NOTIFY sessionsChanged)
    // The servers the user set: the sessions without the networks of the
    // bouncers (soju), shown on their own but set on the bouncer
    Q_PROPERTY(QList<IrcSession *> servers READ servers NOTIFY sessionsChanged)
    Q_PROPERTY(int sessionCount READ sessionCount NOTIFY sessionsChanged)
    Q_PROPERTY(LogSearch *logSearch READ logSearch CONSTANT)
    // A conversation of the logs written to a file
    Q_PROPERTY(ConversationExport *exporter READ exporter CONSTANT)
    // The messages meant for the user, on every network
    Q_PROPERTY(MentionList *mentions READ mentions CONSTANT)
    // The links posted in a conversation (the links panel)
    Q_PROPERTY(LinkList *links READ links CONSTANT)
    // Alerts for mentions and private messages, and their settings
    Q_PROPERTY(Notifier *notifier READ notifier CONSTANT)
    // What screen readers are told as it comes, and its setting
    Q_PROPERTY(Announcer *announcer READ announcer CONSTANT)
    // Away from the computer: the servers told, the recap on the return
    Q_PROPERTY(AutoAway *away READ away CONSTANT)
    // Files and direct chats (DCC), and their settings
    Q_PROPERTY(DccManager *dcc READ dcc CONSTANT)
    // The previews of links, loaded when the user asks for them
    Q_PROPERTY(LinkPreviewer *previews READ previews CONSTANT)
    // The user's scripts (the profile's scripts folder)
    Q_PROPERTY(ScriptManager *scripts READ scripts CONSTANT)
    // The spelling of what the user writes
    Q_PROPERTY(SpellChecker *spelling READ spelling CONSTANT)
    // Where the passwords and commands on connect are kept: the system's
    // keychain ("Windows Credential Manager"...), or "" when there is none
    // (they stay in adIRC.ini)
    Q_PROPERTY(QString keychainName READ keychainName NOTIFY languageChanged)
    // The languages of the interface, English first: [{code, name}], each
    // name in its language
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    // The name of the system's language, or English if adIRC does not speak it
    Q_PROPERTY(QString systemLanguageName READ systemLanguageName CONSTANT)
    Q_PROPERTY(QString logPath READ logPath CONSTANT)
    // Whether the conversations are to be logged ([logging] enabled):
    // applied the next time adIRC starts; logPath tells whether they are now
    Q_PROPERTY(bool loggingEnabled READ loggingEnabled WRITE setLoggingEnabled NOTIFY loggingEnabledChanged)
    Q_PROPERTY(QString profilePath READ profilePath CONSTANT)
    // The profile's settings file, for the QML Settings
    Q_PROPERTY(QUrl settingsUrl READ settingsUrl CONSTANT)
    // Whether the manual was installed with adIRC (Help › Documentation)
    Q_PROPERTY(bool hasManual READ hasManual CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    // What is meant for the user and not seen yet: the mentions of their
    // nick and the private messages, as the notifier's settings choose, in
    // the conversations they are not looking at, and in the one shown while
    // adIRC is in the background. On adIRC's icon if the notifier's badge
    // setting is on: the taskbar button, the Dock, the launcher (Qt), and
    // the icon of the notification area (QML).
    Q_PROPERTY(int mentionCount READ mentionCount NOTIFY mentionCountChanged)
    // The other clients whose settings can be imported (HexChat, mIRC):
    // [{id, name, folder ("" when not on this system)}], those found first
    Q_PROPERTY(QVariantList importClients READ importClients CONSTANT)
    // The friends: their presence is followed on every network
    Q_PROPERTY(QStringList friends READ friends NOTIFY friendsChanged)
    // The personal commands: name, expansion (the suggestions of the input)
    Q_PROPERTY(QVariantList aliases READ aliasList NOTIFY aliasesChanged)
    // adIRC is quitting (Quit, the system's logoff): Qt closes the window
    // first, which must then close for good rather than hide
    Q_PROPERTY(bool quitting READ quitting NOTIFY quittingChanged)

public:
    explicit ClientController(QObject *parent = nullptr);
    ~ClientController() override;

    BufferListModel *buffers() const { return m_buffers; }
    Buffer *currentBuffer() const { return m_current; }
    void setCurrentBuffer(Buffer *buffer);
    QList<IrcSession *> sessions() const { return m_sessions; }
    QList<IrcSession *> servers() const;
    int sessionCount() const { return int(m_sessions.size()); }
    LogSearch *logSearch() const { return m_logSearch; }
    ConversationExport *exporter() const { return m_exporter; }
    MentionList *mentions() const { return m_mentions; }
    LinkList *links() const { return m_links; }
    Notifier *notifier() const { return m_notifier; }
    Announcer *announcer() const { return m_announcer; }
    AutoAway *away() const { return m_away; }
    DccManager *dcc() const { return m_dcc; }
    LinkPreviewer *previews() const { return m_previews; }
    ScriptManager *scripts() const { return m_scripts; }
    SpellChecker *spelling() const { return m_spelling; }
    QString keychainName() const;
    QString logPath() const;
    bool loggingEnabled() const;
    void setLoggingEnabled(bool enabled);
    QString profilePath() const;
    // Shows the profile's folder (settings and logs) in the file manager
    Q_INVOKABLE void openProfileFolder() const;
    QUrl settingsUrl() const;
    bool hasManual() const;
    // Opens the manual in the browser, in the language of the interface
    Q_INVOKABLE void openManual() const;
    // A link clicked: an irc:// or ircs:// one in adIRC (the network that
    // answers it connected if need be, its channel joined or its nick's
    // conversation opened; ircLinkUnknown when no network does), another
    // in the browser
    Q_INVOKABLE void openLink(const QString &link);
    // adIRC as the program of the system for irc:// links (Preferences):
    // 0 not possible here, 1 another program or none, 2 this adIRC
    Q_INVOKABLE int linkHandlerState() const;
    // The STS policy of a server's host (Servers and channels): port and
    // end, as the interface shows them; empty without one
    Q_INVOKABLE QVariantMap stsPolicy(IrcSession *session) const;
    // The personal commands as Preferences › Scripts edits them: a line each,
    // "name = command"; the lines refused come back
    Q_INVOKABLE QString aliasesText() const;
    QVariantList aliasList() const;
    Q_INVOKABLE QStringList setAliasesText(const QString &text);
    Q_INVOKABLE bool setLinkHandler(bool on);
    // Puts a text on the clipboard (a link copied)
    Q_INVOKABLE void copyText(const QString &text) const;
    QString version() const;
    QString qtVersion() const;
    QVariantList languages() const;
    int mentionCount() const { return m_mentionCount; }
    QVariantList importClients() const { return m_importClients; }
    QString systemLanguageName() const;
    bool quitting() const { return m_quitting; }

    QStringList friends() const { return m_friends; }
    Q_INVOKABLE bool isFriend(const QString &nick) const;
    // False when there is nothing to change, or it is not a nick
    Q_INVOKABLE bool addFriend(const QString &nick);
    Q_INVOKABLE bool removeFriend(const QString &nick);
    // For the friends window, a friend: {nick, online (the names of the
    // networks where they are), offline (where they are not), session (the
    // first where they are online, or null)}
    Q_INVOKABLE QVariantList friendList() const;

    // What another client's settings in a folder ("": its folder on this
    // system) hold, for the import window, never a password: {client,
    // clientName, found, folder, networks: [{index, name, host, port, tls,
    // nick, channels, keyedChannelsLeftOut, commands (how many),
    // commandsLeftOut, scriptedCommandsLeftOut, autoConnect, login ("",
    // "sasl", "external", "password", "nickserv", "other", "unknown"),
    // saslUser, used, existing (already in adIRC)}], friends, ignores,
    // ignoreExceptionsLeftOut, highlightWords, highlightExceptions,
    // alwaysHighlightLeftOut, highlightsLeftOut}. The friends and
    // highlights are those adIRC does not have yet.
    Q_INVOKABLE QVariantMap readClientConfig(const QString &client, const QString &folder) const;
    // Takes them over: the networks chosen (their index in
    // readClientConfig's list), as servers not connected yet, and if asked
    // the friends, the ignore list (on every network) and the highlighted
    // words. Returns what was done: {networks: [{name, session,
    // autoConnect, notes (what is left to the user)}], channels, friends,
    // ignores, ignoreNetworks, highlightWords, highlightExceptions, leftOut}
    Q_INVOKABLE QVariantMap importClientConfig(const QString &client, const QString &folder,
                                               const QVariantList &networks, bool friends, bool ignores,
                                               bool highlights);

    // Server configuration, as maps: name, host, port, tls, nick, user, realName,
    // password, saslUser, saslPassword, channels, commands, ignores, autoConnect;
    // serverConfig() adds secretsError: why the passwords and commands could
    // not be read from the keychain
    Q_INVOKABLE IrcSession *addServer(const QVariantMap &config);
    Q_INVOKABLE QVariantMap defaults() const;
    Q_INVOKABLE QVariantMap serverConfig(IrcSession *session) const;
    // Returns true when a reconnection is needed to apply the changes
    Q_INVOKABLE bool updateServer(IrcSession *session, const QVariantMap &config);
    // A bouncer goes with its networks (their logs stay)
    Q_INVOKABLE void removeServer(IrcSession *session);
    // An account created on the network: adIRC signs in to it from now on
    // (SASL), its password in the keychain as the others
    Q_INVOKABLE void useAccount(IrcSession *session, const QString &account, const QString &password);
    // The bouncer's server of one of its networks, null for a server
    Q_INVOKABLE IrcSession *bouncerOf(IrcSession *session) const;
    // Gives up the passwords and commands that could not be read
    Q_INVOKABLE void forgetSecrets(IrcSession *session);
    // Trusts this certificate of the server (IrcSession::rejectedCertificate),
    // and connects; or no certificate any more
    Q_INVOKABLE void trustCertificate(IrcSession *session, const QString &fingerprint);
    Q_INVOKABLE void forgetCertificates(IrcSession *session);
    // A client certificate file, for the server dialog: CertificateInfo,
    // and error (why it cannot be used, "" when it can)
    Q_INVOKABLE QVariantMap clientCertificateInfo(const QString &path) const;
    // The path of a file chosen in a file dialog
    Q_INVOKABLE QString localPath(const QUrl &url) const;
    Q_INVOKABLE void connectServer(IrcSession *session);
    Q_INVOKABLE void disconnectServer(IrcSession *session);
    Q_INVOKABLE void reconnectServer(IrcSession *session);
    Q_INVOKABLE void setAllCollapsed(bool collapsed);
    // The theme: scheme ("dark", "light" or "system") for the title bar and
    // the dialogs of the system, and the colors of the HTML of the messages
    // (IrcFormatter::ThemeColors: link, code, codeBackground, text,
    // background, match, matchBackground)
    Q_INVOKABLE void setTheme(const QString &scheme, const QVariantMap &colors);
    // The language of the interface (view/language: "system", "en", "fr"...),
    // at once: what is shown is translated again, the messages already
    // written stay as they are
    Q_INVOKABLE void setLanguage(const QString &setting);

    Q_INVOKABLE void sendInput(const QString &text, Buffer *buffer = nullptr);
    // The text being written in the current conversation changed (typed, or
    // put there): the others there may be told that the user is writing
    // (IRCv3 typing, IrcSession::noteInput)
    Q_INVOKABLE void noteInput(const QString &text, Buffer *buffer = nullptr);
    // What sendInput() would send of this text in the current conversation:
    // {lines, messages} (IrcSession::outgoing)
    Q_INVOKABLE QVariantMap outgoing(const QString &text, Buffer *buffer = nullptr) const;
    // A conversation shown in a window of its own, or no longer: it counts
    // no unread message there, and is read as it comes while that window
    // is in front (active)
    Q_INVOKABLE void showApart(Buffer *buffer, bool shown);
    Q_INVOKABLE void readApart(Buffer *buffer);
    Q_INVOKABLE void runCommand(Buffer *buffer, const QString &text);
    // Text as an input shows its formatting codes (InputFormatter: ␂ bold,
    // ␃ color...), and back
    Q_INVOKABLE QString toMarkers(const QString &text) const;
    Q_INVOKABLE QString fromMarkers(const QString &text) const;
    Q_INVOKABLE void closeBuffer(Buffer *buffer);
    Q_INVOKABLE void openQuery(const QString &nick);
    // On that network
    Q_INVOKABLE void openQueryOn(IrcSession *session, const QString &nick);
    Q_INVOKABLE void openLogBuffer(const QString &network, const QString &buffer);

    // skipFolded: ignore the buffers of collapsed servers (sidebar layout)
    Q_INVOKABLE void selectRelative(int delta, bool skipFolded = false);
    Q_INVOKABLE void selectNextUnread();
    // What a channel or private conversation notifies (Buffer::NotifyLevel):
    // the level the settings give it already leaves it to them
    Q_INVOKABLE void setNotifyLevel(Buffer *buffer, int level);
    Q_INVOKABLE QVariantList searchBuffers(const QString &query) const;

signals:
    // An irc:// link to a network not in adIRC: host, port, tls, channel,
    // to propose it in the window to connect, never connected by itself
    void ircLinkUnknown(const QVariantMap &link);
    void currentBufferChanged();
    void sessionsChanged();
    void quittingChanged();
    void loggingEnabledChanged();
    // /list: the channel list of a network is to be shown
    void channelListRequested(IrcSession *session);
    // The certificate of a server cannot be verified: the user is to decide
    void certificateRejected(IrcSession *session);
    void friendsChanged();
    void aliasesChanged();
    // Friends came or went somewhere (friendList)
    void friendPresenceChanged();
    // /friends: the friends window is to be shown
    void friendsRequested();
    // Who someone is on that network (IrcSession::whoisReceived)
    void whoisReceived(IrcSession *session, const QVariantMap &whois);
    // /channel: the settings of a channel are to be shown
    void channelSettingsRequested(Buffer *channel);
    void languageChanged();
    void mentionCountChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // connectNow: as the configuration says (autoConnect), or not yet;
    // position: among the sessions, the end when -1
    IrcSession *createSession(const ServerConfig &config, bool connectNow = true, int position = -1);
    // Without saving: the bouncer's networks stay (removeServer takes them)
    void dropSession(IrcSession *session);
    // The networks of a bouncer (soju), each a session of its own after the
    // bouncer's: those it lists are added, those it no longer has removed,
    // those waiting for it connected
    QList<IrcSession *> networksOf(const IrcSession *bouncer) const;
    void syncBouncer(IrcSession *bouncer);
    // A network of a bouncer, with the bouncer's connection settings as
    // they are now (its passwords read), bound to its network
    ServerConfig networkConfig(const IrcSession *bouncer, ServerConfig network) const;
    // The network `id` of a bouncer, just added from here: shown once there
    void showNetwork(IrcSession *bouncer, const QString &id);
    // The passwords of the server are still being read: it connects once
    // they are. False when they are not.
    bool connectWhenRead(IrcSession *session);
    IrcSession *sessionForLogKey(const QString &key) const;
    // Another client's folder on this system (importClients), "" if none
    QString importFolder(const QString &client) const;
    void updateSearchTarget();
    // Counts the mentions again once the events of the moment are handled
    void scheduleMentionCount();
    void updateMentionCount();
    // The current buffer read to its last message, while the window is in
    // the foreground: the server and the user's other clients are told
    // (IrcSession::markRead); `away`: what came before the window went to
    // the background was seen
    void markCurrentRead(bool away = false);
    // Read on another device: what the current buffer shows in the
    // background is no longer new
    void readElsewhere(Buffer *buffer, const QDateTime &time);
    // The sessions told what AutoAway wants (away or back, its message)
    void applyAway();
    void loadSettings();
    void saveSettings() const;
    void scheduleSave();
    void shutdown();

    BufferListModel *m_buffers;
    MessageLog *m_log = nullptr;
    LogSearch *m_logSearch = nullptr;
    ConversationExport *m_exporter = nullptr;
    MentionList *m_mentions = nullptr;
    LinkList *m_links = nullptr;
    Notifier *m_notifier = nullptr;
    Announcer *m_announcer = nullptr;
    AutoAway *m_away = nullptr;
    DccManager *m_dcc = nullptr;
    LinkPreviewer *m_previews = nullptr;
    ScriptManager *m_scripts = nullptr;
    SpellChecker *m_spelling = nullptr;
    SecretStore *m_secretStore = nullptr;
    ServerSecrets *m_secrets = nullptr;
    // Servers to connect once their secrets are read from the keychain
    QSet<QString> m_connectWhenLoaded;
    // Networks of bouncers to connect once their bouncer lists them, and
    // the one to show once there (logKeys)
    QSet<QString> m_awaitingBouncer;
    QString m_networkToShow;
    // Bouncers told that their networks need SASL, this connection
    QSet<QString> m_bouncersWithoutSasl;
    QStringList m_friends;
    // IRCv3 STS: the servers' policies, by host ([sts] in adIRC.ini)
    StsPolicies m_sts;
    // The personal commands (/alias), shared by the sessions
    Aliases *m_aliases = nullptr;
    QList<ClientConfig::Alias> newAliases(const ClientConfig &config) const;
    void applySts(const QString &host);
    void applyStsTo(IrcSession *session);
    QList<IrcSession *> m_sessions;
    QPointer<Buffer> m_current;
    QTimer m_saveTimer;
    // What comes in the current buffer is told read at most this often
    QTimer m_readTimer;
    bool m_shutdown = false;
    bool m_quitting = false;
    int m_mentionCount = 0;
    // Mentions in the current buffer while adIRC was in the background
    int m_unseenInCurrent = 0;
    bool m_mentionCountScheduled = false;
    // The number on adIRC's icon, -1 before the first one
    qint64 m_badge = -1;
    QVariantList m_importClients;
};
