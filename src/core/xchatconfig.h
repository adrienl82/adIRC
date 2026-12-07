// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// XChat 2's settings (and XChat-WDK's, before it became HexChat), as adIRC
// can take them over (ClientConfig): the networks of its network list
// (servlist_.conf) with their server, nick, channels and commands on
// connect; the nick and names of the networks that use the global ones and
// the highlighted words (xchat.conf); the ignore list (ignore.conf) and the
// friends (notify.conf).
//
// Never a password: XChat keeps those of the networks (the server's and
// NickServ's) in plain text in servlist_.conf; adIRC reads only whether
// there is one.
namespace XChatConfig {
// XChat's folder on this system: "X-Chat 2" in %APPDATA% on Windows,
// ~/.xchat2 elsewhere; empty if there is none
QString defaultFolder();
ClientConfig read(const QString &folder);
} // namespace XChatConfig
