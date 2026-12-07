// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientconfig.h"

// WeeChat's settings, as adIRC can take them over (ClientConfig), from its
// configuration folder (~/.config/weechat, ~/.weechat before WeeChat 3.2):
// the servers of irc.conf, each option taken as WeeChat takes it (the
// server's own value, else [server_default]'s, else WeeChat's default):
// the address, TLS, the nick, user name and real name, the user mode, the
// commands on connect, the channels to join, the notify list; the ignore
// list of irc.conf; the highlights of weechat.conf and irc.conf.
//
// Never a password: WeeChat keeps them in irc.conf, or in sec.conf
// (${sec.data.name}), which is never read; only whether there is one is
// read. The commands that hold one, those that use WeeChat's expressions
// (${...}, $channel, $server; $nick, the nick, becomes adIRC's $me) or
// only make sense in WeeChat (/buffer, /set...), the channels with a key,
// the ignores of one server or channel and those that are regular
// expressions rather than masks are left out, and said to be.
namespace WeechatConfig {
// WeeChat's configuration folder on this system, where WeeChat looks for
// it ($WEECHAT_HOME, $XDG_CONFIG_HOME/weechat or ~/.config/weechat, else
// ~/.weechat); empty if there is none
QString defaultFolder();
// `folder`: WeeChat's configuration folder, or one that holds it (the home
// folder, ~/.config)
ClientConfig read(const QString &folder);
} // namespace WeechatConfig
