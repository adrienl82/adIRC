// SPDX-License-Identifier: GPL-3.0-or-later
#include "channelmodes.h"

ChannelModeKinds::Kind ChannelModeKinds::kindOf(QChar mode) const
{
    if (ranks.contains(mode))
        return Rank;
    if (lists.contains(mode))
        return List;
    if (values.contains(mode))
        return Value;
    if (valuesWhenSet.contains(mode))
        return ValueWhenSet;
    return Flag;
}

bool ChannelModeKinds::takesArgument(QChar mode, bool set) const
{
    switch (kindOf(mode)) {
    case Rank:
    case List:
    case Value:
        return true;
    case ValueWhenSet:
        return set;
    case Flag:
        break;
    }
    return false;
}

QList<ModeChange> parseModeChanges(const QStringList &args, const ChannelModeKinds &kinds)
{
    QList<ModeChange> changes;
    if (args.isEmpty())
        return changes;
    bool set = true;
    qsizetype next = 1;
    for (QChar c : args.at(0)) {
        if (c == u'+' || c == u'-') {
            set = c == u'+';
            continue;
        }
        ModeChange change{c, set, {}};
        if (kinds.takesArgument(c, set) && next < args.size())
            change.argument = args.at(next++);
        changes << change;
    }
    return changes;
}
