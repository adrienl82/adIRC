// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

// Right-click menu of a server, a channel or a conversation
AppMenu {
    id: menu

    property Buffer buffer: null
    // The sidebar can fold servers, the tab bar cannot
    property bool foldable: true

    readonly property IrcSession session: buffer ? buffer.session : null
    readonly property bool isServer: buffer !== null && buffer.type === Buffer.Server
    readonly property bool isChannel: buffer !== null && buffer.type === Buffer.Channel
    readonly property bool isQuery: buffer !== null && buffer.type === Buffer.Query
    readonly property bool online: session !== null && session.connected

    signal editServerRequested(IrcSession session)
    signal removeServerRequested(IrcSession session)
    signal joinRequested(Buffer buffer)
    signal searchRequested(Buffer buffer)
    signal channelListRequested(IrcSession session)
    signal channelSettingsRequested(Buffer buffer)

    function show(target) {
        buffer = target
        popup()
    }

    // Server
    AppMenuItem {
        visible: menu.isServer
        text: menu.session && menu.session.state !== 0 ? qsTr("Disconnect") : qsTr("Connect")
        onTriggered: menu.session.state !== 0 ? Client.disconnectServer(menu.session)
                                              : Client.connectServer(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer
        text: qsTr("Reconnect")
        onTriggered: Client.reconnectServer(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer
        enabled: menu.online
        text: qsTr("Join a channel…")
        onTriggered: menu.joinRequested(menu.buffer)
    }
    AppMenuItem {
        visible: menu.isServer
        text: qsTr("Channel list…")
        onTriggered: menu.channelListRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer
        text: qsTr("Edit server…")
        onTriggered: menu.editServerRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && menu.foldable
        text: menu.session && menu.session.collapsed ? qsTr("Expand") : qsTr("Collapse")
        onTriggered: menu.session.collapsed = !menu.session.collapsed
    }

    // Channel
    AppMenuItem {
        visible: menu.isChannel
        enabled: menu.online
        text: menu.buffer && menu.buffer.active ? qsTr("Leave the channel") : qsTr("Join the channel")
        onTriggered: Client.runCommand(menu.buffer, menu.buffer.active ? "/part" : "/join " + menu.buffer.name)
    }
    AppMenuItem {
        visible: menu.isChannel
        text: qsTr("Channel settings…")
        onTriggered: menu.channelSettingsRequested(menu.buffer)
    }

    // Conversation
    AppMenuItem {
        visible: menu.isQuery
        enabled: menu.online
        text: qsTr("Who is it?")
        onTriggered: Client.runCommand(menu.buffer, "/whois")
    }
    AppMenuItem {
        visible: menu.isQuery
        enabled: menu.online
        text: qsTr("Send a file…")
        onTriggered: Client.runCommand(menu.buffer, "/dcc send")
    }
    AppMenuItem {
        visible: menu.isQuery && !menu.buffer.directChat
        enabled: menu.online
        text: qsTr("Chat directly (DCC)")
        onTriggered: Client.runCommand(menu.buffer, "/dcc chat")
    }

    AppMenuItem {
        text: qsTr("Search the logs…")
        onTriggered: menu.searchRequested(menu.buffer)
    }
    AppMenuItem {
        text: qsTr("Clear the window")
        onTriggered: menu.buffer.messages.clear()
    }

    AppMenuSeparator {}

    AppMenuItem {
        visible: menu.isServer
        danger: true
        text: qsTr("Remove server…")
        onTriggered: menu.removeServerRequested(menu.session)
    }
    AppMenuItem {
        visible: !menu.isServer
        text: qsTr("Close")
        hint: "Ctrl+W"
        onTriggered: Client.closeBuffer(menu.buffer)
    }
}
