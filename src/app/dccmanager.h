// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dcctransfer.h"

#include <QAbstractListModel>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <functional>

class Buffer;
class IrcSession;
Q_MOC_INCLUDE("buffer.h")
Q_MOC_INCLUDE("ircsession.h")

// The DCC transfers and chats of all the networks, newest first, and their
// settings ([dcc] in the profile). Nothing comes in unless the user accepts
// it: each offer waits for their answer. A direct chat is a conversation
// named "=nick" (Buffer::isDirectChat()).
class DccManager : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The transfers belong to the client")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Offers waiting for the user's answer
    Q_PROPERTY(int offerCount READ offerCount NOTIFY activityChanged)
    // What is not over: offers, transfers, chats
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activityChanged)
    Q_PROPERTY(int finishedCount READ finishedCount NOTIFY activityChanged)
    // Where the files received go
    Q_PROPERTY(QString downloadFolder READ downloadFolder WRITE setDownloadFolder NOTIFY settingsChanged)
    // The address given to the other side; empty: found out
    Q_PROPERTY(QString address READ address WRITE setAddress NOTIFY settingsChanged)
    // The ports to listen on (forwarded by the router); 0: any
    Q_PROPERTY(int firstPort READ firstPort WRITE setFirstPort NOTIFY settingsChanged)
    Q_PROPERTY(int lastPort READ lastPort WRITE setLastPort NOTIFY settingsChanged)
    // Our offers ask the other side to open the connection
    Q_PROPERTY(bool passive READ passive WRITE setPassive NOTIFY settingsChanged)

public:
    enum Roles { TransferRole = Qt::UserRole + 1 };

    // Offers waiting for an answer: more are ignored (a flood)
    static constexpr int MaxOffers = 20;
    static constexpr int MaxOffersPerNick = 3;
    // Finished transfers kept in the list
    static constexpr int MaxKept = 100;

    explicit DccManager(const QString &settingsFile, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_transfers.size()); }
    int offerCount() const;
    int activeCount() const;
    int finishedCount() const;
    QList<DccTransfer *> transfers() const { return m_transfers; }

    QString downloadFolder() const;
    void setDownloadFolder(const QString &folder);
    QString address() const { return m_address; }
    void setAddress(const QString &address);
    int firstPort() const { return m_firstPort; }
    void setFirstPort(int port);
    int lastPort() const { return m_lastPort; }
    void setLastPort(int port);
    bool passive() const { return m_passive; }
    void setPassive(bool passive);

    // The DCC requests of a network, its /dcc commands and its direct chats
    void addSession(IrcSession *session);
    // What goes on through it stops
    void removeSession(IrcSession *session);

    Q_INVOKABLE void sendFile(IrcSession *session, const QString &nick, const QUrl &file);
    void sendPath(IrcSession *session, const QString &nick, const QString &path);
    Q_INVOKABLE void offerChat(IrcSession *session, const QString &nick);
    // An offer received: resume uses what a former transfer of the file left
    Q_INVOKABLE void accept(DccTransfer *transfer, bool resume = true);
    Q_INVOKABLE void decline(DccTransfer *transfer);
    Q_INVOKABLE void cancel(DccTransfer *transfer);
    // Finished ones only
    Q_INVOKABLE void remove(DccTransfer *transfer);
    Q_INVOKABLE void clearFinished();
    // The conversation of a direct chat
    Q_INVOKABLE void openChat(DccTransfer *transfer);
    // The file in the file manager
    Q_INVOKABLE void showInFolder(DccTransfer *transfer) const;
    Q_INVOKABLE void openDownloadFolder() const;
    Q_INVOKABLE void setDownloadFolderUrl(const QUrl &folder);
    Q_INVOKABLE QString formatSize(double bytes) const;

signals:
    void countChanged();
    void activityChanged();
    void settingsChanged();
    // An offer came: the transfers are to be shown, the user alerted.
    // `buffer`: the conversation with them, where it is announced
    void offerReceived(DccTransfer *transfer, Buffer *buffer);
    // /dcc send without a file: one is to be chosen
    void fileRequested(IrcSession *session, const QString &nick);
    // /dcc, an offer sent: the transfers are to be shown
    void transfersRequested();
    // A conversation to show (a direct chat)
    void bufferRequested(Buffer *buffer);

private:
    static IrcSession *sessionOf(const DccTransfer *transfer);
    void insert(DccTransfer *transfer);
    void removeAt(qsizetype row);
    void trim();
    void onStateChanged(DccTransfer *transfer);
    void updateChat(DccTransfer *transfer);
    void onRequest(IrcSession *session, const QString &nick, const QString &arguments);
    void onReply(IrcSession *session, const QString &nick, const QString &arguments);
    void addOffer(IrcSession *session, const QString &nick, const Dcc::Request &offer);
    DccTransfer *findAnswered(IrcSession *session, const QString &nick, const Dcc::Request &answer) const;
    void onLine(DccTransfer *transfer, const QString &text, bool action);
    void onDirectInput(IrcSession *session, Buffer *buffer, const QString &text, bool action);
    void send(DccTransfer *transfer, const QString &arguments, bool reply);
    // Where a file offered goes: a part of it is resumed, unless not `resume`
    void prepare(DccTransfer *transfer, bool resume);
    QStringList pathsInUse(const DccTransfer *except) const;
    Buffer *chatBuffer(DccTransfer *transfer);
    // Our address (when it is needed), then start
    void launch(DccTransfer *transfer);
    void withAddress(IrcSession *session, const std::function<void(const QHostAddress &)> &then);
    void saveSetting(const char *key, const QVariant &value);

    QString m_settingsFile;
    QList<DccTransfer *> m_transfers;
    QHash<DccTransfer *, QPointer<Buffer>> m_chats;
    QSet<DccTransfer *> m_launching;
    QString m_downloadFolder;
    QString m_address;
    int m_firstPort = 0;
    int m_lastPort = 0;
    bool m_passive = false;
};
