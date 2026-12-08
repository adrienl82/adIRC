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
    property bool transfersShown: false
    property bool mentionsShown: false
    property bool linksShown: false
    signal toggleNickList()
    signal searchRequested()
    signal transfersRequested()
    signal mentionsRequested()
    signal linksRequested()
    // A click on the name or the topic of a channel
    signal channelSettingsRequested()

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

            HoverHandler {
                enabled: root.isChannel
                cursorShape: Qt.PointingHandCursor
            }
            TapHandler {
                enabled: root.isChannel
                onTapped: root.channelSettingsRequested()
            }
        }

        // Muted (Buffer::NotifyNothing)
        Label {
            objectName: "mutedMark"
            visible: root.buffer !== null && root.buffer.notifyLevel === Buffer.NotifyNothing
            text: "🔕"
            font.pixelSize: 13
            opacity: 0.7

            HoverHandler { id: mutedHover }
            ToolTip.visible: mutedHover.hovered
            ToolTip.text: qsTr("Muted: nothing here notifies, nor counts as unread.\n"
                               + "Right-click the conversation, then Notifications, to change it.")
            ToolTip.delay: 300
            Accessible.name: qsTranslate("Theme", "muted")
            Accessible.description: ToolTip.text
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

            HoverHandler {
                id: topicHover
                cursorShape: root.isChannel ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            TapHandler {
                enabled: root.isChannel
                onTapped: root.channelSettingsRequested()
            }
            ToolTip.visible: topicHover.hovered && (truncated || root.isChannel)
            ToolTip.text: root.isChannel ? (truncated ? text + "\n\n" : "")
                                           + qsTr("Click for the settings of the channel: topic, modes, bans")
                                         : text
            ToolTip.delay: 400
        }

        // The transfers, once there are some: how many go on, in the color
        // of mentions while offers wait for an answer
        ToolButton {
            visible: Client.dcc.count > 0
            implicitWidth: Client.dcc.activeCount > 0 ? 54 : 36
            implicitHeight: 30
            onClicked: root.transfersRequested()
            Accessible.name: ToolTip.text
            Accessible.checkable: true
            Accessible.checked: root.transfersShown
            ToolTip.visible: hovered
            ToolTip.text: Client.dcc.offerCount > 1 ? qsTr("Transfers: %1 offers to answer (Ctrl+T)").arg(Client.dcc.offerCount)
                        : Client.dcc.offerCount === 1 ? qsTr("Transfers: an offer to answer (Ctrl+T)")
                        : qsTr("Transfers (Ctrl+T)")
            contentItem: Label {
                text: "⇅" + (Client.dcc.activeCount > 0 ? " " + Client.dcc.activeCount : "")
                color: Client.dcc.offerCount > 0 ? Theme.mention : Theme.textSecondary
                font.weight: Client.dcc.offerCount > 0 ? Font.DemiBold : Font.Normal
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: root.transfersShown ? Theme.selection : parent.hovered ? Theme.hover : "transparent"
            }
        }

        // The mentions and private messages: those unread, in the color of
        // mentions
        ToolButton {
            visible: root.buffer !== null
            implicitWidth: Client.mentionCount > 0 ? 54 : 36
            implicitHeight: 30
            onClicked: root.mentionsRequested()
            Accessible.name: ToolTip.text
            Accessible.checkable: true
            Accessible.checked: root.mentionsShown
            ToolTip.visible: hovered
            ToolTip.text: Client.mentionCount > 0
                          ? qsTr("Mentions and private messages: %1 unread (%2)")
                            .arg(Client.mentionCount).arg(Theme.shortcutText("Ctrl+Shift+M"))
                          : qsTr("Mentions and private messages (%1)").arg(Theme.shortcutText("Ctrl+Shift+M"))
            contentItem: Label {
                text: "@" + (Client.mentionCount > 0 ? " " + Client.mentionCount : "")
                color: Client.mentionCount > 0 ? Theme.mention : Theme.textSecondary
                font.weight: Client.mentionCount > 0 ? Font.DemiBold : Font.Normal
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: root.mentionsShown ? Theme.selection : parent.hovered ? Theme.hover : "transparent"
            }
        }

        // The links posted in the conversation
        ToolButton {
            objectName: "linksButton"
            visible: root.buffer !== null
            implicitWidth: 36
            implicitHeight: 30
            onClicked: root.linksRequested()
            Accessible.name: ToolTip.text
            Accessible.checkable: true
            Accessible.checked: root.linksShown
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Links posted here (%1)").arg(Theme.shortcutText("Ctrl+Shift+L"))
            contentItem: Label {
                text: "🔗"
                color: Theme.textSecondary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 8
                color: root.linksShown ? Theme.selection : parent.hovered ? Theme.hover : "transparent"
            }
        }

        ToolButton {
            visible: root.buffer !== null
            implicitWidth: 36
            implicitHeight: 30
            onClicked: root.searchRequested()
            Accessible.name: ToolTip.text
            Accessible.checkable: true
            Accessible.checked: root.searchShown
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
            Accessible.name: ToolTip.text
            Accessible.description: root.isChannel && root.buffer.active
                                    ? root.buffer.users.count + " " + qsTranslate("ChannelListDialog", "users") : ""
            Accessible.checkable: true
            Accessible.checked: root.nickListShown
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Show or hide the members")
            contentItem: Label {
                // No count out of the channel: its members are not known
                text: !root.isChannel ? "" : root.buffer.active ? "👥 " + root.buffer.users.count : "👥"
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
