// SPDX-License-Identifier: GPL-3.0-or-later
#include "dccmanager.h"

#include "buffer.h"
#include "ircsession.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHostInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

namespace {

const QString settingsGroup = QStringLiteral("dcc/");

bool sameName(const QString &a, const QString &b)
{
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

QString native(const QString &path)
{
    return QDir::toNativeSeparators(path);
}

// 1.2.3.4 rather than ::ffff:1.2.3.4
QHostAddress plain(const QHostAddress &address)
{
    bool ok = false;
    const quint32 v4 = address.toIPv4Address(&ok);
    return ok ? QHostAddress(v4) : address;
}

QHostAddress firstPublic(const QList<QHostAddress> &addresses)
{
    // IPv4 first: not every client takes IPv6 addresses
    for (const QHostAddress &a : addresses) {
        if (a.protocol() == QAbstractSocket::IPv4Protocol && Dcc::isPublic(a))
            return a;
    }
    for (const QHostAddress &a : addresses) {
        if (Dcc::isPublic(a))
            return plain(a);
    }
    return {};
}

// The file selected in the file manager
void reveal(const QString &path)
{
#if defined(Q_OS_WIN)
    QProcess explorer;
    explorer.setProgram(QStringLiteral("explorer.exe"));
    explorer.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(native(path)));
    explorer.startDetached();
#elif defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), path});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

MessageLine chatLine(int kind, const QString &text, const QString &sender = {})
{
    MessageLine l;
    l.time = QDateTime::currentDateTime();
    l.kind = kind;
    l.sender = sender;
    l.text = text;
    return l;
}

} // namespace

DccManager::DccManager(const QString &settingsFile, QObject *parent)
    : QAbstractListModel(parent)
    , m_settingsFile(settingsFile)
{
    const QSettings settings(m_settingsFile, QSettings::IniFormat);
    m_downloadFolder = settings.value(settingsGroup + QStringLiteral("downloadFolder")).toString();
    m_address = settings.value(settingsGroup + QStringLiteral("address")).toString().trimmed();
    m_firstPort = std::clamp(settings.value(settingsGroup + QStringLiteral("firstPort"), 0).toInt(), 0, 65535);
    m_lastPort = std::clamp(settings.value(settingsGroup + QStringLiteral("lastPort"), 0).toInt(), 0, 65535);
    m_passive = settings.value(settingsGroup + QStringLiteral("passive"), false).toBool();
}

// ---------------------------------------------------------------------------
// The list
// ---------------------------------------------------------------------------

int DccManager::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_transfers.size());
}

QVariant DccManager::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_transfers.size() || role != TransferRole)
        return {};
    return QVariant::fromValue(m_transfers.at(index.row()));
}

QHash<int, QByteArray> DccManager::roleNames() const
{
    return {{TransferRole, "transfer"}};
}

int DccManager::offerCount() const
{
    return int(std::count_if(m_transfers.cbegin(), m_transfers.cend(),
                             [](const DccTransfer *t) { return t->state() == DccTransfer::Offered; }));
}

int DccManager::activeCount() const
{
    return int(std::count_if(m_transfers.cbegin(), m_transfers.cend(),
                             [](const DccTransfer *t) { return !t->isFinished(); }));
}

int DccManager::finishedCount() const
{
    return count() - activeCount();
}

IrcSession *DccManager::sessionOf(const DccTransfer *transfer)
{
    return transfer ? qobject_cast<IrcSession *>(transfer->session()) : nullptr;
}

void DccManager::insert(DccTransfer *t)
{
    beginInsertRows({}, 0, 0);
    m_transfers.prepend(t);
    endInsertRows();
    connect(t, &DccTransfer::stateChanged, this, [this, t] { onStateChanged(t); });
    connect(t, &DccTransfer::ctcpRequested, this, [this, t](const QString &arguments) { send(t, arguments, false); });
    connect(t, &DccTransfer::ctcpReplyRequested, this, [this, t](const QString &arguments) { send(t, arguments, true); });
    connect(t, &DccTransfer::lineReceived, this, [this, t](const QString &text, bool action) { onLine(t, text, action); });
    trim();
    emit countChanged();
    emit activityChanged();
}

