// SPDX-License-Identifier: GPL-3.0-or-later
#include "secretstore.h"

#include <qtkeychain/keychain.h>

namespace {

// What went wrong, for the user
QString describe(QKeychain::Error error, const QString &details)
{
    switch (error) {
    case QKeychain::EntryNotFound:
        return SecretStore::tr("not found");
    case QKeychain::AccessDeniedByUser:
        return SecretStore::tr("access refused");
    case QKeychain::NoBackendAvailable:
        return SecretStore::tr("no keychain available");
    case QKeychain::AccessDenied:
        return details.isEmpty() ? SecretStore::tr("access denied") : details;
    default:
        return details.isEmpty() ? SecretStore::tr("unknown error") : details;
    }
}

} // namespace

SecretStore::SecretStore(const QString &service, QObject *parent)
    : QObject(parent)
    , m_service(service)
{
}

bool SecretStore::isAvailable() const
{
    return QKeychain::isAvailable();
}

QString SecretStore::keychainName()
{
#if defined(Q_OS_WIN)
    return tr("Windows Credential Manager");
#elif defined(Q_OS_MACOS)
    return tr("the macOS Keychain");
#else
    return tr("your keyring");
#endif
}

void SecretStore::read(const QString &key, const Callback &done)
{
    start(Operation::Read, key, {}, done);
}

void SecretStore::write(const QString &key, const QString &value, const Callback &done)
{
    start(Operation::Write, key, value, done);
}

void SecretStore::remove(const QString &key, const Callback &done)
{
    start(Operation::Remove, key, {}, done);
}

void SecretStore::start(Operation operation, const QString &key, const QString &value, const Callback &done)
{
    ++m_pending;
    run(operation, key, value, [this, done](const Result &result) {
        if (done)
            done(result);
        if (--m_pending == 0)
            emit idle();
    });
}

void SecretStore::run(Operation operation, const QString &key, const QString &value, const Callback &done)
{
    // QtKeychain runs its jobs one after the other, in the order started
    QKeychain::Job *job = nullptr;
    switch (operation) {
    case Operation::Read:
        job = new QKeychain::ReadPasswordJob(m_service, this);
        break;
    case Operation::Write: {
        auto *write = new QKeychain::WritePasswordJob(m_service, this);
        write->setTextData(value);
        job = write;
        break;
    }
    case Operation::Remove:
        job = new QKeychain::DeletePasswordJob(m_service, this);
        break;
    }
    job->setKey(key);
    // Never QtKeychain's own fallback: a file of plain text
    job->setInsecureFallback(false);
#if defined(Q_OS_MACOS)
    // adIRC is signed without a team: the data protection keychain wants
    // entitlements it does not have
    job->setMacOSKeychainPreference(QKeychain::MacOSKeychainPreference::LegacyKeychain);
#endif
    connect(job, &QKeychain::Job::finished, this, [operation, done](QKeychain::Job *finished) {
        Result result;
        result.ok = finished->error() == QKeychain::NoError;
        result.notFound = finished->error() == QKeychain::EntryNotFound;
        if (result.ok && operation == Operation::Read)
            result.value = static_cast<QKeychain::ReadPasswordJob *>(finished)->textData();
        if (!result.ok)
            result.error = describe(finished->error(), finished->errorString());
        done(result);
    });
    job->start();
}
