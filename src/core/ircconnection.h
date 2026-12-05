// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ircmessage.h"

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QSet>
#include <QSslCertificate>
#include <QSslError>
#include <QTimer>

class QSslSocket;

// One connection to an IRC server: TLS transport, registration,
// IRCv3 capability negotiation, SASL (EXTERNAL with our certificate, PLAIN
// with an account and password), keepalive, flood control and automatic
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
class IrcConnection : public QObject
{
    Q_OBJECT

public:
    enum State { Disconnected, Connecting, Registering, Connected };
    Q_ENUM(State)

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
    };

    explicit IrcConnection(QObject *parent = nullptr);

    // A new nick in the settings becomes the wanted nick
    void setSettings(const Settings &settings);
    const Settings &settings() const { return m_settings; }

    State state() const { return m_state; }
    QString nick() const { return m_nick; }
    // The configured nick, or the last one obtained with changeNick()
    QString wantedNick() const { return m_wantedNick; }
    // The nick to take back once free, while connected under a fallback nick
    QString nickToReclaim() const;
    bool hasCap(const QString &cap) const { return m_enabledCaps.contains(cap); }
    QSet<QString> enabledCaps() const { return m_enabledCaps; }
    QString isupport(const QString &key) const { return m_isupport.value(key); }
    // Our end of the connection (null when not connected)
    QHostAddress localAddress() const;

    // How a certificate is trusted: its SHA-256, in lowercase hex
    static QString fingerprint(const QSslCertificate &certificate);

public slots:
    void open();
    void close(const QString &quitMessage = QString());
    void reconnect();
    void send(const IrcMessage &message);
    void sendRaw(const QString &line);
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

private:
    void setState(State state);
    void setNick(const QString &nick);
    void onTransportReady();
    void onReadyRead();
    void handleClosed();
    void handleInternal(const IrcMessage &m);
    void handleNickRefused(const IrcMessage &m);
    void onOwnNickChanged(const QString &nick);
    void tryNextNick();
    void startReclaim();
    void stopReclaim();
    void checkReclaim();
    void attemptReclaim();
    QString fitNick(const QString &nick) const;
    bool isOwnQueryReply(const IrcMessage &m) const;
    void handleCap(const IrcMessage &m);
    bool wantsCap(const QString &cap) const;
    void endCapNegotiation();
    QStringList saslMechanisms() const;
    void nextSaslMechanism();
    void enqueue(const QByteArray &line);
    void flushQueue();

    QSslSocket *m_socket;
    Settings m_settings;
    State m_state = Disconnected;
    QString m_nick;
    QString m_wantedNick;
    QString m_requestedNick;  // asked with changeNick(), not confirmed yet
    int m_nickAttempts = 0;   // fallback nicks tried during registration
    bool m_reclaiming = false;
    bool m_reclaimAttempt = false; // NICK sent to take the nick back
    bool m_monitoring = false;
    QString m_monitorTarget;
    int m_pendingIson = 0;
    QByteArray m_readBuffer;
    QSet<QString> m_availableCaps;
    QHash<QString, QString> m_capValues; // sasl=PLAIN,EXTERNAL...
    QSet<QString> m_enabledCaps;
    QHash<QString, QString> m_isupport;
    bool m_capNegotiating = false;
    QString m_saslMechanism;     // being tried
    QStringList m_saslNext;      // to try if it fails
    bool m_clientCertificateInUse = false;
    bool m_certificateRejected = false; // this attempt: not to be tried again by itself
    bool m_userClosed = false;
    bool m_reconnectAfterClose = false;
    bool m_awaitingPong = false;
    int m_retryDelay = 3;

    QList<QByteArray> m_sendQueue;
    int m_tokens = 0;
    QTimer m_floodTimer;
    QTimer m_reconnectTimer;
    QTimer m_pingTimer;
    QTimer m_reclaimTimer;
};
