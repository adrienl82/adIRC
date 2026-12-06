// SPDX-License-Identifier: GPL-3.0-or-later
#include "notifier.h"

#include "ircformatter.h"

#include <QSettings>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#elif defined(Q_OS_MACOS)
#include <AudioToolbox/AudioServices.h>
#else
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#endif

namespace {

const QString settingsGroup = QStringLiteral("notifications/");
const QString highlightWordsKey = QStringLiteral("highlights/words");
const QString highlightExceptionsKey = QStringLiteral("highlights/exceptions");

// At most `max` characters (UTF-16), without cutting a character in two
QString shortened(QString text, int max)
{
    text = text.simplified();
    if (text.size() <= max)
        return text;
    text.truncate(max - 1);
    if (text.back().isHighSurrogate())
        text.chop(1);
    return text.trimmed() + QChar(0x2026);
}

#if defined(Q_OS_WIN)
// A full-screen program (game, video, presentation) or a locked session:
// Windows holds its own notifications back then
bool userIsBusy()
{
    QUERY_USER_NOTIFICATION_STATE state;
    return SUCCEEDED(SHQueryUserNotificationState(&state)) && state != QUNS_ACCEPTS_NOTIFICATIONS;
}
#else
bool userIsBusy()
{
    return false;
}
#endif

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
// The freedesktop "message-new-instant" sound, with what can play it here
QStringList soundCommand()
{
    const QString canberra = QStandardPaths::findExecutable(QStringLiteral("canberra-gtk-play"));
    if (!canberra.isEmpty())
        return {canberra, QStringLiteral("--id=message-new-instant"), QStringLiteral("--description=adIRC")};
    const QString file = QStringLiteral("/usr/share/sounds/freedesktop/stereo/message-new-instant.oga");
    if (!QFileInfo::exists(file))
        return {};
    for (const QString &player : {QStringLiteral("pw-play"), QStringLiteral("paplay")}) {
        const QString path = QStandardPaths::findExecutable(player);
        if (!path.isEmpty())
            return {path, file};
    }
    return {};
}
#endif

} // namespace

Notifier::Notifier(const QString &settingsFile, QObject *parent)
    : QObject(parent)
    , m_settingsFile(settingsFile)
{
    const QSettings settings(m_settingsFile, QSettings::IniFormat);
    m_mentions = settings.value(settingsGroup + QStringLiteral("mentions"), true).toBool();
    m_privateMessages = settings.value(settingsGroup + QStringLiteral("privateMessages"), true).toBool();
    m_friends = settings.value(settingsGroup + QStringLiteral("friends"), true).toBool();
    m_popups = settings.value(settingsGroup + QStringLiteral("popups"), true).toBool();
    m_sound = settings.value(settingsGroup + QStringLiteral("sound"), true).toBool();
    m_flash = settings.value(settingsGroup + QStringLiteral("flash"), true).toBool();
    m_badge = settings.value(settingsGroup + QStringLiteral("badge"), true).toBool();
    m_highlightWords = settings.value(highlightWordsKey).toString();
    m_highlightExceptions = settings.value(highlightExceptionsKey).toString();
    m_highlighter.setWords(m_highlightWords.split(u'\n'));
    m_highlighter.setExceptions(m_highlightExceptions.split(u'\n'));
}

void Notifier::setHighlightWords(const QString &text)
{
    if (text == m_highlightWords)
        return;
    m_highlightWords = text;
    m_highlighter.setWords(text.split(u'\n'));
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    if (m_highlighter.words().isEmpty())
        settings.remove(highlightWordsKey);
    else
        settings.setValue(highlightWordsKey, text);
    emit highlightsChanged();
}

void Notifier::setHighlightExceptions(const QString &text)
{
    if (text == m_highlightExceptions)
        return;
    m_highlightExceptions = text;
    m_highlighter.setExceptions(text.split(u'\n'));
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    if (m_highlighter.exceptions().isEmpty())
        settings.remove(highlightExceptionsKey);
    else
        settings.setValue(highlightExceptionsKey, text);
    emit highlightsChanged();
}

void Notifier::set(bool &setting, bool on, const char *key)
{
    if (setting == on)
        return;
    setting = on;
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(settingsGroup + QLatin1String(key), on);
    emit settingsChanged();
}

bool Notifier::popupsHaveSound()
{
#if defined(Q_OS_WIN)
    return true;
#else
    return false;
#endif
}