void DccManager::removeAt(qsizetype row)
{
    DccTransfer *t = m_transfers.at(row);
    beginRemoveRows({}, int(row), int(row));
    m_transfers.removeAt(row);
    endRemoveRows();
    m_chats.remove(t);
    m_launching.remove(t);
    t->disconnect(this);
    t->deleteLater();
}

// The oldest finished transfers go once there are too many
void DccManager::trim()
{
    qsizetype finished = finishedCount();
    for (qsizetype row = m_transfers.size() - 1; row >= 0 && finished > MaxKept; --row) {
        if (m_transfers.at(row)->isFinished()) {
            removeAt(row);
            --finished;
        }
    }
}

void DccManager::remove(DccTransfer *transfer)
{
    const qsizetype row = m_transfers.indexOf(transfer);
    if (row < 0 || !transfer->isFinished())
        return;
    removeAt(row);
    emit countChanged();
    emit activityChanged();
}

void DccManager::clearFinished()
{
    bool removed = false;
    for (qsizetype row = m_transfers.size() - 1; row >= 0; --row) {
        if (m_transfers.at(row)->isFinished()) {
            removeAt(row);
            removed = true;
        }
    }
    if (removed) {
        emit countChanged();
        emit activityChanged();
    }
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

void DccManager::saveSetting(const char *key, const QVariant &value)
{
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(settingsGroup + QLatin1String(key), value);
    emit settingsChanged();
}

QString DccManager::downloadFolder() const
{
    QString folder = m_downloadFolder;
    if (folder.isEmpty())
        folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (folder.isEmpty())
        folder = QDir::homePath();
    return native(folder);
}

void DccManager::setDownloadFolder(const QString &folder)
{
    const QString clean = folder.trimmed().isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(folder.trimmed()));
    if (clean == m_downloadFolder)
        return;
    m_downloadFolder = clean;
    saveSetting("downloadFolder", clean);
}

void DccManager::setDownloadFolderUrl(const QUrl &folder)
{
    if (folder.isLocalFile())
        setDownloadFolder(folder.toLocalFile());
}

void DccManager::setAddress(const QString &address)
{
    const QString a = address.trimmed();
    if (a == m_address)
        return;
    m_address = a;
    saveSetting("address", a);
}

void DccManager::setFirstPort(int port)
{
    port = std::clamp(port, 0, 65535);
    if (port == m_firstPort)
        return;
    m_firstPort = port;
    saveSetting("firstPort", port);
}

void DccManager::setLastPort(int port)
{
    port = std::clamp(port, 0, 65535);
    if (port == m_lastPort)
        return;
    m_lastPort = port;
    saveSetting("lastPort", port);
}

void DccManager::setPassive(bool passive)
{
    if (passive == m_passive)
        return;
    m_passive = passive;
    saveSetting("passive", passive);
}

QString DccManager::formatSize(double bytes) const
{
    return Dcc::formatSize(qint64(bytes));
}

// ---------------------------------------------------------------------------
// Sessions
// ---------------------------------------------------------------------------

void DccManager::addSession(IrcSession *s)
{
    connect(s, &IrcSession::dccRequestReceived, this,
            [this, s](const QString &nick, const QString &arguments) { onRequest(s, nick, arguments); });
    connect(s, &IrcSession::dccReplyReceived, this,
            [this, s](const QString &nick, const QString &arguments) { onReply(s, nick, arguments); });
    connect(s, &IrcSession::dccSendRequested, this, [this, s](const QString &nick, const QString &path) {
        if (path.isEmpty())
            emit fileRequested(s, nick);
        else
            sendPath(s, nick, path);
    });
    connect(s, &IrcSession::dccChatRequested, this, [this, s](const QString &nick) { offerChat(s, nick); });
    connect(s, &IrcSession::transfersRequested, this, &DccManager::transfersRequested);
    connect(s, &IrcSession::directInput, this, [this, s](Buffer *buffer, const QString &text, bool action) {
        onDirectInput(s, buffer, text, action);
    });
    connect(s, &IrcSession::userRenamed, this, [this, s](const QString &from, const QString &to) {
        for (DccTransfer *t : std::as_const(m_transfers)) {
            if (t->session() == s && !t->isFinished() && sameName(t->nick(), from))
                t->setNick(to);
        }
    });
    // Closing the conversation of a direct chat closes the chat
    connect(s, &IrcSession::bufferAboutToBeRemoved, this, [this](Buffer *buffer) {
        QList<DccTransfer *> closed;
        for (auto it = m_chats.begin(); it != m_chats.end();) {
            if (it.value() == buffer) {
                closed << it.key();
                it = m_chats.erase(it);
            } else {
                ++it;
            }
        }
        for (DccTransfer *t : std::as_const(closed))
            t->cancel();
    });
}

