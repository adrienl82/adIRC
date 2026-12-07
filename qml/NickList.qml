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

    // The title of a section (members sorted in sections): the rank, by its
    // mode, or the members without one
    function rankTitle(rank) {
        switch (rank) {
        case "q": return qsTr("Owners")
        case "a": return qsTr("Admins")
        case "o": return qsTr("Operators")
        case "h": return qsTr("Half-operators")
        case "v": return qsTr("Voiced")
        case "-": return qsTr("Members")
        }
        // Another one: as the network names it
        const options = buffer ? buffer.session.modeOptions() : []
        const option = options.find(o => o.param === "nick" && o.mode === rank)
        return option ? option.description : "+" + rank
    }

    // Out of the channel: its members are not known
    readonly property bool inChannel: !!buffer && buffer.active
    readonly property bool connected: !!buffer && !!buffer.session && buffer.session.connected
    // In the order chosen (View › Sort the members, or the button above them)
    readonly property string order: AppSettings.view.memberSort

    MemberSortModel {
        id: sorted
        members: root.buffer ? root.buffer.users : null
        order: root.order
    }

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 14
            Layout.bottomMargin: 4
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: root.inChannel ? qsTr("MEMBERS — %1").arg(root.buffer.users.count) : qsTr("MEMBERS")
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
                elide: Text.ElideRight
            }

            // How they are sorted
            AbstractButton {
                id: sortButton
                objectName: "sortMembers"
                visible: root.inChannel
                Layout.preferredWidth: 28
                Layout.preferredHeight: 24
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                onClicked: sortMenu.visible ? sortMenu.close()
                                            : sortMenu.popup(sortButton, sortButton.width - sortMenu.width, sortButton.height + 4)

                ToolTip.visible: hovered && !sortMenu.visible
                ToolTip.delay: 600
                ToolTip.text: qsTr("Sort the members")
                Accessible.name: ToolTip.text

                // Three lines, shorter and shorter
                contentItem: Item {
                    Repeater {
                        model: 3
                        Rectangle {
                            required property int index
                            x: (sortButton.width - 12) / 2
                            y: (sortButton.height - 10) / 2 + index * 4
                            width: 12 - index * 4
                            height: 2
                            radius: 1
                            color: sortButton.hovered || sortMenu.visible ? Theme.text : Theme.textSecondary
                        }
                    }
                }
                background: Rectangle {
                    radius: 6
                    color: sortButton.hovered || sortMenu.visible ? Theme.hover : "transparent"
                }
            }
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
            id: list
            visible: root.inChannel
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 4
            clip: true
            model: sorted
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            // In sections: each rank under its title, with how many
            section.property: root.order === "sections" ? "rank" : ""
            section.criteria: ViewSection.FullString
            section.delegate: Label {
                objectName: "rankSection"
                required property string section
                width: list.width
                leftPadding: 16
                rightPadding: 8
                // Nearer its members than those above
                topPadding: 16
                bottomPadding: 0
                text: root.rankTitle(section) + " — " + (sorted.rankCounts[section] || 0)
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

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

    AppMenu {
        id: sortMenu
        objectName: "sortMenu"
        SettingAction {
            text: qsTr("By status")
            target: AppSettings.view
            setting: "memberSort"
            value: "status"
        }
        SettingAction {
            text: qsTr("By status, in sections")
            target: AppSettings.view
            setting: "memberSort"
            value: "sections"
        }
        SettingAction {
            text: qsTr("By name")
            target: AppSettings.view
            setting: "memberSort"
            value: "name"
        }
        SettingAction {
            text: qsTr("Present first")
            target: AppSettings.view
            setting: "memberSort"
            value: "present"
        }
    }
}
