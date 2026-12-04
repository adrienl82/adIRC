// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "ircconnection.h"

#include <QObject>
#include <QRegularExpression>
#include <QtQml/qqmlregistration.h>

// One network: owns the connection and its buffers, turns protocol
// messages into buffer events and user input into protocol messages.
class IrcSession : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Sessions are created by the client")
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(QString nick READ nick NOTIFY nickChanged)
    Q_PROPERTY(bool connected READ isConnected NOTIFY stateChanged)
    Q_PROPERTY(Buffer *serverBuffer READ serverBuffer CONSTANT)

public:
    explicit IrcSession(const IrcConnection::Settings &settings, QObject *parent = nullptr);

    QString name() const { return m_name; }
    QString nick() const { return m_conn->nick(); }
    bool isConnected() const { return m_conn->state() == IrcConnection::Connected; }

    IrcConnection *connection() const { return m_conn; }
    Buffer *serverBuffer() const { return m_server; }
    QList<Buffer *> buffers() const { return m_buffers; }

    Buffer *findBuffer(const QString &name) const;
    Buffer *ensureBuffer(const QString &name, Buffer::Type type);
    void closeBuffer(Buffer *buffer);

    void sendInput(Buffer *buffer, const QString &text);

    bool isChannel(const QString &name) const;

    // Channels to join again on next start
    QStringList channelsToRestore() const;

signals:
    void nameChanged();
    void nickChanged();
    void stateChanged();
    void buffersChanged();
    void bufferActivated(Buffer *buffer);
    void bufferAboutToBeRemoved(Buffer *buffer);
    void closeRequested(Buffer *buffer);

private:
    void handleMessage(const IrcMessage &m);
    void handleTextMessage(const IrcMessage &m, bool notice);
    void handleIsupport(const IrcMessage &m);
    void applyChannelModes(Buffer *buffer, const QStringList &args);
    void replyCtcp(const QString &nick, const QString &command, const QString &arg);
    void onStateChanged(IrcConnection::State state);
    void onRegistered();

    void processLine(Buffer *buffer, const QString &line);
    void processCommand(Buffer *buffer, const QString &command, const QString &args);
    void sendText(const QString &target, const QString &text, bool action);
    void joinChannels(const QStringList &channels);

    MessageLine line(int kind, const QString &text, const QString &sender = {},
                     const QDateTime &time = {}) const;
    void info(Buffer *buffer, const QString &text);
    void error(Buffer *buffer, const QString &text);
    bool mentionsMe(const QString &text) const;
    void updateNickPattern();

    IrcConnection *m_conn;
    Buffer *m_server;
    QList<Buffer *> m_buffers;
    QString m_name;
    QRegularExpression m_nickPattern;
    QStringList m_rejoin;
    QStringList m_focusOnJoin;
    bool m_firstRegistration = true;
    bool m_focusNextJoin = false;

    // ISUPPORT
    QString m_chanTypes = QStringLiteral("#&");
    QString m_prefixModes = QStringLiteral("ov");
    QString m_prefixSymbols = QStringLiteral("@+");
    QString m_chanModesA = QStringLiteral("beI");
    QString m_chanModesB = QStringLiteral("k");
    QString m_chanModesC = QStringLiteral("l");
};
