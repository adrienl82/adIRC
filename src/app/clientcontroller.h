// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "bufferlistmodel.h"

#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class IrcSession;

// Entry point for the QML UI ("Client" singleton): sessions, current
// buffer, user input and persistence of the server list.
class ClientController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Client)
    QML_SINGLETON
    Q_PROPERTY(BufferListModel *buffers READ buffers CONSTANT)
    Q_PROPERTY(Buffer *currentBuffer READ currentBuffer WRITE setCurrentBuffer NOTIFY currentBufferChanged)
    Q_PROPERTY(int sessionCount READ sessionCount NOTIFY sessionsChanged)
    Q_PROPERTY(QString version READ version CONSTANT)

public:
    explicit ClientController(QObject *parent = nullptr);
    ~ClientController() override;

    BufferListModel *buffers() const { return m_buffers; }
    Buffer *currentBuffer() const { return m_current; }
    void setCurrentBuffer(Buffer *buffer);
    int sessionCount() const { return int(m_sessions.size()); }
    QString version() const;

    // host, port, tls, nick, user, realName, password, saslUser, saslPassword, channels
    Q_INVOKABLE void addServer(const QVariantMap &config);
    Q_INVOKABLE QVariantMap defaults() const;

    Q_INVOKABLE void sendInput(const QString &text);
    Q_INVOKABLE void closeBuffer(Buffer *buffer);
    Q_INVOKABLE void openQuery(const QString &nick);

    Q_INVOKABLE void selectRelative(int delta);
    Q_INVOKABLE void selectNextUnread();
    Q_INVOKABLE QVariantList searchBuffers(const QString &query) const;

signals:
    void currentBufferChanged();
    void sessionsChanged();

private:
    IrcSession *createSession(const QVariantMap &config);
    void removeSession(IrcSession *session);
    void loadSettings();
    void saveSettings() const;
    void shutdown();

    BufferListModel *m_buffers;
    QList<IrcSession *> m_sessions;
    QPointer<Buffer> m_current;
    bool m_shutdown = false;
};
