// SPDX-License-Identifier: GPL-3.0-or-later
#include "stspolicies.h"

#include <QSettings>
#include <QTimeZone>

namespace {
QString keyOf(const QString &host)
{
    return host.trimmed().toLower();
}
} // namespace

void StsPolicies::received(const QString &host, quint16 port, qint64 duration, bool preload, const QDateTime &now)
{
    const QString key = keyOf(host);
    if (key.isEmpty())
        return;
    if (duration <= 0 || port == 0) {
        m_policies.remove(key);
        return;
    }
    m_policies.insert(key, {port, duration, now.addSecs(duration), preload});
}

void StsPolicies::closed(const QString &host, const QDateTime &now)
{
    const auto it = m_policies.find(keyOf(host));
    if (it != m_policies.end() && it->expiry > now)
        it->expiry = now.addSecs(it->duration);
}

std::optional<StsPolicies::Policy> StsPolicies::policyFor(const QString &host, const QDateTime &now) const
{
    const auto it = m_policies.constFind(keyOf(host));
    if (it == m_policies.constEnd() || it->expiry <= now)
        return std::nullopt;
    return *it;
}

// One line a host: "port duration expiry preload", the expiry in seconds
// since 1970 (UTC)
void StsPolicies::load(QSettings &settings)
{
    m_policies.clear();
    settings.beginGroup(QStringLiteral("sts"));
    for (const QString &host : settings.childKeys()) {
        const QStringList parts = settings.value(host).toString().split(u' ', Qt::SkipEmptyParts);
        if (parts.size() < 3)
            continue;
        Policy p;
        p.port = quint16(parts.at(0).toUInt());
        p.duration = parts.at(1).toLongLong();
        p.expiry = QDateTime::fromSecsSinceEpoch(parts.at(2).toLongLong(), QTimeZone::UTC);
        p.preload = parts.value(3) == QLatin1String("preload");
        if (p.port != 0 && p.duration > 0)
            m_policies.insert(keyOf(host), p);
    }
    settings.endGroup();
}

void StsPolicies::save(QSettings &settings) const
{
    settings.remove(QStringLiteral("sts"));
    if (m_policies.isEmpty())
        return;
    settings.beginGroup(QStringLiteral("sts"));
    for (auto it = m_policies.constBegin(); it != m_policies.constEnd(); ++it) {
        QString line = QStringLiteral("%1 %2 %3").arg(it->port).arg(it->duration).arg(it->expiry.toSecsSinceEpoch());
        if (it->preload)
            line += QStringLiteral(" preload");
        settings.setValue(it.key(), line);
    }
    settings.endGroup();
}