void DccManager::removeSession(IrcSession *s)
{
    for (DccTransfer *t : std::as_const(m_transfers)) {
        if (t->session() == s) {
            m_chats.remove(t);
            t->cancel();
        }
    }
    s->disconnect(this);
}

void DccManager::send(DccTransfer *t, const QString &arguments, bool reply)
{
    IrcSession *s = sessionOf(t);
    if (!s || !s->isConnected()) {
        if (!reply)
            t->abort(tr("Not connected to the server: %1 cannot be told.").arg(t->nick()));
        return;
    }
    s->sendCtcp(t->nick(), QStringLiteral("DCC ") + arguments, reply);
}

// ---------------------------------------------------------------------------
// Requests from the other side
// ---------------------------------------------------------------------------

void DccManager::onRequest(IrcSession *s, const QString &nick, const QString &arguments)
{
    const Dcc::Request r = Dcc::parse(arguments);
    if (!r.isValid()) {
        s->dccLine(nick, tr("%1 sent a DCC request adIRC does not understand: %2").arg(nick, arguments), true);
        return;
    }
    const bool answer = r.type == Dcc::Request::Resume || r.type == Dcc::Request::Accept
                        || ((r.type == Dcc::Request::Send || r.type == Dcc::Request::Chat) && r.port != 0
                            && !r.token.isEmpty());
    if (answer) {
        if (DccTransfer *t = findAnswered(s, nick, r)) {
            t->handleAnswer(r);
            return;
        }
        // An answer about nothing of ours
        if (r.type == Dcc::Request::Resume || r.type == Dcc::Request::Accept)
            return;
    }
    if (r.type == Dcc::Request::Send || r.type == Dcc::Request::Chat)
        addOffer(s, nick, r);
}

void DccManager::onReply(IrcSession *s, const QString &nick, const QString &arguments)
{
    const Dcc::Request r = Dcc::parse(arguments);
    if (r.type != Dcc::Request::Reject)
        return;
    const bool chat = r.rejected == Dcc::Request::Chat;
    DccTransfer *declined = nullptr;
    for (DccTransfer *t : std::as_const(m_transfers)) {
        if (t->session() != s || t->isIncoming() || t->isChat() != chat || t->state() != DccTransfer::Waiting
            || !sameName(t->nick(), nick))
            continue;
        // The newest one, or the one of that name
        if (!declined || (!chat && sameName(t->offeredName(), r.fileName)))
            declined = t;
        if (chat || sameName(t->offeredName(), r.fileName))
            break;
    }
    if (declined)
        declined->rejected();
}

DccTransfer *DccManager::findAnswered(IrcSession *s, const QString &nick, const Dcc::Request &answer) const
{
    for (DccTransfer *t : m_transfers) {
        if (t->session() == s && sameName(t->nick(), nick) && t->matches(answer))
            return t;
    }
    return nullptr;
}

void DccManager::addOffer(IrcSession *s, const QString &nick, const Dcc::Request &offer)
{
    int offers = 0;
    int theirs = 0;
    for (const DccTransfer *t : std::as_const(m_transfers)) {
        if (t->state() != DccTransfer::Offered)
            continue;
        ++offers;
        if (t->session() == s && sameName(t->nick(), nick))
            ++theirs;
    }
    // A flood: not even mentioned
    if (offers >= MaxOffers || theirs >= MaxOffersPerNick)
        return;

    auto *t = new DccTransfer(offer, nick, s, this);
    if (!t->isChat())
        prepare(t, true);
    insert(t);

    QString text;
    if (t->isChat()) {
        text = tr("%1 offers to chat with you directly (DCC).").arg(nick);
    } else {
        const QString size = t->size() >= 0 ? Dcc::formatSize(t->size()) : tr("size unknown");
        text = t->partialSize() > 0 ? tr("%1 offers to send you %2 (%3); %4 of it is already here.")
                                          .arg(nick, t->fileName(), size, Dcc::formatSize(t->partialSize()))
                                    : tr("%1 offers to send you %2 (%3).").arg(nick, t->fileName(), size);
    }
    Buffer *b = s->dccLine(nick, text + u' ' + tr("Accept or decline it in Transfers (Ctrl+T)."));
    emit offerReceived(t, b);
}

