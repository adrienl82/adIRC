// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLockFile>
#include <QObject>
#include <QString>

class QDeadlineTimer;
class QLocalServer;
class QLocalSocket;

// One adIRC per profile. The first one locks the profile and listens on a
// local socket; adIRC started again with the same profile brings that one's
// window back, from the notification area too, rather than connecting to the
// servers a second time.
class SingleInstance : public QObject
{
    Q_OBJECT

public:
    enum class Claim {
        // This adIRC is the profile's one
        Primary,
        // The adIRC running with the profile was asked to show itself
        Shown,
        // One holds the profile but does not answer
        NoAnswer,
    };
    Q_ENUM(Claim)

    explicit SingleInstance(const QString &profile, QObject *parent = nullptr);
    ~SingleInstance() override;

    // Waits up to timeoutMs for an adIRC that is starting or quitting; the
    // one running is given the irc:// link this one was started with
    Claim claim(int timeoutMs = 10000, const QString &link = QString());

    // The local socket of a profile's adIRC
    static QString serverName(const QString &profile);

signals:
    // adIRC was started again with this profile
    void showRequested();
    // An adIRC started with an irc:// link: this one opens it
    void linkRequested(const QString &link);

private:
    bool askToShow(const QDeadlineTimer &deadline, const QString &link);
    void listen();
    void serve(QLocalSocket *socket);

    QString m_name;
    QLockFile m_lock;
    QLocalServer *m_server = nullptr;
};
