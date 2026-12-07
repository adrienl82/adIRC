// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// irssi's settings, as adIRC can take them over (ClientConfig), from its
// configuration file (~/.irssi/config): the servers by network (chatnet)
// with the nick, user name, real name, user mode and commands on connect
// (autosendcmd) of their network, else the global ones (settings, core);
// the channels to join; the notify list; the ignore list; the highlights.
//
// Never a password: irssi keeps them in plain text (the servers', SASL's,
// those of the commands on connect), only whether there is one is read.
// The commands that hold one, those that use irssi's expandos ($C, $0...;
// $N, the nick, becomes adIRC's $me) or only make sense in irssi
// (/window, /eval...), the commands of the channels, the channels with a
// key and the ignores adIRC cannot hold (for some channels only, for a
// text, for a while) are left out, and said to be.
namespace IrssiConfig {
// irssi's folder on this system (~/.irssi, with its file config); empty
// if there is none
QString defaultFolder();
// `folder`: irssi's folder, or the one that holds it (the home folder)
ClientConfig read(const QString &folder);
} // namespace IrssiConfig
