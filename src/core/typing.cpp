// SPDX-License-Identifier: GPL-3.0-or-later
#include "typing.h"

#include <QElapsedTimer>

#include <algorithm>
#include <limits>

namespace Typing {

QString name(State state)
{
    switch (state) {
    case Active:
        return QStringLiteral("active");
    case Paused:
        return QStringLiteral("paused");
    case Done:
        return QStringLiteral("done");
    case None:
        break;
    }
    return {};
}

State fromName(const QString &value)
{
    if (value == QLatin1String("active"))
        return Active;
    if (value == QLatin1String("paused"))
        return Paused;
    if (value == QLatin1String("done"))
        return Done;
    return None;
}

qint64 now()
{
    static const QElapsedTimer clock = [] {
        QElapsedTimer timer;
        timer.start();
        return timer;
    }();
    return clock.elapsed();
}

// ---------------------------------------------------------------------------
// Outgoing
// ---------------------------------------------------------------------------

void Outgoing::input(bool writing, qint64 now)
{
    if (writing) {
        m_wanted = Active;
        m_changedAt = now;
        return;
    }
    // "done" only where something was said
    m_wanted = m_told == Active || m_told == Paused ? Done : None;
}

void Outgoing::sent(qint64 now)
{
    m_wanted = None;
    m_told = None;
    m_sentAt = now;
}

qint64 Outgoing::notBefore() const
{
    qint64 at = std::numeric_limits<qint64>::min();
    if (m_toldAt >= 0)
        at = m_toldAt + Interval;
    if (m_sentAt >= 0)
        at = std::max(at, m_sentAt + AfterMessage);
    return at;
}

State Outgoing::due(qint64 now) const
{
    if (now < notBefore())
        return None;
    switch (m_wanted) {
    case Active:
        // Again while it changes; "paused" once it no longer does
        if (now - m_changedAt < PauseAfter)
            return m_told != Active || m_changedAt > m_toldAt ? Active : None;
        return m_told == Active ? Paused : None;
    case Done:
        return m_told == Active || m_told == Paused ? Done : None;
    case Paused:
    case None:
        break;
    }
    return None;
}

void Outgoing::markSent(State state, qint64 now)
{
    m_told = state;
    m_toldAt = now;
    if (state == Done)
        m_wanted = None;
}

qint64 Outgoing::next(qint64 now) const
{
    const qint64 at = std::max(notBefore(), now);
    switch (m_wanted) {
    case Active: {
        const qint64 pauseAt = m_changedAt + PauseAfter;
        if ((m_told != Active || m_changedAt > m_toldAt) && at < pauseAt)
            return at;
        return m_told == Active ? std::max(at, pauseAt) : -1;
    }
    case Done:
        return m_told == Active || m_told == Paused ? at : -1;
    case Paused:
    case None:
        break;
    }
    return -1;
}

bool Outgoing::idle(qint64 now) const
{
    return m_wanted == None && m_told != Active && m_told != Paused && now >= notBefore();
}

// ---------------------------------------------------------------------------
// People
// ---------------------------------------------------------------------------

qsizetype People::indexOf(const QString &nick) const
{
    for (qsizetype i = 0; i < m_people.size(); ++i) {
        if (m_people.at(i).nick.compare(nick, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

bool People::notify(const QString &nick, State state, qint64 now)
{
    const qsizetype i = indexOf(nick);
    const bool was = i >= 0 && m_people.at(i).state == Active;
    switch (state) {
    case Active:
    case Paused: {
        const qint64 until = now + (state == Active ? ActiveFor : PausedFor);
        if (i >= 0)
            m_people[i] = {nick, state, until};
        else
            m_people.append({nick, state, until});
        return was != (state == Active);
    }
    case Done:
        if (i >= 0)
            m_people.removeAt(i);
        return was;
    case None:
        break;
    }
    return false;
}

bool People::remove(const QString &nick)
{
    const qsizetype i = indexOf(nick);
    if (i < 0)
        return false;
    const bool was = m_people.at(i).state == Active;
    m_people.removeAt(i);
    return was;
}

bool People::rename(const QString &from, const QString &to)
{
    const qsizetype i = indexOf(from);
    if (i < 0)
        return false;
    // Someone of that name before: the one who wrote is the one renamed
    bool changed = false;
    if (from.compare(to, Qt::CaseInsensitive) != 0)
        changed = remove(to);
    const qsizetype j = indexOf(from);
    m_people[j].nick = to;
    return changed || m_people.at(j).state == Active;
}

bool People::expire(qint64 now)
{
    bool changed = false;
    m_people.removeIf([now, &changed](const Person &p) {
        if (p.until > now)
            return false;
        changed = changed || p.state == Active;
        return true;
    });
    return changed;
}

bool People::clear()
{
    const bool changed = !writing().isEmpty();
    m_people.clear();
    return changed;
}

QStringList People::writing() const
{
    QStringList out;
    for (const Person &p : m_people) {
        if (p.state == Active)
            out << p.nick;
    }
    return out;
}

qint64 People::next() const
{
    qint64 out = -1;
    for (const Person &p : m_people)
        out = out < 0 ? p.until : std::min(out, p.until);
    return out;
}

} // namespace Typing
