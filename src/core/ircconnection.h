// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ircmessage.h"
#include "scram.h"

#include <QHash>
#include <QHostAddress>
#include <QDateTime>
#include <QObject>
#include <QSet>
#include <QSslCertificate>
#include <QSslError>
#include <QTimer>

#include <optional>

class QSslSocket;

// One connection to an IRC server: TLS transport, registration,
// IRCv3 capability negotiation, SASL (EXTERNAL with our certificate;
// SCRAM-SHA-512 or SCRAM-SHA-256 with an account and password, where the
// server offers it, else PLAIN), keepalive, flood control and automatic
// reconnection.
//
// Certificates: a server whose certificate cannot be verified (self-signed,
// made for another name, expired) is connected to only if the user trusted
// that very certificate, by its fingerprint. Otherwise certificateRejected()
// says so, and the connection is not tried again until asked.
//
// Nicks: registration tries the wanted nick first. If it is taken (often by
// our own ghost after a reconnection), a fallback nick is used (nick_,
// nick__...) and the wanted nick is taken back as soon as it is free: when
// its holder quits or changes nick, or when a check (MONITOR, ISON every
// minute) finds it offline. A nick the user chooses stops this.
//
// Friends: the presence of watched nicks is followed while connected, with
// MONITOR where the server has it (as many as it allows), otherwise with
// ISON every minute, and from what they do in our channels (JOIN, NICK,
// QUIT). presenceChanged() tells when they come and go.
class IrcConnection : public QObject
{
    Q_OBJECT

public:
    enum State { Disconnected, Connecting, Registering, Connected };
    Q_ENUM(State)
    enum Presence { Unknown, Online, Offline };
    Q_ENUM(Presence)

    struct Settings
    {
        QString host;
        quint16 port = 6697;
        bool tls = true;
        QString nick;
        QString user;
        QString realName;
        QString password;
        QString saslUser;
        QString saslPassword;
        QStringList autojoin;
        bool autoReconnect = true;
        // Server certificates trusted although they cannot be verified:
        // their fingerprints (see fingerprint())
        QStringList trustedCertificates;
        // Our own certificate (CertFP), a PEM file with its private key:
        // shown to the server with TLS, and used to sign in (SASL EXTERNAL).
        // Read at each connection; not connecting when it cannot be used.
        QString clientCertificate;
        // On a bouncer (soju): the id of its network this connection is
        // bound to (BOUNCER BIND), empty for the bouncer itself
        QString bouncerNetwork;
        // The encoding of the network's text: UTF-8, or that of an older
        // network (see TextEncoding). Changed at once, without reconnecting.
        TextEncoding encoding;

        // A proxy between adIRC and the server: SOCKS5, or HTTP (CONNECT).
        // The proxy finds the server by its name: adIRC asks no DNS server
        // of its own (as Tor wants). Without its address and port, adIRC
        // does not connect, rather than connect directly.
        struct Proxy
        {
            enum Type { None, Socks5, Http };
            Type type = None;
            QString host;
            quint16 port = 0;
            QString user;
            QString password;

            bool isUsed() const { return type != None; }
            bool operator==(const Proxy &other) const = default;
            // As adIRC.ini and the dialogs write it: "socks5", "http", or ""
            static QString nameOf(Type type);
            static Type typeNamed(const QString &name);
        };
        Proxy proxy;
    };

    explicit IrcConnection(QObject *parent = nullptr);

    // A new nick in the settings becomes the wanted nick
    void setSettings(const Settings &settings);
    const Settings &settings() const { return m_settings; }

    // IRCv3 STS: the server's policy for this host (port, end), kept apart
    // from the settings; while it lasts, connected with TLS on that port
    // whatever the settings say, never in clear. Empty port: none.
    void setStsPolicy(quint16 port, const QDateTime &until);
    bool stsActive() const;
    // STS holds this connection: a policy, or the server's request in clear
    bool stsEnforced() const { return stsActive() || m_upgradePort != 0; }
    // With TLS, and on which port, this time
    bool secureTransport() const;
    quint16 transportPort() const;

    State state() const { return m_state; }
    QString nick() const { return m_nick; }
    // The configured nick, or the last one obtained with changeNick()
    QString wantedNick() const { return m_wantedNick; }
    // The nick to take back once free, while connected under a fallback nick
    QString nickToReclaim() const;
    bool hasCap(const QString &cap) const { return m_enabledCaps.contains(cap); }
    QSet<QString> enabledCaps() const { return m_enabledCaps; }
    // What a capability was offered with: "max-bytes=4096,max-lines=100"
    // for draft/multiline=max-bytes=4096,max-lines=100
    QString capValue(const QString &cap) const { return m_capValues.value(cap); }
    QString isupport(const QString &key) const { return m_isupport.value(key); }
    // Our end of the connection (null when not connected)
    QHostAddress localAddress() const;

    // The nicks whose presence is followed (friends): kept from one
    // connection to the next. Masks, channels and the like are left out.
    void setWatchedNicks(const QStringList &nicks);
    QStringList watchedNicks() const { return m_watched; }
    // What is known of a watched nick: Unknown when not connected, or not
    // checked yet
    Presence presence(const QString &nick) const;
    bool isWatched(const QString &nick) const;
    // Whether this can be watched: a nick, not a mask, a channel or a list
    static bool isWatchable(const QString &nick);

