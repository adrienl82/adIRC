// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// mIRC's settings, as adIRC can take them over (ClientConfig): the nick,
// full name and email address of mirc.ini ([mirc]) with the server it last
// connected to (host=); the networks of its server list (servers.ini), with
// the favorite channels to join on connect (channels.ini, or mirc.ini's
// [chanfolder] before mIRC 7.69) and the commands of Perform (perform.ini);
// the notify list ([notify]) and the highlighted words ([highlight]).
//
// Never a password. mIRC keeps those of the servers encoded with their
// login method: only whether there is one is read. The Perform commands
// that hold one, those that use mIRC's identifiers or variables (but $me)
// and the favorites with a key are left out, and said to be.
namespace MircConfig {
// mIRC's folder on this system (with mirc.ini): its program folder, whose
// mirc.ini mIRC uses first, or %APPDATA%\mIRC; empty if there is none
QString defaultFolder();
ClientConfig read(const QString &folder);
} // namespace MircConfig
