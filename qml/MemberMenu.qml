// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

// Right-click menu of a channel member. The ranks (+q +a +o +h +v) are those
// the server has; the channel's operators can give their own rank and those
// below it, half-operators those below theirs, and kick or ban.
AppMenu {
    id: menu

    property Buffer buffer: null
    property string nick: ""
    // What is known about them (UserListModel.member)
    property var member: ({})
    // The server's ranks, highest first: { mode, symbol, description }
    property var ranks: []
    // Our own modes in the channel, e.g. "+o", and our highest rank: its
    // index in `ranks`, -1 for none
    property string ownModes: ""
    property int ownRank: -1
    // The ignore masks that match them
    property var ignoredBy: []
    property bool isFriend: false

    readonly property IrcSession session: buffer ? buffer.session : null
    readonly property bool online: session !== null && session.connected && buffer.active
    readonly property bool isSelf: session !== null && nick.toLowerCase() === session.nick.toLowerCase()
    readonly property bool moderator: /[qaoh]/.test(ownModes)

    signal queryRequested(string nick)

    // Opens at x, y in the menu's parent; from the keyboard, on its first
    // item
    function show(target, who, x, y, fromKeyboard) {
        buffer = target
        nick = who
        member = target.users.member(who)
        ranks = target.session.modeOptions().filter(o => o.param === "nick")
        ownModes = target.users.member(target.session.nick).modes || ""
        ownRank = ranks.findIndex(r => ownModes.indexOf(r.mode) >= 0)
        ignoredBy = target.session.ignoresOf(who)
        isFriend = Client.isFriend(who)
        popup(x, y)
        if (fromKeyboard)
            selectFirst()
    }

    function has(mode) { return (member.modes || "").indexOf(mode) >= 0 }
    function canGive(mode) {
        const index = ranks.findIndex(r => r.mode === mode)
        if (!moderator || index < 0 || ownRank < 0)
            return false
        return ranks[ownRank].mode === "h" ? index > ownRank : index >= ownRank
    }
    function run(command) { Client.runCommand(buffer, command) }
    function toggle(mode) { run("/mode " + buffer.name + " " + (has(mode) ? "-" : "+") + mode + " " + nick) }
    // Their host when it is known: a new nick does not get around it
    function banMask() { return member.host ? "*!*@" + member.host : nick + "!*@*" }

    AppMenuItem {
        enabled: false
        text: menu.member.ident && menu.member.host
              ? menu.nick + "  ·  " + menu.member.ident + "@" + menu.member.host : menu.nick
    }
    AppMenuItem {
        visible: !menu.isSelf
        text: qsTr("Private conversation")
        onTriggered: menu.queryRequested(menu.nick)
    }
    AppMenuItem {
        enabled: menu.session !== null && menu.session.connected
        text: qsTr("Who is it?")
        onTriggered: menu.run("/whois " + menu.nick)
    }
    AppMenuItem {
        visible: !menu.isSelf
        enabled: menu.session !== null && menu.session.connected
        text: qsTr("Send a file…")
        onTriggered: menu.run("/dcc send " + menu.nick)
    }
    AppMenuItem {
        visible: !menu.isSelf
        enabled: menu.session !== null && menu.session.connected
        text: qsTr("Chat directly (DCC)")
        onTriggered: menu.run("/dcc chat " + menu.nick)
    }
    AppMenuItem {
        visible: !menu.isSelf
        text: menu.ignoredBy.length > 0 ? qsTr("Stop ignoring") : qsTr("Ignore")
        onTriggered: {
            if (menu.ignoredBy.length > 0)
                menu.ignoredBy.forEach(mask => menu.run("/unignore " + mask))
            else
                menu.run("/ignore " + menu.banMask())
        }
    }
    AppMenuItem {
        visible: !menu.isSelf
        text: menu.isFriend ? qsTr("Remove from friends") : qsTr("Add to friends")
        onTriggered: menu.run((menu.isFriend ? "/unnotify " : "/notify ") + menu.nick)
    }

    AppMenuSeparator { visible: menu.moderator }

    AppMenuItem {
        visible: menu.canGive("q")
        enabled: menu.online
        text: menu.has("q") ? qsTr("Remove owner (-q)") : qsTr("Make owner (+q)")
        onTriggered: menu.toggle("q")
    }
    AppMenuItem {
        visible: menu.canGive("a")
        enabled: menu.online
        text: menu.has("a") ? qsTr("Remove admin (-a)") : qsTr("Make admin (+a)")
        onTriggered: menu.toggle("a")
    }
    AppMenuItem {
        visible: menu.canGive("o")
        enabled: menu.online
        text: menu.has("o") ? qsTr("Remove operator (-o)") : qsTr("Make operator (+o)")
        onTriggered: menu.toggle("o")
    }
    AppMenuItem {
        visible: menu.canGive("h")
        enabled: menu.online
        text: menu.has("h") ? qsTr("Remove half-operator (-h)") : qsTr("Make half-operator (+h)")
        onTriggered: menu.toggle("h")
    }
    AppMenuItem {
        visible: menu.canGive("v")
        enabled: menu.online
        text: menu.has("v") ? qsTr("Remove voice (-v)") : qsTr("Give voice (+v)")
        onTriggered: menu.toggle("v")
    }

    AppMenuSeparator { visible: menu.moderator && !menu.isSelf }

    AppMenuItem {
        visible: menu.moderator && !menu.isSelf
        enabled: menu.online
        danger: true
        text: qsTr("Kick")
        onTriggered: menu.run("/kick " + menu.nick)
    }
    AppMenuItem {
        visible: menu.moderator && !menu.isSelf
        enabled: menu.online
        danger: true
        text: qsTr("Ban %1").arg(menu.banMask())
        onTriggered: menu.run("/mode " + menu.buffer.name + " +b " + menu.banMask())
    }
    AppMenuItem {
        visible: menu.moderator && !menu.isSelf
        enabled: menu.online
        danger: true
        text: qsTr("Kick and ban")
        onTriggered: {
            menu.run("/mode " + menu.buffer.name + " +b " + menu.banMask())
            menu.run("/kick " + menu.nick)
        }
    }
}
