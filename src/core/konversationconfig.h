// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// Konversation's settings, from its konversationrc (KDE's KConfig format):
// its networks (server groups) with their servers, identity (nick, user
// name, real name, how it signs in), channels to join and commands on
// connect; the notify lists, the ignore list and the highlights.
//
// Konversation keeps the passwords in that file, in plain text (those of
// the identities, servers and channels): adIRC reads only whether there is
// one, to tell the user where to enter it again.
namespace KonversationConfig {

// The folder that holds konversationrc: %LOCALAPPDATA% on Windows,
// ~/.config elsewhere (or $XDG_CONFIG_HOME, Flatpak's, macOS's
// ~/Library/Preferences); empty if there is none
QString defaultFolder();
ClientConfig read(const QString &folder);

} // namespace KonversationConfig
