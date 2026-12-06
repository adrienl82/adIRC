// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

// Two servers of a network lost their link: the people on the far side
// quit, each with the names of the two servers as reason
// ("irc.example.net hub.example.net", or "*.net *.split" where the network
// hides its servers), and come back when the link is made again.
struct Netsplit
{
    QString server1;
    QString server2;

    bool isValid() const { return !server1.isEmpty() && !server2.isEmpty(); }
    bool operator==(const Netsplit &other) const = default;

    // The netsplit a QUIT reason tells; invalid for any other reason. The
    // servers put "Quit: " before the reasons people give, so that none
    // can pass for one.
    static Netsplit fromQuitReason(const QString &reason);
};
