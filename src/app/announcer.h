// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "messagemodel.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

// What a screen reader is told of what comes, without the focus moving (an
// announcement): the lines of the conversation shown, and those meant for
// the user elsewhere (mentions, private messages, offers of files), as the
// preferences choose; only while adIRC's window is in front. Lines that come
// together (a reply of the server, a paste) are read a few at a time, then
// how many others came. The choice is kept in the profile.
class Announcer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The announcer belongs to the client")
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY modeChanged)

public:
    enum Mode {
        // The lines of the conversation shown, and those for the user
        // elsewhere
        Everything,
        // Those for the user only, and the errors where the user is
        ForUser,
        Nothing
    };
    Q_ENUM(Mode)

    struct Announcement
    {
        QString text;
        // Interrupts what the screen reader is saying
        bool assertive = false;
        // Meant for the user: never held back in a burst
        bool forUser = false;

        bool isEmpty() const { return text.isEmpty(); }
    };

    // Lines less than this apart are one burst, of which the first ones are
    // read
    static constexpr int BurstGapMs = 300;
    static constexpr int BurstLines = 3;

    explicit Announcer(const QString &settingsFile, QObject *parent = nullptr);

    Mode mode() const { return m_mode; }
    void setMode(Mode mode);

    // What a line added to a conversation is told as: `where` is the
    // conversation's name, `current` whether it is the one shown, `level`
    // what it notifies; `mentions` and `privateMessages` are the Notifier's,
    // for a conversation left to them. Nothing for the user's own lines, the
    // server's history, old lines and, in the conversation shown, the
    // arrivals, departures and changes of nick or modes.
    Announcement decide(const QString &where, bool privateConversation, const MessageLine &line, bool current,
                        Buffer::NotifyLevel level, bool mentions, bool privateMessages, const QDateTime &now) const;

    // A line added: told, if the window is in front
    void lineAdded(const QString &where, bool privateConversation, const MessageLine &line, bool current,
                   bool windowActive, Buffer::NotifyLevel level, bool mentions, bool privateMessages);
    // Something for the user that is not a line (an offer, friends online),
    // `wanted` as its notification would be
    void eventAdded(const QString &text, bool windowActive, bool wanted);

    // An announcement at `elapsed` milliseconds (of a clock of its own, for
    // the tests): told, or held as a line of a burst
    void add(const Announcement &announcement, qint64 elapsed);
    // The burst is over: what it held is told
    void endBurst();

signals:
    void modeChanged();
    // Told to the screen reader
    void announced(const QString &text, bool assertive);

private:
    void announce(const Announcement &announcement);

    QString m_settingsFile;
    Mode m_mode = Everything;
    QElapsedTimer m_clock;
    QTimer m_burstTimer;
    qint64 m_lastLine = -1;
    int m_burstTold = 0;
    int m_held = 0;
    Announcement m_lastHeld;
};
