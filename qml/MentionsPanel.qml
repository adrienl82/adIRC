// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The messages meant for the user, on every network: those that mention
// them, and the private messages. A click shows one in its conversation, or
// here among the lines around it when the conversation no longer has it.
Rectangle {
    id: root

    signal closeRequested()

    readonly property MentionList mentions: Client.mentions

    function focusList() {
        list.forceActiveFocus()
    }

    // The keys go on from the list (↑, ↓, Enter, Esc)
    function choose(row) {
        if (row < 0 || row >= mentions.results.count)
            return
        list.currentIndex = row
        list.forceActiveFocus()
        mentions.show(row)
    }

    color: Theme.sidebar

    // From the list, or from the panel while a mention is shown among its
    // lines
    Keys.onEscapePressed: {
        if (root.mentions.contextOpen) {
            root.mentions.closeContext()
            list.forceActiveFocus()
        } else {
            root.closeRequested()
        }
    }

    // The list hides: the keys still come here
    Connections {
        target: root.mentions
        function onContextChanged() {
            if (root.mentions.contextOpen && list.activeFocus)
                root.forceActiveFocus()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 12
            Layout.bottomMargin: 4

            Label {
                Layout.fillWidth: true
                text: qsTr("MENTIONS")
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }
            ToolButton {
                id: closeButton
                implicitWidth: 26
                implicitHeight: 26
                padding: 0
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close (Esc)")
                Accessible.name: ToolTip.text
                onClicked: root.closeRequested()
                contentItem: Label {
                    text: "×"
                    font.pixelSize: 18
                    color: closeButton.hovered ? Theme.text : Theme.textMuted
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 6
                    color: closeButton.hovered ? Theme.surface : "transparent"
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 8
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
            text: {
                if (root.mentions.loading)
                    return qsTr("Loading…")
                const what = root.mentions.results.count === 0
                             ? qsTr("No mentions yet: the messages that mention you and your private messages, "
                                    + "on every network, come here.")
                             : qsTr("The messages that mention you and your private messages, on every network. "
                                    + "Click one to see it in its conversation.")
                return root.mentions.logged ? what
                                            : what + " " + qsTr("Logs are disabled: only those received since "
                                                                + "adIRC started.")
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.mentions.contextOpen ? 1 : 0

            ListView {
                id: list
                clip: true
                model: root.mentions.results
                currentIndex: -1
                focus: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                Keys.onDownPressed: currentIndex = Math.min(currentIndex + 1, count - 1)
                Keys.onUpPressed: currentIndex = Math.max(currentIndex - 1, 0)
                Keys.onReturnPressed: root.choose(currentIndex)
                Keys.onEnterPressed: root.choose(currentIndex)

                delegate: LogHit {
                    selected: ListView.isCurrentItem
                    showNetwork: true
                    onClicked: root.choose(index)
                }
            }

            LogContext {
                lines: root.mentions.context
                row: root.mentions.contextRow
                title: root.mentions.contextTitle
                backText: qsTr("‹ Mentions")
                onBackRequested: {
                    root.mentions.closeContext()
                    list.forceActiveFocus()
                }
                onOpenRequested: root.mentions.openConversation(list.currentIndex)
            }
        }
    }
}
