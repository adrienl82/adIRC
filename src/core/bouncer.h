// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <optional>
#include <utility>

// The networks of a bouncer (soju): it stays connected to each of the
// user's networks, and each connection of a client is bound to one of them
// (BOUNCER BIND, before CAP END), or to none, for the bouncer itself. That
// one lists them (BOUNCER NETWORK lines, in a batch), tells what changes
// (with soju.im/bouncer-networks-notify), and adds, changes and removes
// them when asked. Their attributes are written as message tags:
// "name=Libera\sChat;host=irc.libera.chat;state=connected".
// https://codeberg.org/emersion/soju/src/branch/master/doc/ext/bouncer-networks.md
namespace Bouncer {

// The capability, the one of the notifications, and the batch of a list
inline constexpr QLatin1StringView Cap("soju.im/bouncer-networks");
inline constexpr QLatin1StringView NotifyCap("soju.im/bouncer-networks-notify");
inline constexpr QLatin1StringView ListBatch("soju.im/bouncer-networks");
// The id of the network a connection is bound to (ISUPPORT)
inline constexpr QLatin1StringView NetIdToken("BOUNCER_NETID");

// An attribute of a BOUNCER NETWORK line: its value, or none when it was
// taken away ("realname" alone, or "realname=")
using Change = std::pair<QString, std::optional<QString>>;

// "name=Libera\sChat;tls=1;realname": the name "Libera Chat", tls "1",
// the real name taken away
QList<Change> parseAttributes(const QString &text);
// For BOUNCER ADDNETWORK and CHANGENETWORK, in this order: each value
// escaped, an empty one taking the attribute away
QString formatAttributes(const QList<std::pair<QString, QString>> &attributes);
// What is known of a network, with the changes of a BOUNCER NETWORK line
void apply(QHash<QString, QString> &network, const QList<Change> &changes);

// The name to show of a network: its own, else its host
QString nameOf(const QHash<QString, QString> &network);

} // namespace Bouncer
