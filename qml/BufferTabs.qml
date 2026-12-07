// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The buffers as a row of tabs at the bottom of the window
Rectangle {
    id: root

    signal contextMenuRequested(Buffer buffer)

    implicitHeight: 40
    color: Theme.sidebar

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.border
    }

    ListView {
        id: tabs

        readonly property int currentRow: {
            count // also after the list changes
            return Client.buffers.indexOf(Client.currentBuffer)
        }

        anchors.fill: parent
        anchors.topMargin: 5
        anchors.bottomMargin: 5
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        orientation: ListView.Horizontal
        spacing: 3
        clip: true
        interactive: false
        model: Client.buffers

        onCurrentRowChanged: if (currentRow >= 0) positionViewAtIndex(currentRow, ListView.Contain)

        // The mouse wheel scrolls the tabs
        WheelHandler {
            onWheel: event => {
                const delta = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x
                const end = Math.max(tabs.originX, tabs.originX + tabs.contentWidth - tabs.width)
                tabs.contentX = Math.max(tabs.originX, Math.min(tabs.contentX - delta, end))
            }
        }

        delegate: ItemDelegate {
            id: tab

            required property var buffer
            required property int index
            required property string name
            required property int type
            required property int unread
            required property bool mention
            required property bool active
            // Notifies nothing, counts nothing as unread
            required property bool muted

            readonly property bool isServer: type === Buffer.Server
            readonly property bool isCurrent: Client.currentBuffer === buffer
            readonly property IrcSession session: buffer ? buffer.session : null
            // Room between the tabs of two servers: less after a bouncer,
            // for its networks
            readonly property int gap: isServer && index > 0
                                       ? (session && session.bouncerNetwork.length > 0 ? 4 : 10) : 0
            // Connected, but the bouncer is not on the network
            readonly property string bouncerNote: isServer && session && session.bouncerNetwork.length > 0
                                                  ? Theme.bouncerNote(session) : ""

            height: ListView.view.height
            width: Math.min(implicitWidth, 250 + gap)
            leftInset: gap
            leftPadding: gap + 10
            rightPadding: isServer ? 10 : 4
            topPadding: 0
            bottomPadding: 0

            onClicked: Client.currentBuffer = buffer

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: root.contextMenuRequested(tab.buffer)
            }
            TapHandler {
                acceptedButtons: Qt.MiddleButton
                onTapped: if (!tab.isServer) Client.closeBuffer(tab.buffer)
            }

            ToolTip.visible: hovered && (label.truncated || bouncerNote.length > 0)
            ToolTip.text: bouncerNote.length > 0 ? name + "\n" + bouncerNote : name
            ToolTip.delay: 600

            background: Rectangle {
                radius: 6
                color: tab.isCurrent ? Theme.selection
                     : tab.isServer ? (tab.hovered ? Theme.serverRowHover : Theme.serverRow)
                     : tab.hovered ? Theme.hover : "transparent"

                Rectangle {
                    visible: tab.isCurrent
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width - 14
                    height: 2
                    radius: 1
                    color: Theme.accent
                }
            }

            contentItem: RowLayout {
                spacing: 6

                Rectangle {
                    visible: tab.isServer
                    Layout.preferredWidth: 7
                    Layout.preferredHeight: 7
                    radius: 3.5
                    color: Theme.serverDot(tab.session, tab.active)
                }

                Label {
                    id: label
                    Layout.fillWidth: true
                    Layout.maximumWidth: 180
                    text: tab.name
                    elide: Text.ElideRight
                    font.weight: tab.isServer || tab.unread > 0 ? Font.DemiBold : Font.Normal
                    color: tab.mention ? Theme.mention
                         : (!tab.active && !tab.isServer) || (tab.muted && !tab.isCurrent) ? Theme.textMuted
                         : (tab.isCurrent || tab.isServer || tab.unread > 0) ? Theme.text
                         : Theme.textSecondary
                }

                Label {
                    visible: tab.muted
                    text: "🔕"
                    font.pixelSize: 10
                    opacity: 0.6
                }

                Rectangle {
                    visible: tab.unread > 0 && !tab.isCurrent
                    Layout.preferredHeight: 16
                    Layout.preferredWidth: Math.max(16, badgeLabel.implicitWidth + 8)
                    radius: 8
                    color: tab.mention ? Theme.mention : Theme.badge

                    Label {
                        id: badgeLabel
                        anchors.centerIn: parent
                        text: tab.unread > 99 ? "99+" : tab.unread
                        font.pixelSize: 10
                        font.weight: Font.Bold
                        color: tab.mention ? "#1a1408" : Theme.text
                    }
                }

                // The room for the close button is kept: tabs do not move on hover
                Item {
                    visible: !tab.isServer
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18

                    ToolButton {
                        id: closeButton
                        anchors.fill: parent
                        visible: tab.hovered || tab.isCurrent
                        padding: 0
                        onClicked: Client.closeBuffer(tab.buffer)
                        contentItem: Label {
                            text: "×"
                            font.pixelSize: 14
                            color: closeButton.hovered ? Theme.text : Theme.textMuted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: 4
                            color: closeButton.hovered ? Theme.border : "transparent"
                        }
                    }
                }
            }
        }
    }
}
