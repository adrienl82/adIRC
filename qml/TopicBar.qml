// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Rectangle {
    id: root

    property Buffer buffer
    property bool nickListShown: true
    property bool searchShown: false
    signal toggleNickList()
    signal searchRequested()

    readonly property bool isServer: buffer !== null && buffer.type === Buffer.Server
    readonly property bool isChannel: buffer !== null && buffer.type === Buffer.Channel

    implicitHeight: 54
    color: Theme.panel

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 12
        spacing: 14

        Label {
            text: root.buffer ? root.buffer.name : ""
            color: Theme.text
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }

        Rectangle {
            visible: subtitle.text.length > 0
            Layout.preferredWidth: 1
            Layout.preferredHeight: 20
            color: Theme.border
        }

        Label {
            id: subtitle
            Layout.fillWidth: true
            elide: Text.ElideRight
            color: Theme.textSecondary
            text: {
                if (!root.buffer)
                    return ""
                if (root.isServer)
                    return root.buffer.active ? qsTr("Connected as %1").arg(root.buffer.session.nick)
                                              : qsTr("Not connected")
                if (root.isChannel && !root.buffer.active)
                    return qsTr("Not in channel")
                return root.buffer.topicText
            }

            HoverHandler { id: topicHover }
            ToolTip.visible: topicHover.hovered && truncated
            ToolTip.text: text
            ToolTip.delay: 400
        }

        ToolButton {
            visible: root.buffer !== null
            implicitWidth: 36
            implicitHeight: 30
            onClicked: root.searchRequested()
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Search the logs (Ctrl+F)")
            contentItem: Label {
                text: "🔍"
                color: Theme.textSecondary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: root.searchShown ? Theme.selection : parent.hovered ? Theme.hover : "transparent"
            }
        }

        ToolButton {
            visible: root.isChannel
            implicitWidth: 64
            implicitHeight: 30
            onClicked: root.toggleNickList()
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Show or hide the members")
            contentItem: Label {
                text: root.isChannel ? "👥 " + root.buffer.users.count : ""
                color: Theme.textSecondary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: root.nickListShown ? Theme.selection : parent.hovered ? Theme.hover : "transparent"
            }
        }
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.border
    }
}
