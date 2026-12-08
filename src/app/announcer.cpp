// SPDX-License-Identifier: GPL-3.0-or-later
#include "announcer.h"

#include "ircformatter.h"
#include "notifier.h"

#include <QAccessible>
#include <QGuiApplication>
#include <QSettings>
#include <QWindow>

namespace {

const QString modeKey = QStringLiteral("accessibility/announce");

const char *modeName(Announcer::Mode mode)
{
    switch (mode) {
    case Announcer::ForUser:
        return "forUser";
    case Announcer::Nothing:
        return "nothing";
    case Announcer::Everything:
        break;
    }
    return "everything";
}

} // namespace

Announcer::Announcer(const QString &settingsFile, QObject *parent)
    : QObject(parent)
    , m_settingsFile(settingsFile)
{
    const QString saved = QSettings(m_settingsFile, QSettings::IniFormat).value(modeKey).toString();
    for (const Mode mode : {Everything, ForUser, Nothing}) {
        if (saved == QLatin1String(modeName(mode)))
            m_mode = mode;
    }
    m_clock.start();
    m_burstTimer.setSingleShot(true);
    m_burstTimer.setInterval(BurstGapMs);
    connect(&m_burstTimer, &QTimer::timeout, this, &Announcer::endBurst);
}

void Announcer::setMode(Mode mode)
{
    if (mode == m_mode || mode < Everything || mode > Nothing)
        return;
    m_mode = mode;
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(modeKey, QLatin1String(modeName(mode)));
    emit modeChanged();
}

Announcer::Announcement Announcer::decide(const QString &where, bool privateConversation, const MessageLine &line,
                                          bool current, Buffer::NotifyLevel level, bool mentions,
                                          bool privateMessages, const QDateTime &now) const
{
    // Not news: the user's own words, the server's history (a bouncer's
    // playback), a message deleted already
    if (m_mode == Nothing || line.self || line.replayed || line.redacted)
        return {};
    if (line.time.isValid() && line.time.secsTo(now) > Notifier::StaleSeconds)
        return {};
    const QString said = MessageModel::spokenText(line);
    if (said.isEmpty())
        return {};
    const bool forUser = Buffer::isSpokenByOthers(line)
                         && Buffer::wants(level, privateConversation, line.highlight, mentions, privateMessages);

    // Where the user is: in the order they come
    if (current) {
        if (forUser)
            return {said, false, true};
        const bool error = line.kind == MessageModel::Error || line.kind == MessageModel::Warning;
        if (error)
            return {said, false, true};
        const bool shown = Buffer::isSpokenByOthers(line) || line.kind == MessageModel::Info
                           || line.kind == MessageModel::Topic || line.kind == MessageModel::Kick;
        return m_mode == Everything && shown ? Announcement{said, false, false} : Announcement{};
    }

    // Elsewhere: what alerts are about (Notifier::decide), with where
    if (!forUser || (line.kind != MessageModel::Message && line.kind != MessageModel::Action))
        return {};
    const QString text = IrcFormatter::strip(line.text).simplified();
    if (privateConversation) {
        return {line.kind == MessageModel::Message ? tr("Private message from %1: %2").arg(line.sender, text)
                                                   : tr("Private message: %1").arg(said),
                true, true};
    }
    return {line.kind == MessageModel::Message ? tr("%1 in %2: %3").arg(line.sender, where, text)
                                               : tr("In %1: %2").arg(where, said),
            true, true};
}

void Announcer::lineAdded(const QString &where, bool privateConversation, const MessageLine &line, bool current,
                          bool windowActive, Buffer::NotifyLevel level, bool mentions, bool privateMessages)
{
    if (!windowActive || m_mode == Nothing)
        return;
    const Announcement announcement = decide(where, privateConversation, line, current, level, mentions,
                                             privateMessages, QDateTime::currentDateTimeUtc());
    if (!announcement.isEmpty())
        add(announcement, m_clock.elapsed());
}

void Announcer::eventAdded(const QString &text, bool windowActive, bool wanted)
{
    if (!windowActive || !wanted || m_mode == Nothing || text.isEmpty())
        return;
    add({text, false, true}, m_clock.elapsed());
}

void Announcer::add(const Announcement &announcement, qint64 elapsed)
{
    const bool burst = m_lastLine >= 0 && elapsed >= m_lastLine && elapsed - m_lastLine < BurstGapMs;
    m_lastLine = elapsed;
    if (!burst)
        endBurst();
    m_burstTimer.start();
    if (m_burstTold < BurstLines || announcement.forUser) {
        ++m_burstTold;
        announce(announcement);
        return;
    }
    ++m_held;
    m_lastHeld = announcement;
}

void Announcer::endBurst()
{
    m_burstTimer.stop();
    // One more line: itself
    if (m_held == 1)
        announce(m_lastHeld);
    else if (m_held > 1)
        announce({tr("%1 more lines").arg(m_held)});
    m_held = 0;
    m_burstTold = 0;
    m_lastHeld = {};
}

void Announcer::announce(const Announcement &announcement)
{
    emit announced(announcement.text, announcement.assertive);
    // Through adIRC's window, in front; nobody to tell without a screen
    // reader
    QWindow *window = QGuiApplication::focusWindow();
    if (!window || !QAccessible::isActive())
        return;
    QAccessibleAnnouncementEvent event(window, announcement.text);
    event.setPoliteness(announcement.assertive ? QAccessible::AnnouncementPoliteness::Assertive
                                               : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
}
