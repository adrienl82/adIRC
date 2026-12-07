// SPDX-License-Identifier: GPL-3.0-or-later
#include "autoaway.h"

#include "messagemodel.h"

#include <QSettings>

#include <algorithm>

namespace {

const QString settingsGroup = QStringLiteral("away/");

// What came just before the user was found away (their last input is
// `minutes` before) is kept this much longer
constexpr qint64 recentMargin = 60 * 1000;

QVariantList toVariant(const QList<Away::Entry> &entries)
{
    QVariantList out;
    for (const Away::Entry &e : entries) {
        out << QVariantMap{
            {QStringLiteral("network"), e.network},
            {QStringLiteral("networkName"), e.networkName},
            {QStringLiteral("conversation"), e.conversation},
            {QStringLiteral("private"), e.privateConversation},
            {QStringLiteral("messages"), e.messages},
            {QStringLiteral("mentions"), e.mentions},
            {QStringLiteral("last"), e.last},
        };
    }
    return out;
}

} // namespace

AutoAway::AutoAway(const QString &settingsFile, QObject *parent)
    : QObject(parent)
    , m_settingsFile(settingsFile)
{
    const QSettings settings(m_settingsFile, QSettings::IniFormat);
    m_enabled = settings.value(settingsGroup + QLatin1String("auto"), true).toBool();
    m_minutes = std::clamp(settings.value(settingsGroup + QLatin1String("minutes"), 10).toInt(), MinMinutes,
                           MaxMinutes);
    m_message = settings.value(settingsGroup + QLatin1String("message")).toString().trimmed();
    m_recapEnabled = settings.value(settingsGroup + QLatin1String("recap"), true).toBool();
    m_presence.setAfter(qint64(m_minutes) * 60 * 1000);
    m_clock.start();
    connect(&m_monitor, &IdleMonitor::measured, this, &AutoAway::measured);
}

void AutoAway::save(const char *key, const QVariant &value) const
{
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(settingsGroup + QLatin1String(key), value);
}

void AutoAway::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    save("auto", enabled);
    updateMonitor();
    emit settingsChanged();
}

void AutoAway::setMinutes(int minutes)
{
    minutes = std::clamp(minutes, MinMinutes, MaxMinutes);
    if (minutes == m_minutes)
        return;
    m_minutes = minutes;
    m_presence.setAfter(qint64(minutes) * 60 * 1000);
    save("minutes", minutes);
    emit settingsChanged();
}

void AutoAway::setMessage(const QString &message)
{
    const QString trimmed = message.trimmed();
    if (trimmed == m_message)
        return;
    m_message = trimmed;
    save("message", trimmed);
    emit settingsChanged();
}

QString AutoAway::defaultMessage() const
{
    return tr("Away");
}

QString AutoAway::awayMessage() const
{
    return m_message.isEmpty() ? defaultMessage() : m_message;
}

void AutoAway::setRecapEnabled(bool enabled)
{
    if (enabled == m_recapEnabled)
        return;
    m_recapEnabled = enabled;
    save("recap", enabled);
    if (!enabled)
        m_recent.clear();
    updateMonitor();
    emit settingsChanged();
}

void AutoAway::start()
{
    m_started = true;
    updateMonitor();
}

void AutoAway::updateMonitor()
{
    if (!m_started || (!m_enabled && !m_recapEnabled)) {
        m_monitor.stop();
        return;
    }
    // While away, often, and adIRC's own input at once: the return is seen
    // without waiting
    const int interval = m_presence.isAway() ? 1000 : 5000;
    m_monitor.setWatchInput(m_presence.isAway());
    if (m_monitor.isStarted())
        m_monitor.setInterval(interval);
    else
        m_monitor.start(interval);
}

void AutoAway::measured(qint64 idle)
{
    switch (m_presence.update(idle, m_clock.elapsed())) {
    case Away::Presence::Left: {
        // From their last input: what came since is theirs to read
        const QDateTime since = QDateTime::currentDateTime().addMSecs(-idle);
        m_recap.start(since);
        for (const Recent &r : std::as_const(m_recent))
            m_recap.add(r.network, r.networkName, r.conversation, r.privateConversation, r.mention, r.time);
        m_recent.clear();
        updateMonitor();
        emit awayChanged();
        break;
    }
    case Away::Presence::Back: {
        const bool show = m_recapEnabled && !m_recap.isEmpty();
        if (show) {
            m_shown = toVariant(m_recap.entries());
            m_shownSince = m_recap.since();
            m_shownUntil = QDateTime::currentDateTime();
        }
        m_recap.clear();
        updateMonitor();
        emit awayChanged();
        if (show) {
            emit recapChanged();
            emit recapReady();
        }
        break;
    }
    case Away::Presence::None:
        break;
    }
}

void AutoAway::noteMessage(const QString &network, const QString &networkName, const QString &conversation,
                           bool privateConversation, const MessageLine &line)
{
    if (!m_recapEnabled || !m_monitor.isStarted())
        return;
    if (m_presence.isAway()) {
        m_recap.add(network, networkName, conversation, privateConversation, line.highlight, line.time);
        return;
    }
    // Not found away yet: kept for when they are (their last input may be
    // before it)
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime oldest = now.addMSecs(-(qint64(m_minutes) * 60 * 1000 + recentMargin));
    m_recent.removeIf([&oldest](const Recent &r) { return r.time < oldest; });
    const QDateTime time = line.time.isValid() ? line.time : now;
    // Older (history played back on joining): before their last input
    if (time < oldest)
        return;
    m_recent.append({network, networkName, conversation, privateConversation, line.highlight, time});
}

void AutoAway::dismissRecap()
{
    if (m_shown.isEmpty())
        return;
    m_shown.clear();
    m_shownSince = QDateTime();
    m_shownUntil = QDateTime();
    emit recapChanged();
}
