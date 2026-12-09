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
    // The connection to a bouncer (soju), which has networks and no channels;
    // one of those networks, set on the bouncer
    readonly property bool isBouncer: session !== null && session.bouncer
    readonly property bool isNetwork: session !== null && session.bouncerNetwork.length > 0
    // What the Preferences give the conversation (Buffer::effectiveLevel),
    // and what it notifies in effect
    readonly property int defaultLevel: isQuery && Client.notifier.privateMessages ? Buffer.NotifyAll
                                      : Client.notifier.mentions ? Buffer.NotifyMentions : Buffer.NotifyNothing
    readonly property int notifyLevel: buffer && buffer.notifyLevel !== Buffer.NotifyDefault ? buffer.notifyLevel
                                                                                             : defaultLevel

    signal editServerRequested(IrcSession session)
    signal removeServerRequested(IrcSession session)
    // A network of a bouncer: `session` the bouncer when added, the
    // network otherwise
    signal addNetworkRequested(IrcSession bouncer)
    signal editNetworkRequested(IrcSession network)
    signal removeNetworkRequested(IrcSession network)
    signal joinRequested(Buffer buffer)
    signal searchRequested(Buffer buffer)
    signal channelListRequested(IrcSession session)
    signal accountRequested(IrcSession session)
    signal detachRequested(Buffer buffer)
    signal channelSettingsRequested(Buffer buffer)
    signal exportRequested(Buffer buffer)

    // Under the mouse, or under the row `at` (from the keyboard)
    function show(target, at) {
        buffer = target
        // A server has no notifications of its own: each of its conversations has
        for (let i = 0; i < count; ++i) {
            const item = itemAt(i)
            if (item && item.subMenu === notifyMenu)
                item.visible = isChannel || isQuery
        }
        if (at) {
            const p = at.mapToItem(parent, 0, at.height)
            popup(p.x, p.y)
            selectFirst()
        } else {
            popup()
        }
    }

    // A level of notifications for `target`, checked when it is the one in effect
    component NotifyChoice: AppAction {
        required property int level
        property int current
        property int byDefault
        property Buffer target

        checkable: true
        checked: current === level
        hint: level === byDefault ? qsTr("default") : ""
        onTriggered: {
            Client.setNotifyLevel(target, level)
            checked = Qt.binding(() => current === level)
        }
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
        visible: menu.isServer && !menu.isBouncer
        enabled: menu.online
        text: qsTr("Join a channel…")
        onTriggered: menu.joinRequested(menu.buffer)
    }
    AppMenuItem {
        visible: menu.isServer && !menu.isBouncer
        text: qsTr("Channel list…")
        onTriggered: menu.channelListRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && !menu.isBouncer && !menu.isNetwork
        enabled: menu.online
        text: qsTr("Create an account…")
        onTriggered: menu.accountRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && menu.isBouncer
        text: qsTr("Add a network…")
        onTriggered: menu.addNetworkRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && !menu.isNetwork
        text: qsTr("Edit server…")
        onTriggered: menu.editServerRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && menu.isNetwork
        enabled: menu.isNetwork && Client.bouncerOf(menu.session) !== null && Client.bouncerOf(menu.session).bouncer
        text: qsTr("Edit the network…")
        onTriggered: menu.editNetworkRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && menu.foldable
        text: menu.session && menu.session.collapsed ? qsTr("Expand") : qsTr("Collapse")
        onTriggered: menu.session.collapsed = !menu.session.collapsed
    }

    // A channel or a private conversation, in a window of its own
    AppMenuItem {
        visible: menu.buffer !== null && !menu.isServer
        text: qsTr("Open in a new window")
        onTriggered: menu.detachRequested(menu.buffer)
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

    // Channel and conversation: what alerts, and counts
    AppMenu {
        id: notifyMenu
        title: qsTr("Notifications")

        NotifyChoice {
            level: Buffer.NotifyAll
            current: menu.notifyLevel
            byDefault: menu.defaultLevel
            target: menu.buffer
            text: qsTr("All messages")
        }
        NotifyChoice {
            level: Buffer.NotifyMentions
            current: menu.notifyLevel
            byDefault: menu.defaultLevel
            target: menu.buffer
            text: qsTr("Mentions only")
        }
        NotifyChoice {
            level: Buffer.NotifyNothing
            current: menu.notifyLevel
            byDefault: menu.defaultLevel
            target: menu.buffer
            text: qsTr("Muted")
        }
    }

    AppMenuItem {
        text: qsTr("Search the logs…")
        onTriggered: menu.searchRequested(menu.buffer)
    }
    AppMenuItem {
        visible: (menu.isChannel || menu.isQuery) && Client.exporter.available
        text: qsTr("Export the conversation…")
        onTriggered: menu.exportRequested(menu.buffer)
    }
    AppMenuItem {
        text: qsTr("Clear the window")
        onTriggered: menu.buffer.messages.clear()
    }

    AppMenuSeparator {}

    AppMenuItem {
        visible: menu.isServer && !menu.isNetwork
        danger: true
        text: qsTr("Remove server…")
        onTriggered: menu.removeServerRequested(menu.session)
    }
    AppMenuItem {
        visible: menu.isServer && menu.isNetwork
        enabled: menu.isNetwork && Client.bouncerOf(menu.session) !== null && Client.bouncerOf(menu.session).bouncer
        danger: true
        text: qsTr("Remove the network…")
        onTriggered: menu.removeNetworkRequested(menu.session)
    }
    AppMenuItem {
        visible: !menu.isServer
        text: qsTr("Close")
        hint: "Ctrl+W"
        onTriggered: Client.closeBuffer(menu.buffer)
    }
}