// ---------------------------------------------------------------------------
// Offers of ours, answers to theirs
// ---------------------------------------------------------------------------

void DccManager::sendFile(IrcSession *session, const QString &nick, const QUrl &file)
{
    sendPath(session, nick, file.isLocalFile() ? file.toLocalFile() : file.toString());
}

void DccManager::sendPath(IrcSession *s, const QString &nick, const QString &path)
{
    if (!s || nick.isEmpty())
        return;
    const QFileInfo info(path);
    if (!info.isFile() || !info.isReadable()) {
        s->dccLine(nick, tr("Cannot send %1: it is not a file that can be read.").arg(native(path)), true);
        return;
    }
    if (!s->isConnected()) {
        s->dccLine(nick, tr("Not connected: %1 cannot be offered.").arg(info.fileName()), true);
        return;
    }
    auto *t = new DccTransfer(nick, info.absoluteFilePath(), s, this);
    t->setPassive(m_passive);
    insert(t);
    s->dccLine(nick, tr("Offering %1 (%2) to %3…").arg(t->fileName(), Dcc::formatSize(t->size()), nick));
    launch(t);
    emit transfersRequested();
}

void DccManager::offerChat(IrcSession *s, const QString &nick)
{
    if (!s || nick.isEmpty())
        return;
    if (!s->isConnected()) {
        s->dccLine(nick, tr("Not connected: no direct chat can be offered."), true);
        return;
    }
    auto *t = new DccTransfer(nick, QString(), s, this);
    t->setPassive(m_passive);
    insert(t);
    Buffer *b = chatBuffer(t);
    b->setActive(false);
    b->addMessage(chatLine(MessageModel::Info, tr("Offering %1 a direct chat (DCC)…").arg(nick)));
    emit bufferRequested(b);
    launch(t);
}

void DccManager::accept(DccTransfer *t, bool resume)
{
    if (!t || t->state() != DccTransfer::Offered || t->isStarted() || m_launching.contains(t))
        return;
    IrcSession *s = sessionOf(t);
    const bool connected = s && s->isConnected();
    if (t->isPassive() && !connected) {
        t->abort(tr("Not connected to the server: %1 cannot be answered.").arg(t->nick()));
        return;
    }
    if (!t->isChat()) {
        const QString folder = downloadFolder();
        if (!QDir().mkpath(folder)) {
            t->abort(tr("Cannot create the folder %1.").arg(folder));
            return;
        }
        // Resuming needs the server, to ask
        prepare(t, resume && connected);
        const qint64 needed = t->size() - t->partialSize();
        const QStorageInfo storage(folder);
        if (t->size() > 0 && storage.isValid() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() < needed) {
            t->abort(tr("Not enough room in %1: %2 free, %3 needed.")
                         .arg(folder, Dcc::formatSize(storage.bytesAvailable()), Dcc::formatSize(needed)));
            return;
        }
    }
    launch(t);
}

void DccManager::decline(DccTransfer *transfer)
{
    if (transfer)
        transfer->decline();
}

void DccManager::cancel(DccTransfer *transfer)
{
    if (transfer)
        transfer->cancel();
}

void DccManager::prepare(DccTransfer *t, bool resume)
{
    const QDir dir(downloadFolder());
    const QStringList taken = pathsInUse(t);
    for (int n = 1; n < 10000; ++n) {
        const QString path = dir.filePath(Dcc::numberedName(t->fileName(), n));
        if (taken.contains(path, Qt::CaseInsensitive))
            continue;
        const bool exists = QFileInfo::exists(path);
        const QFileInfo part(Dcc::partPath(path));
        if (!exists && part.exists()) {
            // What an interrupted transfer of this file left
            if (part.size() > 0 && t->size() > part.size()) {
                t->setDestination(path, resume ? part.size() : 0);
                return;
            }
            continue;
        }
        if (!exists) {
            t->setDestination(path, 0);
            return;
        }
    }
}

QStringList DccManager::pathsInUse(const DccTransfer *except) const
{
    QStringList paths;
    for (const DccTransfer *t : m_transfers) {
        if (t != except && t->isIncoming() && !t->isChat() && t->isStarted() && !t->isFinished())
            paths << t->filePath();
    }
    return paths;
}

