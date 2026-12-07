// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "away.h"
#include "idlemonitor.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

struct MessageLine;

// The user away from the computer (Client.away): after `minutes` without
// input (IdleMonitor), the servers are told (AWAY, by ClientController and
// IrcSession) when `enabled`, and what the others say meanwhile is counted;
// back at the first input, the servers are told again and the recap of what
// came is shown when `recapEnabled`. Its settings are kept in adIRC.ini
// ([away]). Nothing is measured before start() (the interface).
class AutoAway : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Client.away")
    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(int minutes READ minutes WRITE setMinutes NOTIFY settingsChanged)
    // What the others read, "" for defaultMessage
    Q_PROPERTY(QString message READ message WRITE setMessage NOTIFY settingsChanged)
    Q_PROPERTY(QString defaultMessage READ defaultMessage NOTIFY settingsChanged)
    Q_PROPERTY(bool recapEnabled READ isRecapEnabled WRITE setRecapEnabled NOTIFY settingsChanged)
    // The user is away now (whether the servers are told or not)
    Q_PROPERTY(bool away READ isAway NOTIFY awayChanged)
    // The last recap: the conversations where something was said, the most
    // pressing first ({network, networkName, conversation, private,
    // messages, mentions, last}), between recapSince and recapUntil
    Q_PROPERTY(QVariantList recap READ recap NOTIFY recapChanged)
    Q_PROPERTY(QDateTime recapSince READ recapSince NOTIFY recapChanged)
    Q_PROPERTY(QDateTime recapUntil READ recapUntil NOTIFY recapChanged)

public:
    static constexpr int MinMinutes = 1;
    static constexpr int MaxMinutes = 24 * 60;

    explicit AutoAway(const QString &settingsFile, QObject *parent = nullptr);

    bool isEnabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    int minutes() const { return m_minutes; }
    void setMinutes(int minutes);
    QString message() const { return m_message; }
    void setMessage(const QString &message);
    QString defaultMessage() const;
    // What the servers are told
    QString awayMessage() const;
    bool isRecapEnabled() const { return m_recapEnabled; }
    void setRecapEnabled(bool enabled);

    bool isAway() const { return m_presence.isAway(); }
    QVariantList recap() const { return m_shown; }
    QDateTime recapSince() const { return m_shownSince; }
    QDateTime recapUntil() const { return m_shownUntil; }

    // Measures from now on (the interface is up)
    Q_INVOKABLE void start();
    Q_INVOKABLE void dismissRecap();
    // A message from someone else in a conversation: counted while away
    void noteMessage(const QString &network, const QString &networkName, const QString &conversation,
                     bool privateConversation, const MessageLine &line);

    // The time without input measured (IdleMonitor)
    void measured(qint64 idle);
    IdleMonitor *monitor() { return &m_monitor; }

signals:
    void settingsChanged();
    void awayChanged();
    void recapChanged();
    // The user came back and something was said meanwhile: recap to show
    void recapReady();

private:
    void save(const char *key, const QVariant &value) const;
    // Measured while something needs it, more often while away
    void updateMonitor();

    // A message that came before the user was found away
    struct Recent
    {
        QString network;
        QString networkName;
        QString conversation;
        bool privateConversation;
        bool mention;
        QDateTime time;
    };

    QString m_settingsFile;
    bool m_enabled = true;
    int m_minutes = 10;
    QString m_message;
    bool m_recapEnabled = true;
    bool m_started = false;
    IdleMonitor m_monitor;
    QElapsedTimer m_clock;
    Away::Presence m_presence;
    Away::Recap m_recap;
    QList<Recent> m_recent; // the last `minutes` (and a margin)
    QVariantList m_shown;
    QDateTime m_shownSince;
    QDateTime m_shownUntil;
};
