// SPDX-License-Identifier: GPL-3.0-or-later
#include "serversecrets.h"

#include "secretstore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Qt::StringLiterals;

ServerSecrets::ServerSecrets(SecretStore *store, const QString &profile, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_profile(profile)
{
}

bool ServerSecrets::keychainAvailable() const
{
    return m_store->isAvailable();
}

QString ServerSecrets::keyOf(const QString &server) const
{
    return m_profile + u'/' + server;
}

QString ServerSecrets::encode(const Secrets &secrets)
{
    QJsonObject object;
    if (!secrets.password.isEmpty())
        object.insert("password"_L1, secrets.password);
    if (!secrets.saslPassword.isEmpty())
        object.insert("saslPassword"_L1, secrets.saslPassword);
    if (!secrets.commands.isEmpty())
        object.insert("commands"_L1, QJsonArray::fromStringList(secrets.commands));
    if (!secrets.proxyPassword.isEmpty())
        object.insert("proxyPassword"_L1, secrets.proxyPassword);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

std::optional<ServerSecrets::Secrets> ServerSecrets::decode(const QString &text)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject object = document.object();
    Secrets secrets;
    secrets.password = object.value("password"_L1).toString();
    secrets.saslPassword = object.value("saslPassword"_L1).toString();
    const QJsonArray commands = object.value("commands"_L1).toArray();
    for (const QJsonValue &command : commands)
        secrets.commands << command.toString();
    secrets.proxyPassword = object.value("proxyPassword"_L1).toString();
    return secrets;
}

bool ServerSecrets::load(const QString &server, const Secrets &plainText, bool inKeychain)
{
    State &state = m_states[server];
    state = State();
    if (!plainText.isEmpty()) {
        // Left in adIRC.ini: they move to the keychain, and stay in
        // adIRC.ini until they are there
        state.secrets = plainText;
        state.place = Place::PlainText;
        if (keychainAvailable())
            write(server);
        return true;
    }
    if (!inKeychain)
        return true;

    state.place = Place::Keychain;
    state.known = false;
    if (!keychainAvailable()) {
        state.readError = tr("no keychain available");
        return true;
    }
    m_store->read(keyOf(server), [this, server](const SecretStore::Result &result) {
        const auto it = m_states.find(server);
        if (it == m_states.end())
            return; // removed meanwhile
        if (it->known) {
            // The user gave others meanwhile
            const Secrets current = it->secrets;
            emit loaded(server, current, {});
            return;
        }
        if (result.ok) {
            if (const std::optional<Secrets> secrets = decode(result.value)) {
                it->secrets = *secrets;
                it->known = true;
                emit loaded(server, *secrets, {});
                return;
            }
            it->readError = tr("unreadable entry");
        } else {
            it->readError = result.error;
        }
        const QString error = it->readError;
        emit loaded(server, {}, error);
    });
    return false;
}

bool ServerSecrets::inKeychain(const QString &server) const
{
    const auto it = m_states.constFind(server);
    return it != m_states.cend() && it->place == Place::Keychain;
}

QString ServerSecrets::readError(const QString &server) const
{
    return m_states.value(server).readError;
}

bool ServerSecrets::isReading(const QString &server) const
{
    const auto it = m_states.constFind(server);
    return it != m_states.cend() && !it->known && it->readError.isEmpty();
}

void ServerSecrets::update(const QString &server, const Secrets &secrets)
{
    State &state = m_states[server];
    if (!state.known && secrets.isEmpty())
        return; // not read, and none given: they stay as they are
    if (state.known && secrets == state.secrets)
        return;
    state.secrets = secrets;
    state.known = true;
    state.readError.clear();

    if (secrets.isEmpty()) {
        state.place = Place::Nowhere;
        state.lastWrite = 0; // a write still running is outdated
        if (keychainAvailable())
            m_store->remove(keyOf(server));
        emit changed();
        return;
    }
    if (!keychainAvailable()) {
        state.place = Place::PlainText;
        emit changed();
        return;
    }
    // adIRC.ini says that they are in the keychain before they are: new
    // secrets never reach adIRC.ini in plain text, unless the keychain
    // refuses them
    state.place = Place::Keychain;
    write(server);
    emit changed();
}

void ServerSecrets::remove(const QString &server)
{
    m_states.remove(server);
    if (keychainAvailable())
        m_store->remove(keyOf(server));
}

void ServerSecrets::forget(const QString &server)
{
    m_states[server] = State();
    if (keychainAvailable())
        m_store->remove(keyOf(server));
    emit changed();
}

void ServerSecrets::write(const QString &server)
{
    State &state = m_states[server];
    const int write = ++m_writes;
    state.lastWrite = write;
    m_store->write(keyOf(server), encode(state.secrets), [this, server, write](const SecretStore::Result &result) {
        const auto it = m_states.find(server);
        if (it == m_states.end() || it->lastWrite != write)
            return; // removed, or changed since
        if (result.ok) {
            if (it->place != Place::Keychain) {
                it->place = Place::Keychain;
                emit changed();
            }
            return;
        }
        // Refused: adIRC.ini keeps them, as before
        if (it->place != Place::PlainText) {
            it->place = Place::PlainText;
            emit changed();
        }
        emit storeFailed(server, result.error);
    });
}
