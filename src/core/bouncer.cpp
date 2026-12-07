// SPDX-License-Identifier: GPL-3.0-or-later
#include "bouncer.h"

#include "ircmessage.h"

namespace Bouncer {

QList<Change> parseAttributes(const QString &text)
{
    QList<Change> out;
    // The separators of the values are escaped (\:): they are not cut
    for (const QString &item : text.split(u';', Qt::SkipEmptyParts)) {
        const qsizetype equals = item.indexOf(u'=');
        const QString key = equals < 0 ? item : item.left(equals);
        if (key.isEmpty())
            continue;
        const QString value = equals < 0 ? QString() : IrcMessage::unescapeTagValue(item.mid(equals + 1));
        // As message tags: an empty value is no value
        out.append({key, value.isEmpty() ? std::nullopt : std::optional<QString>(value)});
    }
    return out;
}

QString formatAttributes(const QList<std::pair<QString, QString>> &attributes)
{
    QStringList items;
    for (const auto &[key, value] : attributes)
        items << (value.isEmpty() ? key : key + u'=' + IrcMessage::escapeTagValue(value));
    return items.join(u';');
}

void apply(QHash<QString, QString> &network, const QList<Change> &changes)
{
    for (const auto &[key, value] : changes) {
        if (value)
            network.insert(key, *value);
        else
            network.remove(key);
    }
}

QString nameOf(const QHash<QString, QString> &network)
{
    const QString name = network.value(QStringLiteral("name")).trimmed();
    return name.isEmpty() ? network.value(QStringLiteral("host")) : name;
}

} // namespace Bouncer