    // How a certificate is trusted: its SHA-256, in lowercase hex
    static QString fingerprint(const QSslCertificate &certificate);

public slots:
    void open();
    void close(const QString &quitMessage = QString());
    void reconnect();
    void send(const IrcMessage &message);
    void sendRaw(const QString &line);
    // Sends a line only if it goes at once, without waiting behind others
    // under flood control nor making them wait: for what may be dropped
    // (typing notifications). Whether it was sent.
    bool sendIfIdle(const IrcMessage &message);
    // A nick chosen by the user (/nick, settings). Once obtained it is the
    // wanted nick, and a fallback nick is no longer taken back.
    void changeNick(const QString &nick);

signals:
    void stateChanged(IrcConnection::State state);
    void nickChanged(const QString &nick);
    void messageReceived(const IrcMessage &message);
    void registered();
    void statusMessage(const QString &text, bool isError);
    // The certificate of the server cannot be verified, and the user did not
    // trust it: not connected, and not tried again until asked
    void certificateRejected(const QSslCertificate &certificate, const QList<QSslError> &errors);
    // Watched nicks found online, or offline, by a reply of the server or
    // what they did in a channel. initial: their presence was not known
    // (the first check after connecting, or after they were added);
    // otherwise they just came, or left.
    void presenceChanged(const QStringList &nicks, bool online, bool initial);
    // A command given to send() or sendRaw(): its name, upper case
    void commandSent(const QString &command);
    // A line went with "?" for characters the network's encoding has no
    // byte for
    void unwritableSent(const IrcMessage &message);
    // IRCv3 STS: the policy of a server reached with TLS (its duration in
    // seconds, 0 to forget it), on the port connected to
    void stsPolicy(quint16 port, qint64 duration, bool preload);

private:
    void setState(State state);
    void setNick(const QString &nick);
    void onTransportReady();
    void onReadyRead();
    void handleClosed();
    void handleInternal(const IrcMessage &m);
    void handleNickRefused(const IrcMessage &m);
    void nickRefused(const QString &refused, bool invalid);
    void onOwnNickChanged(const QString &nick);
    void tryNextNick();
    void startReclaim();
    void stopReclaim();
    void checkReclaim();
    void attemptReclaim();
    QString fitNick(const QString &nick) const;
    bool isOwnQueryReply(const IrcMessage &m) const;
    void checkWatched();
    void updatePresence(const QStringList &nicks, bool online);
    QStringList monitorAdd(const QStringList &nicks);
    void monitorRemove(const QStringList &nicks);
    bool areMonitored(const QString &targets) const;
    void ison(const QStringList &nicks);
    void noteUserCommand(const IrcMessage &message);
    qsizetype isonQueryOf(const IrcMessage &reply) const;
    void handleIsonReply(const QStringList &asked, const QStringList &online);
    QString nickKey(const QString &nick) const;
    void handleCap(const IrcMessage &m);
    bool wantsCap(const QString &cap) const;
    void endCapNegotiation();
    QStringList saslMechanisms() const;
    void nextSaslMechanism();
    void resetSasl();
    void sendSaslResponse(const QByteArray &response);
    void onScramMessage(const QString &part);
    void abortSasl(const QString &why);
    void enqueue(const QByteArray &line);
    void flushQueue();

    QSslSocket *m_socket;
    Settings m_settings;
    State m_state = Disconnected;
    QString m_nick;
    QString m_wantedNick;
    QString m_requestedNick;  // asked with changeNick(), not confirmed yet
    QString m_refusedNick;    // the last one refused while registering
    int m_nickAttempts = 0;   // fallback nicks tried during registration
    bool m_reclaiming = false;
    bool m_reclaimAttempt = false; // NICK sent to take the nick back

    // Presence checks, of friends and of the nick to take back
    struct IsonQuery
    {
        QStringList nicks;
        bool ours = true; // false: the user's, whose reply is shown
    };
    QList<IsonQuery> m_isonAsked;    // not answered yet, oldest first
    QSet<QString> m_monitored;       // nickKey(): added with MONITOR +
    bool m_monitorFull = false;      // 734: no room for more
    QStringList m_watched;
    QStringList m_polled;            // watched, and checked with ISON
    QHash<QString, bool> m_presence; // nickKey(): online
    bool m_watchStarted = false;

    QByteArray m_readBuffer;
    QSet<QString> m_availableCaps;
    QHash<QString, QString> m_capValues; // sasl=PLAIN,EXTERNAL...
    QSet<QString> m_enabledCaps;
    QHash<QString, QString> m_isupport;
    bool m_capNegotiating = false;
    QString m_saslMechanism;     // being tried
    QStringList m_saslNext;      // to try if it fails
    std::optional<Scram> m_scram; // SCRAM under way
    bool m_scramVerified = false; // the server proved that it knows the password
    QByteArray m_saslReceived;   // the server's message, while it comes in parts
    int m_saslRound = 0;         // a SCRAM proof computed for an attempt since gone is dropped
    bool m_saslAborted = false;  // by us, who said why
    bool m_clientCertificateInUse = false;
    bool m_certificateRejected = false; // this attempt: not to be tried again by itself
    // This attempt reached the server (through the proxy, when there is
    // one): what fails before is the proxy's
    bool m_reachedServer = false;
    bool m_userClosed = false;
    bool m_reconnectAfterClose = false;
    // STS: the server's policy, and the port it asked a connection in clear
    // to come back on with TLS (for this connection object)
    quint16 m_stsPort = 0;
    QDateTime m_stsUntil;
    quint16 m_upgradePort = 0;
    bool handleSts(const QString &value);
    bool m_awaitingPong = false;
    int m_retryDelay = 3;

    QList<QByteArray> m_sendQueue;
    int m_tokens = 0;
    QTimer m_floodTimer;
    QTimer m_reconnectTimer;
    QTimer m_pingTimer;
    QTimer m_reclaimTimer;
    QTimer m_watchTimer;
};
