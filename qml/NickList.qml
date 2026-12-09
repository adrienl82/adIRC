// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Rectangle {
    id: root

    property Buffer buffer
    signal queryRequested(string nick)
    // Escape in the list: back to the field
    signal inputRequested()

    // F6: the keyboard in the members, or on the way into the channel
    function focusList() {
        if (list.visible) {
            if (list.currentIndex < 0 && list.count > 0)
                list.currentIndex = 0
            list.forceActiveFocus()
        }
        else if (joinButton.visible)
            joinButton.forceActiveFocus()
    }

    // "Operator", "Voice"
    function rankNames(modes) {
        if (!modes || !buffer)
            return []
        const options = buffer.session.modeOptions()
        const names = []
        for (const mode of modes.substring(1)) {
            const option = options.find(o => o.param === "nick" && o.mode === mode)
            names.push(option ? option.description : mode)
        }
        return names
    }

    // "Operator, Voice (+ov)"
    function ranksText(modes) {
        const names = rankNames(modes)
        return names.length > 0 ? names.join(", ") + " (" + modes + ")" : ""
    }

    function awayText(row) {
        return row.awayMessage ? qsTr("Away: %1").arg(row.awayMessage) : qsTr("Away")
    }

    // What the server told of them besides: their address, name, account
    function details(row) {
        const lines = []
        if (row.ident && row.host)
            lines.push(row.ident + "@" + row.host)
        if (row.realName)
            lines.push(row.realName)
        if (row.account)
            lines.push(qsTr("Identified as %1").arg(row.account))
        return lines
    }

    // Who they are, as far as the server told
    function describe(row) {
        const ranks = ranksText(row.modes)
        const lines = [ranks.length > 0 ? row.nick + " — " + ranks : row.nick].concat(details(row))
        if (row.bot)
            lines.push(qsTr("A bot"))
        if (row.away)
            lines.push(awayText(row))
        lines.push(qsTr("Double-click: private conversation · Right-click: more"))
        return lines.join("\n")
    }

    // As a screen reader says them: their nick, ranks, absence
    function spoken(row) {
        const parts = [row.nick].concat(rankNames(row.modes))
        if (row.bot)
            parts.push(qsTr("bot"))
        if (row.away)
            parts.push(awayText(row))
        return parts.join(", ")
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
                id: joinButton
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
            objectName: "memberList"
            highlightMoveDuration: 0
            highlightResizeDuration: 0
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Members")

            // The menu of the member the arrows are on, by its row
            function openMenu() {
                if (!currentItem)
                    return
                const p = currentItem.mapToItem(root, 16, currentItem.height)
                memberMenu.show(root.buffer, currentItem.nick, p.x, p.y, true)
            }

            // Up and Down are the list's own
            Keys.onPressed: event => {
                const page = Math.max(1, Math.floor(height / 28) - 1)
                switch (event.key) {
                case Qt.Key_Home:
                    currentIndex = 0
                    break
                case Qt.Key_End:
                    currentIndex = count - 1
                    break
                case Qt.Key_PageUp:
                    currentIndex = Math.max(0, currentIndex - page)
                    break
                case Qt.Key_PageDown:
                    currentIndex = Math.min(count - 1, currentIndex + page)
                    break
                // A private conversation with them
                case Qt.Key_Return:
                case Qt.Key_Enter:
                    if (!currentItem)
                        return
                    root.queryRequested(currentItem.nick)
                    break
                case Qt.Key_Escape:
                    root.inputRequested()
                    break
                case Qt.Key_Menu:
                    openMenu()
                    break
                case Qt.Key_F10:
                    if (!(event.modifiers & Qt.ShiftModifier))
                        return
                    openMenu()
                    break
                default:
                    return
                }
                event.accepted = true
            }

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
                required property bool bot

                width: ListView.view.width
                height: 28
                leftPadding: 16
                rightPadding: 8
                // The list has the keyboard, not its rows
                focusPolicy: Qt.NoFocus
                Accessible.name: root.spoken(row)
                Accessible.description: root.details(row).join(", ")
                Accessible.focusable: true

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
                    // The list has the keyboard (F6)
                    border.width: row.ListView.isCurrentItem && list.activeFocus ? 1 : 0
                    border.color: Theme.accent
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
                    // A bot (IRCv3 bot mode)
                    Rectangle {
                        visible: row.bot
                        Layout.preferredWidth: memberBot.implicitWidth + 8
                        Layout.preferredHeight: memberBot.implicitHeight + 2
                        radius: 4
                        color: "transparent"
                        border.color: Theme.textMuted
                        Label {
                            id: memberBot
                            anchors.centerIn: parent
                            text: qsTr("bot")
                            color: Theme.textMuted
                            font.pixelSize: Theme.smallFontSize - 1
                        }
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