void DccManager::launch(DccTransfer *t)
{
    IrcSession *s = sessionOf(t);
    if (!s) {
        t->abort(tr("The network is gone."));
        return;
    }
    // We listen when we offer, or answer a passive offer: the other side
    // is to be told where to connect
    const bool listening = t->isIncoming() == t->isPassive();
    const bool proxied = s->connection()->settings().proxy.isUsed();
    m_launching.insert(t);
    const QPointer<DccTransfer> guard(t);
    withAddress(s, [this, guard, listening, proxied](const QHostAddress &address) {
        if (!guard)
            return;
        m_launching.remove(guard);
        if (guard->isFinished())
            return;
        if (listening && address.isNull()) {
            guard->abort(proxied ? tr("Through a proxy, this computer's address is unknown: set it in "
                                      "Preferences › Transfers.")
                                 : tr("This computer's address is unknown: set it in Preferences › Transfers."));
            return;
        }
        DccTransfer::Listening how;
        how.address = address;
        how.firstPort = quint16(m_firstPort);
        how.lastPort = quint16(m_lastPort);
        guard->start(how);
    });
}

// Our address as the other side can reach it: the one set, or that of the
// connection to the server, or, behind a router, the one the server sees.
// None through a proxy, unless set.
void DccManager::withAddress(IrcSession *s, const std::function<void(const QHostAddress &)> &then)
{
    if (!m_address.isEmpty()) {
        QHostAddress fixed;
        if (fixed.setAddress(m_address)) {
            then(plain(fixed));
            return;
        }
        QHostInfo::lookupHost(m_address, this, [then](const QHostInfo &info) {
            const QList<QHostAddress> found = info.addresses();
            const QHostAddress any = firstPublic(found);
            then(!any.isNull() ? any : found.isEmpty() ? QHostAddress() : plain(found.constFirst()));
        });
        return;
    }
    // Through a proxy, the server sees the proxy, and our end of the
    // connection is the proxy's (SOCKS5) or one on the way to it: ours is
    // unknown unless set, and not given away (Tor)
    if (s->connection()->settings().proxy.isUsed()) {
        then({});
        return;
    }
    const QHostAddress local = plain(s->localAddress());
    if (Dcc::isPublic(local)) {
        then(local);
        return;
    }
    const QString host = s->ownHost();
    QHostAddress seen;
    if (seen.setAddress(host)) {
        then(Dcc::isPublic(seen) ? plain(seen) : local);
        return;
    }
    // A host name (not a cloak such as user/alice): what it resolves to
    if (host.contains(u'.') && !host.contains(u'/')) {
        QHostInfo::lookupHost(host, this, [then, local](const QHostInfo &info) {
            const QHostAddress found = firstPublic(info.addresses());
            then(found.isNull() ? local : found);
        });
        return;
    }
    then(local);
}

// ---------------------------------------------------------------------------
// What happens to them
// ---------------------------------------------------------------------------

void DccManager::onStateChanged(DccTransfer *t)
{
    emit activityChanged();
    if (t->isChat()) {
        updateChat(t);
        return;
    }
    IrcSession *s = sessionOf(t);
    if (!s)
        return;
    const QString name = t->fileName();
    switch (t->state()) {
    case DccTransfer::Done:
        if (t->isIncoming())
            s->dccLine(t->nick(), tr("Received %1 from %2 (%3): %4")
                                      .arg(name, t->nick(), Dcc::formatSize(t->position()), native(t->filePath())));
        else
            s->dccLine(t->nick(), tr("Sent %1 to %2 (%3).").arg(name, t->nick(), Dcc::formatSize(t->position())));
        break;
    case DccTransfer::Failed:
        if (t->isIncoming())
            s->dccLine(t->nick(),
                       t->position() > 0 ? tr("Receiving %1 from %2 failed: %3 What was received is kept: it resumes "
                                              "if %2 offers the file again.")
                                               .arg(name, t->nick(), t->error())
                                         : tr("Receiving %1 from %2 failed: %3").arg(name, t->nick(), t->error()),
                       true);
        else
            s->dccLine(t->nick(), tr("Sending %1 to %2 failed: %3").arg(name, t->nick(), t->error()), true);
        break;
    case DccTransfer::Cancelled:
        if (!t->error().isEmpty())
            s->dccLine(t->nick(), tr("%1: %2").arg(name, t->error()));
        else if (t->isIncoming() && !t->isStarted())
            s->dccLine(t->nick(), tr("You declined %1.").arg(name));
        else
            s->dccLine(t->nick(), tr("%1: cancelled.").arg(name));
        break;
    default:
        break;
    }
}

