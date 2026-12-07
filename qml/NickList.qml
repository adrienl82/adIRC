// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Rectangle {
    id: root

    property Buffer buffer
    signal queryRequested(string nick)

    // "Operator, Voice (+ov)"
    function ranksText(modes) {
        if (!modes || !buffer)
            return ""
        const options = buffer.session.modeOptions()
        const names = []
        for (const mode of modes.substring(1)) {
            const option = options.find(o => o.param === "nick" && o.mode === mode)
            names.push(option ? option.description : mode)
        }
        return names.join(", ") + " (" + modes + ")"
    }

    // Who they are, as far as the server told
    function describe(row) {
        const lines = []
        const ranks = ranksText(row.modes)
        lines.push(ranks.length > 0 ? row.nick + " — " + ranks : row.nick)
        if (row.ident && row.host)
            lines.push(row.ident + "@" + row.host)
        if (row.realName)
            lines.push(row.realName)
        if (row.account)
            lines.push(qsTr("Identified as %1").arg(row.account))
        if (row.away)
            lines.push(row.awayMessage ? qsTr("Away: %1").arg(row.awayMessage) : qsTr("Away"))
        lines.push(qsTr("Double-click: private conversation · Right-click: more"))
        return lines.join("\n")
    }

    // Out of the channel: its members are not known
    readonly property bool inChannel: !!buffer && buffer.active
    readonly property bool connected: !!buffer && !!buffer.session && buffer.session.connected

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.topMargin: 18
            Layout.bottomMargin: 8
            text: root.inChannel ? qsTr("MEMBERS — %1").arg(root.buffer.users.count) : qsTr("MEMBERS")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }

        // Not in the channel: why, and a way in
        ColumnLayout {
            objectName: "notInChannel"
            visible: !!root.buffer && !root.inChannel
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.topMargin: 4
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: root.connected ? qsTr("Not in the channel") : qsTr("Not connected")
                color: Theme.textSecondary
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            Label {
                objectName: "joinError"
                visible: root.connected && text.length > 0
                Layout.fillWidth: true
                text: root.buffer ? root.buffer.joinError : ""
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.Wrap
            }
            AppButton {
                objectName: "joinButton"
                visible: root.connected
                compact: true
                text: qsTr("Join")
                onClicked: Client.runCommand(root.buffer, "/join " + root.buffer.name)
            }
        }
        Item {
            visible: !root.inChannel
            Layout.fillHeight: true
        }

        ListView {
            visible: root.inChannel
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: root.buffer ? root.buffer.users : null
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: ItemDelegate {
                id: row

                required property string nick
                required property string prefix
                required property string nickColor
                required property string modes
                required property string ident
                required property string host
                required property string account
                required property string realName
                required property bool away
                required property string awayMessage

                width: ListView.view.width
                height: 28
                leftPadding: 16
                rightPadding: 8

                // Written when hovered, shown once written (a tooltip keeps the
                // text it had when it was asked to show)
                ToolTip.visible: hovered && !memberMenu.visible && ToolTip.text.length > 0
                ToolTip.delay: 600
                ToolTip.text: hovered ? root.describe(row) : ""

                onDoubleClicked: root.queryRequested(nick)

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: eventPoint => {
                        const p = row.mapToItem(root, eventPoint.position)
                        memberMenu.show(root.buffer, row.nick, p.x, p.y)
                    }
                }

                background: Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    radius: 6
                    color: row.hovered || (memberMenu.visible && memberMenu.nick === row.nick)
                           ? Theme.hover : "transparent"
                }

                contentItem: RowLayout {
                    spacing: 4

                    Label {
                        Layout.preferredWidth: 12
                        text: row.prefix
                        color: Theme.prefixColor(row.prefix)
                        font.weight: Font.Bold
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.nick
                        color: AppSettings.nickColor(row.nickColor)
                        // Away: dimmed
                        opacity: row.away ? 0.5 : 1
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }

    MemberMenu {
        id: memberMenu
        onQueryRequested: nick => root.queryRequested(nick)
    }
}
