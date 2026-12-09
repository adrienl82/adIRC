// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringView>

// An irc:// or ircs:// link, read as the IRC URL draft has it
// (draft-butcher-irc-url-04): irc[s]://host[:port]/[target][,flags][?key=...]
// The target is a channel (its # written as %23, or as is), or a nick with
// ",isuser" (",isnick" too, as HexChat writes it); ",isnetwork" says the host
// is a network's name. ircs goes over TLS, on 6697 unless a port is given
// (the draft's 994 is not used by the networks). A password in the link is
// never taken.
struct IrcUrl
{
    QString host;
    int port = 0;
    bool tls = false;
    // The host names a network (",isnetwork", or a name without a dot)
    bool network = false;
    // Channel or nick, decoded; empty for the server alone
    QString target;
    bool user = false;
    // The channel's key (?key=)
    QString key;

    bool isValid() const { return !host.isEmpty(); }

    static bool isIrcUrl(QStringView text);
    static IrcUrl parse(const QString &text);

    // The channel to join: the target with the server's first channel type
    // when it has none of them (# by default)
    QString channel(QStringView chanTypes = u"#&") const;

    // How well a server answers the link: 3 its address, 2 the network's
    // name, 1 the same domain (irc.libera.chat for irc.eu.libera.chat), 0 not
    static int match(const QString &serverHost, const QString &networkName, const IrcUrl &url);
};