Buffer *DccManager::chatBuffer(DccTransfer *t)
{
    if (Buffer *b = m_chats.value(t))
        return b;
    IrcSession *s = sessionOf(t);
    if (!s)
        return nullptr;
    Buffer *b = s->ensureBuffer(u'=' + t->nick(), Buffer::Query);
    m_chats.insert(t, b);
    return b;
}

void DccManager::updateChat(DccTransfer *t)
{
    Buffer *b = m_chats.value(t);
    switch (t->state()) {
    case DccTransfer::Active: {
        b = chatBuffer(t);
        if (!b)
            return;
        // One chat per conversation
        for (auto it = m_chats.cbegin(); it != m_chats.cend(); ++it) {
            if (it.value() == b && it.key() != t && !it.key()->isFinished())
                QMetaObject::invokeMethod(it.key(), &DccTransfer::cancel, Qt::QueuedConnection);
        }
        b->setActive(true);
        b->setTopic(tr("Direct chat with %1 (%2), not through the server").arg(t->nick(), t->peer()));
        b->addMessage(chatLine(MessageModel::Info, tr("Connected to %1 (%2).").arg(t->nick(), t->peer())));
        if (t->isIncoming())
            emit bufferRequested(b);
        return;
    }
    case DccTransfer::Done:
    case DccTransfer::Failed:
    case DccTransfer::Cancelled: {
        QString text;
        if (t->state() == DccTransfer::Failed)
            text = tr("The direct chat with %1 failed: %2").arg(t->nick(), t->error());
        else if (!t->error().isEmpty())
            text = t->error();
        else if (t->isIncoming() && !t->isStarted())
            text = tr("You declined the direct chat with %1.").arg(t->nick());
        else
            text = tr("The direct chat with %1 is closed.").arg(t->nick());
        if (b) {
            b->setActive(false);
            b->setTopic(tr("Direct chat with %1, closed").arg(t->nick()));
            b->addMessage(chatLine(t->state() == DccTransfer::Failed ? MessageModel::Error : MessageModel::Info, text));
        } else if (IrcSession *s = sessionOf(t)) {
            s->dccLine(t->nick(), text, t->state() == DccTransfer::Failed);
        }
        return;
    }
    default:
        return;
    }
}

void DccManager::onLine(DccTransfer *t, const QString &text, bool action)
{
    if (Buffer *b = chatBuffer(t))
        b->addMessage(chatLine(action ? MessageModel::Action : MessageModel::Message, text, t->nick()));
}

void DccManager::onDirectInput(IrcSession *s, Buffer *buffer, const QString &text, bool action)
{
    DccTransfer *chat = nullptr;
    for (auto it = m_chats.cbegin(); it != m_chats.cend(); ++it) {
        if (it.value() == buffer && it.key()->state() == DccTransfer::Active)
            chat = it.key();
    }
    if (!chat || !chat->sendLine(text, action)) {
        buffer->addMessage(chatLine(MessageModel::Error, tr("This direct chat is closed: /dcc chat %1 offers a new one.")
                                                             .arg(buffer->name().mid(1))));
        return;
    }
    MessageLine l = chatLine(action ? MessageModel::Action : MessageModel::Message, text, s->nick());
    l.self = true;
    buffer->addMessage(l);
}

void DccManager::openChat(DccTransfer *transfer)
{
    if (Buffer *b = m_chats.value(transfer))
        emit bufferRequested(b);
}

void DccManager::showInFolder(DccTransfer *transfer) const
{
    if (!transfer || transfer->filePath().isEmpty())
        return;
    QString path = transfer->filePath();
    if (!QFileInfo::exists(path) && QFileInfo::exists(Dcc::partPath(path)))
        path = Dcc::partPath(path);
    if (QFileInfo::exists(path))
        reveal(path);
    else
        openDownloadFolder();
}

void DccManager::openDownloadFolder() const
{
    const QString folder = downloadFolder();
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
