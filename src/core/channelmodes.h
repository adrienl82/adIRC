// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// What the channel modes of a network take, as it tells them (ISUPPORT
// PREFIX and CHANMODES)
struct ChannelModeKinds
{
    enum Kind {
        Rank,         // PREFIX: a nick (+o alice)
        List,         // CHANMODES A: a mask (+b *!*@host); alone, the list is asked
        Value,        // CHANMODES B: a value, to set and to unset (+k key)
        ValueWhenSet, // CHANMODES C: a value to set only (+l 50)
        Flag,         // CHANMODES D, and those the network did not tell: none (+m)
    };

    QString ranks = QStringLiteral("ov");
    QString lists = QStringLiteral("beI");
    QString values = QStringLiteral("k");
    QString valuesWhenSet = QStringLiteral("l");
    QString flags = QStringLiteral("imnpst");

    // A rank first: a network may have the same letter in both
    Kind kindOf(QChar mode) const;
    // Whether it comes with an argument, set or unset
    bool takesArgument(QChar mode, bool set) const;
};

// A mode set or unset, with its argument
struct ModeChange
{
    QChar mode;
    bool set = true;
    QString argument;

    bool operator==(const ModeChange &other) const = default;
};

// The changes of a MODE ("+ov-k", "alice", "bob", "key"), or the modes of a
// channel (RPL_CHANNELMODEIS: "+ntl", "50"). A mode that takes an argument
// gets the next one, or none when they are missing.
QList<ModeChange> parseModeChanges(const QStringList &args, const ChannelModeKinds &kinds);
