// SPDX-License-Identifier: GPL-3.0-or-later
#include "singleinstance.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>

#include <algorithm>

#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

// One line each way
const QByteArray ShowRequest = QByteArrayLiteral("show\n");
const QByteArray ShownReply = QByteArrayLiteral("shown\n");
const QByteArray OpenRequest = QByteArrayLiteral("open ");
// A link is percent-encoded, on one line
constexpr qint64 MaxRequest = 4096;
// A client that says nothing is let go
constexpr int IdleMs = 10000;

int remaining(const QDeadlineTimer &deadline)
{
    return int(std::clamp<qint64>(deadline.remainingTime(), 0, 60000));
}

} // namespace

SingleInstance::SingleInstance(const QString &profile, QObject *parent)
    : QObject(parent)
    , m_name(serverName(profile))
    , m_lock(QDir(profile).filePath(QStringLiteral("adIRC.lock")))
{
    // The lock is held as long as adIRC runs: it is stale only once its
    // process is gone (a crash), however old
    m_lock.setStaleLockTime(0);
}

SingleInstance::~SingleInstance() = default;

QString SingleInstance::serverName(const QString &profile)
{
    const QDir dir(profile);
    QString path = dir.canonicalPath();
    if (path.isEmpty())
        path = dir.absolutePath();
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Their file systems ignore case
    path = path.toCaseFolded();
#endif
    const QByteArray hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256);
    return QStringLiteral("adIRC-") + QString::fromLatin1(hash.toHex().left(32));
}

SingleInstance::Claim SingleInstance::claim(int timeoutMs, const QString &link)
{
    const QDeadlineTimer deadline(timeoutMs);
    forever {
        if (m_lock.tryLock(0)) {
            listen();
            return Claim::Primary;
        }
        // A profile that cannot be locked (read-only folder): no guard
        if (m_lock.error() != QLockFile::LockFailedError)
            return Claim::Primary;
        if (askToShow(deadline, link))
            return Claim::Shown;
        // Starting (not listening yet) or quitting (the lock goes soon)
        if (deadline.hasExpired())
            return Claim::NoAnswer;
        QThread::msleep(100);
    }
}

bool SingleInstance::askToShow(const QDeadlineTimer &deadline, const QString &link)
{
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(qMax(remaining(deadline), 100)))
        return false;
#ifdef Q_OS_WIN
    // Windows lets only the program in front bring a window to the front:
    // this one, which the user just started, lets the other one do it
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    if (link.isEmpty())
        socket.write(ShowRequest);
    else
        socket.write(OpenRequest + link.toUtf8().toPercentEncoding().left(MaxRequest - 16) + '\n');
    if (!socket.waitForBytesWritten(qMax(remaining(deadline), 100)))
        return false;
    // Until it answers, or quits
    while (!socket.canReadLine()) {
        if (!socket.waitForReadyRead(remaining(deadline)))
            return false;
    }
    return socket.readLine(MaxRequest) == ShownReply;
}

void SingleInstance::listen()
{
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    // The socket file of an adIRC that crashed (Unix): the lock is ours now
    QLocalServer::removeServer(m_name);
    if (!m_server->listen(m_name)) {
        qWarning("adIRC: cannot listen on %s: %s", qPrintable(m_name), qPrintable(m_server->errorString()));
        return;
    }
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] { serve(socket); });
            QTimer::singleShot(IdleMs, socket, &QObject::deleteLater);
            serve(socket);
        }
    });
}

void SingleInstance::serve(QLocalSocket *socket)
{
    while (socket->canReadLine()) {
        const QByteArray request = socket->readLine(MaxRequest);
        if (request == ShowRequest) {
            emit showRequested();
            socket->write(ShownReply);
        } else if (request.startsWith(OpenRequest) && request.endsWith('\n')) {
            emit showRequested();
            emit linkRequested(QString::fromUtf8(QByteArray::fromPercentEncoding(request.mid(OpenRequest.size()).chopped(1))));
            socket->write(ShownReply);
        }
    }
    if (socket->bytesAvailable() > MaxRequest)
        socket->abort();
}
