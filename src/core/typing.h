// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// IRCv3 typing notifications: the client tag +typing, sent with TAGMSG to a
// channel or a person (https://ircv3.net/specs/client-tags/typing).
// "active" while someone writes, "paused" once they stop without clearing
// what they wrote, "done" once they clear it without sending it; their
// message ends it too. Times in milliseconds, from any fixed origin.
namespace Typing {

enum State { None, Active, Paused, Done };

// The value of the tag ("active"...), and back: None for another one
QString name(State state);
State fromName(const QString &value);

// The time for the notifications: monotonic, in milliseconds
qint64 now();

// What one conversation is told of the user's typing as the input changes:
// "active" at once, then again every Interval while they keep writing,
// "paused" after PauseAfter without a change, "done" once cleared. Never
// two notifications within Interval of each other: what comes meanwhile
// waits for its turn.
class Outgoing
{
public:
    // The least time between two notifications to a conversation (the
    // spec's throttle)
    static constexpr qint64 Interval = 3000;
    // No change for this long: "paused" (adIRC's choice, before the 6 s
    // after which the others drop "active")
    static constexpr qint64 PauseAfter = 5000;
    // After a message, no notification for this long: an error answering
    // the message comes first, not taken for an answer to a notification
    static constexpr qint64 AfterMessage = 2000;

    // The input at `now`: a message being written, or not (empty, a command)
    void input(bool writing, qint64 now);
    // A message was sent at `now`: it ends the typing for the others,
    // without "done"; what follows waits AfterMessage at least
    void sent(qint64 now);
    // The notification to send at `now`, None for none
    State due(qint64 now) const;
    // It was sent
    void markSent(State state, qint64 now);
    // When due() may give one, from `now` on (`now`: at once), -1 for never
    qint64 next(qint64 now) const;
    // Nothing to send now nor later, no notification to wait after, the
    // others told nothing that stays: can be forgotten
    bool idle(qint64 now) const;

private:
    // No notification before this (Interval after the last one,
    // AfterMessage after a message)
    qint64 notBefore() const;

    State m_wanted = None;  // what the others should know
    State m_told = None;    // what they were told last
    qint64 m_toldAt = -1;   // when (-1: never)
    qint64 m_changedAt = 0; // the input's last change
    qint64 m_sentAt = -1;   // the last message (-1: none)
};

// Who writes in a conversation, from what they send: "active" counts for
// ActiveFor, "paused" for PausedFor (the spec's times), until "done", a
// message of theirs, or their leaving. Nicks compared regardless of case.
class People
{
public:
    static constexpr qint64 ActiveFor = 6000;
    static constexpr qint64 PausedFor = 30000;

    // A notification from `nick` at `now`; whether writing() changed
    bool notify(const QString &nick, State state, qint64 now);
    // They no longer write: a message of theirs, their leaving
    bool remove(const QString &nick);
    bool rename(const QString &from, const QString &to);
    // Those whose time ran out at `now` dropped
    bool expire(qint64 now);
    bool clear();
    // Those writing now ("active"), in the order they started
    QStringList writing() const;
    // When expire() drops someone, -1 for never
    qint64 next() const;
    bool isEmpty() const { return m_people.isEmpty(); }

private:
    struct Person
    {
        QString nick;
        State state;
        qint64 until;
    };

    qsizetype indexOf(const QString &nick) const;

    QList<Person> m_people; // in the order they started
};

} // namespace Typing
