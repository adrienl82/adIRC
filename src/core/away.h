// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

// The user away from the computer: when they leave and come back, from how
// long it has gone without input, and what they missed meanwhile (the recap
// shown on their return). Times in milliseconds, from any fixed origin.
namespace Away {

// Away once the computer has gone `after` without input, back at the first
// input (the time without one is then shorter than `after` again)
class Presence
{
public:
    enum Change { None, Left, Back };

    void setAfter(qint64 after) { m_after = after; }
    qint64 after() const { return m_after; }
    // The time without input, measured at `now`: whether the user left or
    // came back
    Change update(qint64 idle, qint64 now);
    bool isAway() const { return m_away; }
    // When they left: their last input
    qint64 leftAt() const { return m_leftAt; }

private:
    qint64 m_after = 10 * 60 * 1000;
    bool m_away = false;
    qint64 m_leftAt = -1;
};

// What came in one conversation while the user was away
struct Entry
{
    QString network;      // the session's log key: where it is found again
    QString networkName;  // as shown
    QString conversation; // the channel or the nick
    bool privateConversation = false;
    int messages = 0;     // from the others
    int mentions = 0;     // of them, those meant for the user
    QDateTime last;       // the last one
};

// The conversations where something was said since the user left
class Recap
{
public:
    // From `since` on (the user's last input)
    void start(const QDateTime &since);
    void clear();
    bool isRunning() const { return m_since.isValid(); }
    QDateTime since() const { return m_since; }

    // A message from someone else, said at `time`: one from before `since`
    // (the history a server plays back) is not counted
    void add(const QString &network, const QString &networkName, const QString &conversation,
             bool privateConversation, bool mention, const QDateTime &time);
    bool isEmpty() const { return m_entries.isEmpty(); }
    // The most pressing first: with mentions, then private conversations,
    // then the others; each by the number of messages, then the latest
    QList<Entry> entries() const;

private:
    QDateTime m_since;
    QList<Entry> m_entries;
};

} // namespace Away
