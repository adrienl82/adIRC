// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>

#include <optional>

class QSettings;

// The IRCv3 STS policies of the servers (https://ircv3.net/specs/extensions/sts),
// by host name: a server reached with TLS that gives a duration is then only
// connected to with TLS, on that port, until the policy expires. The expiry
// is reset at each policy received and when a connection to the host closes;
// a duration of 0 forgets the policy. Kept in adIRC.ini ([sts]).
class StsPolicies
{
public:
    struct Policy
    {
        quint16 port = 0;
        qint64 duration = 0;
        QDateTime expiry;
        bool preload = false;
    };

    void received(const QString &host, quint16 port, qint64 duration, bool preload, const QDateTime &now);
    void closed(const QString &host, const QDateTime &now);
    // The policy in force for the host, if any
    std::optional<Policy> policyFor(const QString &host, const QDateTime &now) const;
    bool isEmpty() const { return m_policies.isEmpty(); }

    void load(QSettings &settings);
    void save(QSettings &settings) const;

private:
    QHash<QString, Policy> m_policies;
};
