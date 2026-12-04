// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

ApplicationWindow {
    id: window

    width: 1200
    height: 760
    minimumWidth: 760
    minimumHeight: 440
    visible: true
    color: Theme.bg
    title: Client.currentBuffer ? Client.currentBuffer.name + " — adIRC" : "adIRC"

    font.pixelSize: Theme.fontSize

    palette {
        window: Theme.bg
        windowText: Theme.text
        base: Theme.surface
        alternateBase: Theme.panel
        text: Theme.text
        button: Theme.surface
        buttonText: Theme.text
        highlight: Theme.accent
        highlightedText: Theme.accentText
        placeholderText: Theme.textMuted
        mid: Theme.border
        light: Theme.hover
        dark: Theme.sidebar
        toolTipBase: Theme.surface
        toolTipText: Theme.text
    }

    readonly property bool showNickList: Client.currentBuffer !== null
                                         && Client.currentBuffer.type === Buffer.Channel

    Shortcut { sequence: "Ctrl+K"; onActivated: switcher.open() }
    Shortcut { sequences: ["Alt+Down", "Ctrl+Tab"]; onActivated: Client.selectRelative(1) }
    Shortcut { sequences: ["Alt+Up", "Ctrl+Shift+Tab"]; onActivated: Client.selectRelative(-1) }
    Shortcut { sequence: "Alt+A"; onActivated: Client.selectNextUnread() }
    Shortcut { sequence: "Ctrl+N"; onActivated: connectDialog.open() }
    Shortcut {
        sequence: "Ctrl+W"
        onActivated: if (Client.currentBuffer && Client.currentBuffer.type !== Buffer.Server)
                         Client.closeBuffer(Client.currentBuffer)
    }

    SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal

        handle: Item {
            implicitWidth: 5
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 1
                height: parent.height
                color: Theme.border
            }
        }

        Sidebar {
            SplitView.preferredWidth: 240
            SplitView.minimumWidth: 170
            SplitView.maximumWidth: 420
            onAddServerRequested: connectDialog.open()
        }

        ColumnLayout {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 320
            spacing: 0

            TopicBar {
                Layout.fillWidth: true
                buffer: Client.currentBuffer
                onToggleNickList: nickList.collapsed = !nickList.collapsed
            }

            MessageView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                buffer: Client.currentBuffer
                onAddServerRequested: connectDialog.open()
            }

            InputBar {
                id: inputBar
                Layout.fillWidth: true
                buffer: Client.currentBuffer
            }
        }

        NickList {
            id: nickList
            property bool collapsed: false
            visible: window.showNickList && !collapsed
            SplitView.preferredWidth: 200
            SplitView.minimumWidth: 130
            SplitView.maximumWidth: 360
            buffer: Client.currentBuffer
            onQueryRequested: nick => Client.openQuery(nick)
        }
    }

    ConnectDialog { id: connectDialog }
    QuickSwitcher { id: switcher }

    Connections {
        target: Client
        function onCurrentBufferChanged() { inputBar.focusInput() }
    }

    Component.onCompleted: {
        if (Client.sessionCount === 0)
            connectDialog.open()
        else
            inputBar.focusInput()
    }
}
