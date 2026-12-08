// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// Servers and their channels, as a foldable tree
Rectangle {
    id: root

    signal addServerRequested()
    // The menu of a conversation: by its row `at` from the keyboard, under
    // the mouse otherwise
    signal contextMenuRequested(Buffer buffer, Item at)
    // Return or Escape in the list: back to the field
    signal inputRequested()

    // F6: the keyboard in the list, on the current conversation
    function focusList() {
        list.forceActiveFocus()
    }

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 10
            Layout.bottomMargin: 6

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
                Accessible.name: ToolTip.text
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
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            objectName: "bufferList"

            // The row of the current conversation, or of the folded server
            // it is in: the arrows go from there
            readonly property int currentRow: {
                count // also after the list changes
                const current = Client.currentBuffer
                if (!current)
                    return -1
                return Client.buffers.indexOf(current.type !== Buffer.Server && current.session.collapsed
                                              ? current.session.serverBuffer : current)
            }

            currentIndex: currentRow
            // The arrows change the conversation (below), and the view
            // follows it at once
            keyNavigationEnabled: false
            highlightMoveDuration: 0
            highlightResizeDuration: 0
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Conversations")

            // The conversation of the row shown next from `from`, going by
            // `delta` (those of folded servers are skipped): none past the
            // ends
            function step(from, delta) {
                for (let row = from + delta; row >= 0 && row < count; row += delta) {
                    const buffer = Client.buffers.bufferAt(row)
                    if (buffer.type === Buffer.Server || !buffer.session.collapsed) {
                        Client.currentBuffer = buffer
                        return
                    }
                }
            }

            Keys.onPressed: event => {
                const shown = currentRow >= 0 ? Client.buffers.bufferAt(currentRow) : null
                const server = shown !== null && shown.type === Buffer.Server
                switch (event.key) {
                case Qt.Key_Up:
                    step(currentRow, -1)
                    break
                case Qt.Key_Down:
                    step(currentRow, 1)
                    break
                case Qt.Key_Home:
                    step(-1, 1)
                    break
                case Qt.Key_End:
                    step(count, -1)
                    break
                // Left folds a server, or goes up to it; Right unfolds it
                case Qt.Key_Left:
                    if (server && !shown.session.collapsed)
                        shown.session.collapsed = true
                    else if (shown && !server)
                        Client.currentBuffer = shown.session.serverBuffer
                    break
                case Qt.Key_Right:
                    if (server && shown.session.collapsed)
                        shown.session.collapsed = false
                    break
                case Qt.Key_Return:
                case Qt.Key_Enter:
                case Qt.Key_Escape:
                    root.inputRequested()
                    break
                case Qt.Key_Menu:
                    if (!shown || !currentItem)
                        return
                    root.contextMenuRequested(shown, currentItem)
                    break
                case Qt.Key_F10:
                    if (!(event.modifiers & Qt.ShiftModifier) || !shown || !currentItem)
                        return
                    root.contextMenuRequested(shown, currentItem)
                    break
                default:
                    return
                }
                event.accepted = true
            }

            delegate: ItemDelegate {
                id: row

                required property var buffer
                required property int index
                required property string name
                required property int type
                required property int unread
                required property bool mention
                required property bool active
                // Notifies nothing, counts nothing as unread
                required property bool muted

                readonly property IrcSession session: buffer ? buffer.session : null
                readonly property bool isServer: type === Buffer.Server
                readonly property bool isCurrent: Client.currentBuffer === buffer
                readonly property bool folded: session !== null && session.collapsed
                // The current channel is hidden inside this folded server
                readonly property bool holdsCurrent: isServer && folded && !isCurrent
                                                     && Client.currentBuffer !== null
                                                     && Client.currentBuffer.session === session
                readonly property bool hiddenRow: !isServer && folded
                // A folded server shows the activity of its channels
                readonly property int shownUnread: isServer && folded ? session.unreadCount : unread
                readonly property bool shownMention: isServer && folded ? session.mention : mention
                // A network of a bouncer: under it, closer
                readonly property bool nested: session !== null && session.bouncerNetwork.length > 0
                readonly property int indent: nested ? 14 : 0
                readonly property int gap: isServer && index > 0 ? (nested ? 4 : 10) : 0
                // Connected, but the bouncer is not on the network
                readonly property string bouncerNote: isServer && nested ? Theme.bouncerNote(session) : ""

                width: ListView.view.width
                height: hiddenRow ? 0 : (isServer ? 34 : 29) + gap
                visible: !hiddenRow
                topInset: gap
                topPadding: gap
                bottomPadding: 0
                leftInset: 6 + indent
                rightInset: 6
                leftPadding: (isServer ? 10 : 36) + indent
                rightPadding: 10
                // The list has the keyboard, not its rows: a click leaves the
                // focus where it is
                focusPolicy: Qt.NoFocus
                Accessible.name: Theme.spokenBuffer(name, type, shownUnread, shownMention, muted, active, folded)
                Accessible.description: bouncerNote
                Accessible.focusable: true
                Accessible.selectable: true
                Accessible.selected: isCurrent

                onClicked: Client.currentBuffer = buffer
                onDoubleClicked: if (isServer) session.collapsed = !session.collapsed

                ToolTip.visible: hovered && bouncerNote.length > 0 && !rowButton.hovered
                ToolTip.text: bouncerNote
                ToolTip.delay: 600

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: root.contextMenuRequested(row.buffer, null)
                }
                TapHandler {
                    acceptedButtons: Qt.MiddleButton
                    onTapped: if (!row.isServer) Client.closeBuffer(row.buffer)
                }

                background: Rectangle {
                    radius: 6
                    color: row.isCurrent ? Theme.selection
                         : row.isServer ? (row.hovered ? Theme.serverRowHover : Theme.serverRow)
                         : row.hovered ? Theme.hover : "transparent"
                    // The list has the keyboard (F6)
                    border.width: row.ListView.isCurrentItem && list.activeFocus ? 1 : 0
                    border.color: Theme.accent

                    Rectangle {
                        visible: row.isCurrent || row.holdsCurrent
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: parent.height - 12
                        radius: 1.5
                        color: Theme.accent
                    }
                }

                contentItem: RowLayout {
                    spacing: 7

                    // Fold / unfold
                    Item {
                        visible: row.isServer
                        Layout.preferredWidth: 16
                        Layout.fillHeight: true

                        Label {
                            anchors.centerIn: parent
                            text: "▾"
                            rotation: row.folded ? -90 : 0
                            color: chevronArea.containsMouse ? Theme.text : Theme.textSecondary
                            font.pixelSize: 13
                            Behavior on rotation { NumberAnimation { duration: 120 } }
                        }
                        MouseArea {
                            id: chevronArea
                            anchors.fill: parent
                            anchors.margins: -4
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: row.session.collapsed = !row.session.collapsed
                        }
                    }

                    Rectangle {
                        visible: row.isServer
                        Layout.preferredWidth: 8
                        Layout.preferredHeight: 8
                        radius: 4
                        color: Theme.serverDot(row.session, row.active)
                    }

                    Label {
                        Layout.fillWidth: true
                        text: row.name
                        elide: Text.ElideRight
                        font.weight: row.isServer || row.unread > 0 ? Font.DemiBold : Font.Normal
                        color: row.shownMention ? Theme.mention
                             : (!row.active && !row.isServer) || (row.muted && !row.isCurrent) ? Theme.textMuted
                             : (row.isCurrent || row.isServer || row.unread > 0) ? Theme.text
                             : Theme.textSecondary
                    }

                    Label {
                        objectName: "mutedMark"
                        visible: row.muted && !rowButton.visible
                        text: "🔕"
                        font.pixelSize: 11
                        opacity: 0.6
                    }

                    Rectangle {
                        visible: row.shownUnread > 0 && !row.isCurrent && !rowButton.visible
                        Layout.preferredHeight: 18
                        Layout.preferredWidth: Math.max(18, badgeLabel.implicitWidth + 10)
                        radius: 9
                        color: row.shownMention ? Theme.mention : Theme.badge

                        Label {
                            id: badgeLabel
                            anchors.centerIn: parent
                            text: row.shownUnread > 99 ? "99+" : row.shownUnread
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: row.shownMention ? "#1a1408" : Theme.text
                        }
                    }

                    // Close a channel; the actions of a server
                    ToolButton {
                        id: rowButton
                        visible: row.hovered
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        padding: 0
                        ToolTip.visible: hovered
                        ToolTip.text: row.isServer ? qsTr("Server actions") : qsTr("Close")
                        Accessible.name: ToolTip.text
                        onClicked: row.isServer ? root.contextMenuRequested(row.buffer, null)
                                                : Client.closeBuffer(row.buffer)
                        contentItem: Label {
                            text: row.isServer ? "⋯" : "×"
                            font.pixelSize: 16
                            color: rowButton.hovered ? Theme.text : Theme.textMuted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: 4
                            color: rowButton.hovered ? Theme.border : "transparent"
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
