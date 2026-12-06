// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>

#include <optional>

class SecretStore;

// The secrets of the servers: their passwords, and their commands on
// connect (often "msg NickServ IDENTIFY ..."). They go to the system's
// keychain, one entry per server, and adIRC.ini only says that they are
// there. With no keychain, or when it refuses them, they stay in adIRC.ini
// in plain text, as before; secrets found there move to the keychain.
// Secrets that could not be read are never overwritten unasked.
class ServerSecrets : public QObject
{
    Q_OBJECT

public:
    struct Secrets
    {
        QString password; // the server's (PASS)
        QString saslPassword;
        QStringList commands; // run on connect
        QString proxyPassword;

        bool isEmpty() const
        {
            return password.isEmpty() && saslPassword.isEmpty() && commands.isEmpty() && proxyPassword.isEmpty();
        }
        bool operator==(const Secrets &other) const = default;
    };

    // `profile`: the profile's own id, so that two profiles keep apart
    ServerSecrets(SecretStore *store, const QString &profile, QObject *parent = nullptr);

    bool keychainAvailable() const;

    // At startup, what adIRC.ini holds for a server: its secrets in plain
    // text, or that they are in the keychain. Returns false when they are
    // read from the keychain: loaded() follows.
    bool load(const QString &server, const Secrets &plainText, bool inKeychain);

    // What adIRC.ini is to say: that the secrets are in the keychain, or
    // else the server's secrets, in plain text
    bool inKeychain(const QString &server) const;
    // Why the secrets could not be read from the keychain ("" if they could)
    QString readError(const QString &server) const;
    // Still being read from the keychain (which may wait for the user to
    // unlock it)
    bool isReading(const QString &server) const;

    // The secrets the user gave (the server dialog). As long as the stored
    // ones could not be read, giving none leaves them as they are.
    void update(const QString &server, const Secrets &secrets);
    // The server is removed: its secrets too, from the keychain as well
    void remove(const QString &server);
    // The user gives up the secrets that could not be read
    void forget(const QString &server);

    // The entry of a server in the keychain
    QString keyOf(const QString &server) const;
    static QString encode(const Secrets &secrets);
    static std::optional<Secrets> decode(const QString &text);

signals:
    // The secrets of a server read from the keychain, or why they could not be
    void loaded(const QString &server, const ServerSecrets::Secrets &secrets, const QString &error);
    // What adIRC.ini is to say changed
    void changed();
    // The keychain refused the secrets of a server: they stay in adIRC.ini
    void storeFailed(const QString &server, const QString &error);

private:
    enum class Place { Nowhere, Keychain, PlainText };
    struct State
    {
        Secrets secrets;
        Place place = Place::Nowhere;
        bool known = true; // false: in the keychain, not read (yet)
        QString readError;
        int lastWrite = 0; // only the result of the last write counts
    };

    void write(const QString &server);

    SecretStore *m_store;
    QString m_profile;
    QHash<QString, State> m_states;
    int m_writes = 0;
};