Notifier::Alert Notifier::decide(const QObject *buffer, const QString &where, bool privateConversation,
                                 const MessageLine &line, bool current, bool windowActive, const QDateTime &now,
                                 Buffer::NotifyLevel level)
{
    Alert alert;
    // Said while the user was away (the server's history): counted, not announced
    if (line.self || line.replayed || (line.kind != MessageModel::Message && line.kind != MessageModel::Action))
        return alert;
    const bool wanted = Buffer::wants(level, privateConversation, line.highlight, m_mentions, m_privateMessages);
    // Being read already
    if (!wanted || (current && windowActive))
        return alert;
    if (line.time.isValid() && line.time.secsTo(now) > StaleSeconds)
        return alert;

    // A popup and the taskbar only when the window is in the background:
    // otherwise the list of conversations shows it
    alert.popup = m_popups && !windowActive;
    alert.flash = m_flash && !windowActive;
    alert.sound = m_sound && !(alert.popup && popupsHaveSound());
    if (alert.isEmpty())
        return alert;

    const auto last = m_lastAlert.constFind(buffer);
    if (last != m_lastAlert.cend()) {
        const qint64 elapsed = last.value().msecsTo(now);
        if (elapsed >= 0 && elapsed < CooldownSeconds * 1000)
            return {};
    }
    for (auto it = m_lastAlert.begin(); it != m_lastAlert.end();) {
        if (qAbs(it.value().msecsTo(now)) >= CooldownSeconds * 1000)
            it = m_lastAlert.erase(it);
        else
            ++it;
    }
    m_lastAlert.insert(buffer, now);

    // The limits of Windows' notifications
    alert.title = shortened(privateConversation ? line.sender : tr("%1 in %2").arg(line.sender, where), 63);
    QString text = IrcFormatter::strip(line.text);
    if (line.kind == MessageModel::Action)
        text = QStringLiteral("* %1 %2").arg(line.sender, text);
    alert.text = shortened(text, 255);
    return alert;
}

void Notifier::notify(QObject *buffer, const QString &where, bool privateConversation, const MessageLine &line,
                      bool current, bool windowActive, Buffer::NotifyLevel level)
{
    const Alert alert = decide(buffer, where, privateConversation, line, current, windowActive,
                               QDateTime::currentDateTimeUtc(), level);
    if (alert.popup)
        emit popupRequested(buffer, alert.title, alert.text);
    if (alert.flash)
        emit flashRequested();
    if (alert.sound && !userIsBusy())
        playSound();
}

void Notifier::notifyEvent(QObject *buffer, const QString &title, const QString &text, bool windowActive,
                           Buffer::NotifyLevel level)
{
    // As a private message, or as the conversation is set
    if (level == Buffer::NotifyDefault ? !m_privateMessages : level == Buffer::NotifyNothing)
        return;
    // In front, adIRC shows it: a sound only
    const bool popup = m_popups && !windowActive;
    const bool flash = m_flash && !windowActive;
    const bool sound = m_sound && !(popup && popupsHaveSound());
    if (popup)
        emit popupRequested(buffer, shortened(title, 63), shortened(text, 255));
    if (flash)
        emit flashRequested();
    if (sound && !userIsBusy())
        playSound();
}

Notifier::Alert Notifier::decideFriends(const QStringList &nicks, const QString &network, bool windowActive,
                                        const QDateTime &now)
{
    Alert alert;
    if (!m_friends || nicks.isEmpty())
        return alert;
    alert.popup = m_popups && !windowActive;
    alert.sound = m_sound && !(alert.popup && popupsHaveSound());
    if (alert.isEmpty())
        return alert;
    if (m_lastFriendAlert.isValid()) {
        const qint64 elapsed = m_lastFriendAlert.msecsTo(now);
        if (elapsed >= 0 && elapsed < CooldownSeconds * 1000)
            return {};
    }
    m_lastFriendAlert = now;
    alert.title = shortened(nicks.join(QStringLiteral(", ")), 63);
    alert.text = shortened(nicks.size() == 1 ? tr("is online on %1").arg(network) : tr("are online on %1").arg(network),
                           255);
    return alert;
}

void Notifier::notifyFriends(QObject *buffer, const QStringList &nicks, const QString &network, bool windowActive)
{
    const Alert alert = decideFriends(nicks, network, windowActive, QDateTime::currentDateTimeUtc());
    if (alert.popup)
        emit popupRequested(buffer, alert.title, alert.text);
    if (alert.sound && !userIsBusy())
        playSound();
}

void Notifier::preview()
{
    if (m_popups) {
        emit popupRequested(nullptr, QStringLiteral("adIRC"),
                            tr("Mentions of your nick and private messages will be announced like this."));
    }
    if (m_sound && !(m_popups && popupsHaveSound()))
        playSound();
}

void Notifier::playSound() const
{
#if defined(Q_OS_WIN)
    // The "Instant Message Notification" of the sound scheme, at the volume
    // of the system sounds
    PlaySoundW(L"Notification.IM", nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT | SND_SYSTEM);
#elif defined(Q_OS_MACOS)
    AudioServicesPlayAlertSound(kSystemSoundID_UserPreferredAlert);
#else
    static const QStringList command = soundCommand();
    if (!command.isEmpty())
        QProcess::startDetached(command.first(), command.mid(1));
#endif
}
