// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"
#include "highlighter.h"
#include "messagemodel.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// Alerts for what is meant for the user: mentions of their nick (or of the
// words they chose) and private messages, in a conversation they are not
// looking at, and friends coming online. An alert is a desktop notification
// and the taskbar button flashing when the window is in the background, and
// a sound. The choices are kept in the profile; a conversation can have its
// own (Buffer::notifyLevel), which comes first.
class Notifier : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The notifier belongs to the client")
    Q_PROPERTY(bool mentions READ mentions WRITE setMentions NOTIFY settingsChanged)
    Q_PROPERTY(bool privateMessages READ privateMessages WRITE setPrivateMessages NOTIFY settingsChanged)
    Q_PROPERTY(bool friends READ friends WRITE setFriends NOTIFY settingsChanged)
    Q_PROPERTY(bool popups READ popups WRITE setPopups NOTIFY settingsChanged)
    Q_PROPERTY(bool sound READ sound WRITE setSound NOTIFY settingsChanged)
    Q_PROPERTY(bool flash READ flash WRITE setFlash NOTIFY settingsChanged)
    // The number of the mentions and private messages not read yet, on
    // adIRC's icon (ClientController::mentionCount)
    Q_PROPERTY(bool badge READ badge WRITE setBadge NOTIFY settingsChanged)
    // On Windows the notifications play the system's sound themselves (set
    // in Windows' settings: System > Notifications)
    Q_PROPERTY(bool popupsHaveSound READ popupsHaveSound CONSTANT)
    // What highlights a message besides the nick (Highlighter): words, one
    // per line as typed, and the people whose messages never do
    Q_PROPERTY(QString highlightWords READ highlightWords WRITE setHighlightWords NOTIFY highlightsChanged)
    Q_PROPERTY(QString highlightExceptions READ highlightExceptions WRITE setHighlightExceptions
                   NOTIFY highlightsChanged)
    // The lines of highlightWords that cannot be used, each with why
    Q_PROPERTY(QStringList highlightErrors READ highlightErrors NOTIFY highlightsChanged)

public:
    struct Alert
    {
        bool popup = false;
        bool sound = false;
        bool flash = false;
        QString title;
        QString text;

        bool isEmpty() const { return !popup && !sound && !flash; }
    };

    // One alert at most per conversation in this time
    static constexpr int CooldownSeconds = 5;
    // Older lines are history played back (by a bouncer), not news
    static constexpr int StaleSeconds = 300;

    explicit Notifier(const QString &settingsFile, QObject *parent = nullptr);

    bool mentions() const { return m_mentions; }
    void setMentions(bool on) { set(m_mentions, on, "mentions"); }
    bool privateMessages() const { return m_privateMessages; }
    void setPrivateMessages(bool on) { set(m_privateMessages, on, "privateMessages"); }
    bool friends() const { return m_friends; }
    void setFriends(bool on) { set(m_friends, on, "friends"); }
    bool popups() const { return m_popups; }
    void setPopups(bool on) { set(m_popups, on, "popups"); }
    bool sound() const { return m_sound; }
    void setSound(bool on) { set(m_sound, on, "sound"); }
    bool flash() const { return m_flash; }
    void setFlash(bool on) { set(m_flash, on, "flash"); }
    bool badge() const { return m_badge; }
    void setBadge(bool on) { set(m_badge, on, "badge"); }
    static bool popupsHaveSound();

    QString highlightWords() const { return m_highlightWords; }
    void setHighlightWords(const QString &text);
    QString highlightExceptions() const { return m_highlightExceptions; }
    void setHighlightExceptions(const QString &text);
    QStringList highlightErrors() const { return m_highlighter.errors(); }
    const Highlighter &highlighter() const { return m_highlighter; }

    // A line added to a conversation: `where` is its name, `current` whether
    // it is the one shown, `windowActive` whether the window has the focus,
    // `level` what the conversation notifies
    void notify(QObject *buffer, const QString &where, bool privateConversation, const MessageLine &line,
                bool current, bool windowActive, Buffer::NotifyLevel level = Buffer::NotifyDefault);

    // Something for the user that is not a message (an offer of a file or of
    // a chat), as a private message would be; nothing in a muted conversation
    void notifyEvent(QObject *buffer, const QString &title, const QString &text, bool windowActive,
                     Buffer::NotifyLevel level = Buffer::NotifyDefault);

    // Friends who came online on a network: a notification and a sound, not
    // the taskbar (nothing waits for an answer), and once in a while only:
    // after a netsplit, they all come back at once
    void notifyFriends(QObject *buffer, const QStringList &nicks, const QString &network, bool windowActive);
    Alert decideFriends(const QStringList &nicks, const QString &network, bool windowActive, const QDateTime &now);

    // What notify() does about a line, without doing it (for the tests).
    // An alert starts the conversation's cooldown.
    Alert decide(const QObject *buffer, const QString &where, bool privateConversation, const MessageLine &line,
                 bool current, bool windowActive, const QDateTime &now,
                 Buffer::NotifyLevel level = Buffer::NotifyDefault);

    // An example of the alerts, as they are set
    Q_INVOKABLE void preview();
    Q_INVOKABLE void playSound() const;

signals:
    void settingsChanged();
    void highlightsChanged();
    // A desktop notification to show, about a line of `buffer` (null for
    // the preview)
    void popupRequested(QObject *buffer, const QString &title, const QString &text);
    // The window's taskbar button should flash (the Dock icon bounce)
    void flashRequested();

private:
    void set(bool &setting, bool on, const char *key);

    QString m_settingsFile;
    bool m_mentions = true;
    bool m_privateMessages = true;
    bool m_friends = true;
    bool m_popups = true;
    bool m_sound = true;
    bool m_flash = true;
    bool m_badge = true;
    QHash<const QObject *, QDateTime> m_lastAlert;
    QDateTime m_lastFriendAlert;
    QString m_highlightWords;
    QString m_highlightExceptions;
    Highlighter m_highlighter;
};
