// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Rectangle {
    id: root

    signal addServerRequested()

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 12
            Layout.bottomMargin: 8

            Label {
                text: "adIRC"
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }

            ToolButton {
                text: "+"
                font.pixelSize: 18
                implicitWidth: 32
                implicitHeight: 32
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Add a server (Ctrl+N)")
                onClicked: root.addServerRequested()
                contentItem: Label {
                    text: parent.text
                    font: parent.font
                    color: Theme.textSecondary
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 8
                    color: parent.hovered ? Theme.hover : "transparent"
                }
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Client.buffers
            spacing: 1
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: ItemDelegate {
                id: row

                required property var buffer
                required property string name
                required property int type
                required property int unread
                required property bool mention
                required property bool active

                readonly property bool isServer: type === Buffer.Server
                readonly property bool isCurrent: Client.currentBuffer === buffer

                width: ListView.view.width
                height: isServer ? 36 : 30
                leftPadding: isServer ? 16 : 28
                rightPadding: 12
                topInset: isServer ? 4 : 0

                onClicked: Client.currentBuffer = buffer

                background: Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    anchors.topMargin: row.topInset
                    radius: 6
                    color: row.isCurrent ? Theme.selection : row.hovered ? Theme.hover : "transparent"
                }

                contentItem: RowLayout {
                    spacing: 8

                    Rectangle {
                        visible: row.isServer
                        Layout.preferredWidth: 8
                        Layout.preferredHeight: 8
                        radius: 4
                        color: row.active ? Theme.online : Theme.offline
                    }

                    Label {
                        Layout.fillWidth: true
                        text: row.name
                        elide: Text.ElideRight
                        font.weight: row.isServer || row.unread > 0 ? Font.DemiBold : Font.Normal
                        font.pixelSize: row.isServer ? Theme.smallFontSize : Theme.fontSize
                        font.capitalization: row.isServer ? Font.AllUppercase : Font.MixedCase
                        font.letterSpacing: row.isServer ? 0.6 : 0
                        color: row.mention ? Theme.mention
                             : (!row.active && !row.isServer) ? Theme.textMuted
                             : (row.isCurrent || row.unread > 0) ? Theme.text
                             : Theme.textSecondary
                    }

                    Rectangle {
                        visible: row.unread > 0 && !row.isCurrent && !closeButton.visible
                        Layout.preferredHeight: 18
                        Layout.preferredWidth: Math.max(18, badgeLabel.implicitWidth + 10)
                        radius: 9
                        color: row.mention ? Theme.mention : Theme.badge

                        Label {
                            id: badgeLabel
                            anchors.centerIn: parent
                            text: row.unread > 99 ? "99+" : row.unread
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: row.mention ? "#1a1408" : Theme.text
                        }
                    }

                    ToolButton {
                        id: closeButton
                        visible: row.hovered
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        padding: 0
                        ToolTip.visible: hovered
                        ToolTip.text: row.isServer ? qsTr("Disconnect and remove server") : qsTr("Close")
                        onClicked: Client.closeBuffer(row.buffer)
                        contentItem: Label {
                            text: "×"
                            font.pixelSize: 16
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

        Label {
            Layout.fillWidth: true
            Layout.margins: 12
            text: qsTr("Ctrl+K to jump anywhere")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            horizontalAlignment: Text.AlignHCenter
        }
    }
}
