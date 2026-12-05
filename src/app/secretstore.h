// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>

#include <functional>

// Secrets in the system's keychain: Windows Credential Manager, the macOS
// Keychain, or on Linux the keyring of the desktop (Secret Service: GNOME
// Keyring, KWallet...). Everything is asynchronous, as the keychain may
// first ask the user to unlock it or to let adIRC in; the operations run
// one after the other, in the order asked.
class SecretStore : public QObject
{
    Q_OBJECT

public:
    struct Result
    {
        bool ok = false;
        bool notFound = false; // read, remove: there is no such entry
        QString value;         // read
        QString error;         // when not ok: why, for the user
    };
    using Callback = std::function<void(const Result &)>;

    // The entries are filed under `service` (the application's name)
    explicit SecretStore(const QString &service, QObject *parent = nullptr);

    // Whether there is a keychain to use (on Linux, there may be none)
    virtual bool isAvailable() const;
    // The keychain, as the user knows it: "Windows Credential Manager"...
    static QString keychainName();

    void read(const QString &key, const Callback &done);
    void write(const QString &key, const QString &value, const Callback &done = {});
    void remove(const QString &key, const Callback &done = {});

    // Operations not finished yet
    int pending() const { return m_pending; }

signals:
    // The last pending operation finished
    void idle();

protected:
    enum class Operation { Read, Write, Remove };
    // The keychain itself (tests replace it). `done` is to be called once,
    // later, and in the order the operations were started.
    virtual void run(Operation operation, const QString &key, const QString &value, const Callback &done);

private:
    void start(Operation operation, const QString &key, const QString &value, const Callback &done);

    QString m_service;
    int m_pending = 0;
};
