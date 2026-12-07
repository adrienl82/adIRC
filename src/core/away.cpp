// SPDX-License-Identifier: GPL-3.0-or-later
#include "away.h"

#include <algorithm>

namespace Away {

// ---------------------------------------------------------------------------
// Presence
// ---------------------------------------------------------------------------

Presence::Change Presence::update(qint64 idle, qint64 now)
{
    idle = std::max<qint64>(idle, 0);
    if (!m_away && idle >= m_after) {
        m_away = true;
        m_leftAt = now - idle;
        return Left;
    }
    // An input since they left (the time without one is short again; its
    // measure is not exact enough to compare their times)
    if (m_away && idle < m_after) {
        m_away = false;
        return Back;
    }
    return None;
}

// ---------------------------------------------------------------------------
// Recap
// ---------------------------------------------------------------------------

void Recap::start(const QDateTime &since)
{
    m_since = since;
    m_entries.clear();
}

void Recap::clear()
{
    m_since = QDateTime();
    m_entries.clear();
}

void Recap::add(const QString &network, const QString &networkName, const QString &conversation,
                bool privateConversation, bool mention, const QDateTime &time)
{
    if (!isRunning() || (time.isValid() && time < m_since))
        return;
    auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry &e) {
        return e.network == network && e.conversation.compare(conversation, Qt::CaseInsensitive) == 0;
    });
    if (it == m_entries.end()) {
        m_entries.append({network, networkName, conversation, privateConversation, 0, 0, {}});
        it = std::prev(m_entries.end());
    }
    ++it->messages;
    if (mention)
        ++it->mentions;
    const QDateTime when = time.isValid() ? time : QDateTime::currentDateTime();
    if (!it->last.isValid() || when > it->last)
        it->last = when;
}

QList<Entry> Recap::entries() const
{
    QList<Entry> sorted = m_entries;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Entry &a, const Entry &b) {
        const auto rank = [](const Entry &e) { return e.mentions > 0 ? 0 : e.privateConversation ? 1 : 2; };
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        if (a.mentions != b.mentions)
            return a.mentions > b.mentions;
        if (a.messages != b.messages)
            return a.messages > b.messages;
        return a.last > b.last;
    });
    return sorted;
}

} // namespace Away
