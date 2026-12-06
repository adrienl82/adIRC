// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The friends, and the networks where they are online. adIRC follows them
// on every network (Client.friends, /notify) and tells when they come online.
Dialog {
    id: dialog

    // Client.friendList(): { nick, online, offline, session }
    property var friends: []
    // Why the nick typed was not added
    property string problem: ""

    function refresh() {
        friends = Client.friendList()
    }

    function add() {
        const nick = nickField.text.trim()
        if (nick.length === 0)
            return
        if (Client.isFriend(nick)) {
            problem = qsTr("%1 is already one of your friends.").arg(nick)
        } else if (!Client.addFriend(nick)) {
            problem = qsTr("%1 is not a nick: no spaces, commas, or * ? ! @, and no # at the start.").arg(nick)
        } else {
            problem = ""
            nickField.clear()
        }
    }

    // A private conversation with them, where they are online
    function talkTo(friend) {
        if (!friend.session)
            return
        Client.openQueryOn(friend.session, friend.nick)
        close()
    }

    function where(friend) {
        if (friend.online.length > 0)
            return qsTr("Online on %1").arg(friend.online.join(", "))
        if (friend.offline.length > 0)
            return qsTr("Offline")
        const sessions = Client.sessions
        for (let i = 0; i < sessions.length; ++i) {
            if (sessions[i].connected)
                return qsTr("Checking…")
        }
        return qsTr("Not connected")
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 40)
    height: Math.min(560, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    onAboutToShow: {
        refresh()
        problem = ""
    }
    onOpened: nickField.forceActiveFocus()

    Connections {
        target: Client
        enabled: dialog.visible
        function onFriendsChanged() { dialog.refresh() }
        function onFriendPresenceChanged() { dialog.refresh() }
        function onSessionsChanged() { dialog.refresh() }
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: ColumnLayout {
        spacing: 6

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: qsTr("Friends")
            color: Theme.text
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 14
            text: qsTr("adIRC follows them on every network you are connected to, and tells you when they come "
                       + "online (Preferences › Notifications).")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }
    }

    contentItem: ListView {
        id: list
        clip: true
        model: dialog.friends
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        delegate: ItemDelegate {
            id: row
            required property var modelData
            readonly property bool online: modelData.online.length > 0

            width: ListView.view.width
            height: 54
            leftPadding: 24
            rightPadding: 16
            onDoubleClicked: dialog.talkTo(modelData)

            background: Rectangle { color: row.hovered ? Theme.hover : "transparent" }

            contentItem: RowLayout {
                spacing: 12

                // Online: a full dot
                Rectangle {
                    Layout.preferredWidth: 10
                    Layout.preferredHeight: 10
                    radius: 5
                    color: row.online ? Theme.online : "transparent"
                    border.width: row.online ? 0 : 1.5
                    border.color: Theme.offline
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1

                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.nick
                        color: Theme.text
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: dialog.where(row.modelData)
                        color: row.online ? Theme.online : Theme.textMuted
                        font.pixelSize: Theme.smallFontSize
                        elide: Text.ElideRight
                    }
                }
                AppButton {
                    compact: true
                    visible: row.online
                    text: qsTr("Message")
                    onClicked: dialog.talkTo(row.modelData)
                }
                AppButton {
                    compact: true
                    text: qsTr("Remove")
                    onClicked: Client.removeFriend(row.modelData.nick)
                }
            }
        }

        Label {
            anchors.centerIn: parent
            width: parent.width - 48
            visible: list.count === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("No friends yet. Add their nicks below, or with /notify nick.")
            color: Theme.textMuted
        }
    }

    footer: Item {
        implicitHeight: footerColumn.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        ColumnLayout {
            id: footerColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 24
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            RowLayout {
                spacing: 10

                AppTextField {
                    id: nickField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Nick of a friend")
                    onAccepted: dialog.add()
                    onTextChanged: dialog.problem = ""
                }
                AppButton {
                    compact: true
                    primary: true
                    enabled: nickField.text.trim().length > 0
                    text: qsTr("Add")
                    onClicked: dialog.add()
                }
                AppButton {
                    compact: true
                    text: qsTr("Close")
                    onClicked: dialog.close()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: dialog.problem.length > 0
                text: dialog.problem
                color: Theme.error
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.Wrap
            }
        }
    }
}
