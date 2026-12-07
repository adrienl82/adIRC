// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// KVIrc's settings, as adIRC can take them over (ClientConfig), from the
// config folder of its local directory: the networks of its server
// database (serverdb.kvc) with their server, nick, user name, real name,
// channels to join and commands on connect and on login; those of the
// default identity (identities.kvc), which KVIrc runs on every network; the
// global nick, names and highlighted words (main.kvc); the notify list and
// the ignore list of the registered users (reguserdb.kvc).
//
// Never a password: KVIrc keeps them in plain text (the servers', SASL's,
// its NickServ rules), only whether there is one is read. The commands
// that hold one, those that use KVIrc's script ($function, %variable,
// blocks, modules) and the channels with a key are left out, and said to
// be.
namespace KvircConfig {
// KVIrc's local directory on this system: the one its pointer file names
// (kvirc4.ini in the user's folder on Windows, ~/.kvirc4.rc elsewhere), or
// the one its setup proposes (%APPDATA%\KVIrc4, ~/.config/KVIrc); empty if
// there is none
QString defaultFolder();
// `folder`: the local directory, or its config folder
ClientConfig read(const QString &folder);
} // namespace KvircConfig
