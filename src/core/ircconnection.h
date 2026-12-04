// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ircmessage.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>

class QSslSocket;

// One connection to an IRC server: TLS transport, registration,
// IRCv3 capability negotiation, SASL PLAIN, keepalive, flood control and
// automatic reconnection.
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
    };

    explicit IrcConnection(QObject *parent = nullptr);

    void setSettings(const Settings &settings) { m_settings = settings; }
    const Settings &settings() const { return m_settings; }

    State state() const { return m_state; }
    QString nick() const { return m_nick; }
    bool hasCap(const QString &cap) const { return m_enabledCaps.contains(cap); }
    QSet<QString> enabledCaps() const { return m_enabledCaps; }
    QString isupport(const QString &key) const { return m_isupport.value(key); }

public slots:
    void open();
    void close(const QString &quitMessage = QString());
    void reconnect();
    void send(const IrcMessage &message);
    void sendRaw(const QString &line);

signals:
    void stateChanged(IrcConnection::State state);
    void nickChanged(const QString &nick);
    void messageReceived(const IrcMessage &message);
    void registered();
    void statusMessage(const QString &text, bool isError);

private:
    void setState(State state);
    void setNick(const QString &nick);
    void onTransportReady();
    void onReadyRead();
    void handleClosed();
    void handleInternal(const IrcMessage &m);
    void handleCap(const IrcMessage &m);
    bool wantsCap(const QString &cap) const;
    void endCapNegotiation();
    void enqueue(const QByteArray &line);
    void flushQueue();

    QSslSocket *m_socket;
    Settings m_settings;
    State m_state = Disconnected;
    QString m_nick;
    QByteArray m_readBuffer;
    QSet<QString> m_availableCaps;
    QSet<QString> m_enabledCaps;
    QHash<QString, QString> m_isupport;
    bool m_capNegotiating = false;
    bool m_userClosed = false;
    bool m_reconnectAfterClose = false;
    bool m_awaitingPong = false;
    int m_retryDelay = 3;

    QList<QByteArray> m_sendQueue;
    int m_tokens = 0;
    QTimer m_floodTimer;
    QTimer m_reconnectTimer;
    QTimer m_pingTimer;
};
