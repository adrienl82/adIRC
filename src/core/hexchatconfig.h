// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// HexChat's settings, as adIRC can take them over (ClientConfig): the
// networks of its network list (servlist.conf) with their server, nick,
// channels and commands on connect; the nick and names of the networks
// that use the global ones, and the highlighted words (hexchat.conf); the
// ignore list (ignore.conf) and the friends (notify.conf).
//
// Never a password. Those of the networks are not kept, only whether there
// is one, to tell the user where to enter theirs. The commands on connect
// that hold one (NickServ IDENTIFY, PASS, OPER, AUTH, HexChat's %p...) and
// the channels that have a key are left out, and said to be.
namespace HexChatConfig {
// HexChat's folder on this system (with servlist.conf or hexchat.conf),
// empty if there is none
QString defaultFolder();
ClientConfig read(const QString &folder);
} // namespace HexChatConfig
