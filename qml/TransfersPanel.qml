// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The files offered, sent and received, and the direct chats (DCC): the
// offers to answer first, then what goes on and what is over, newest first
Rectangle {
    id: root

    signal closeRequested()

    readonly property DccManager dcc: Client.dcc

    // F6: the keyboard in the list (Tab goes to the buttons of the cards)
    function focusList() {
        list.forceActiveFocus()
    }

    function size(bytes) {
        return dcc.formatSize(bytes)
    }

    function duration(seconds) {
        seconds = Math.max(1, Math.round(seconds))
        if (seconds < 60)
            return qsTr("%1 s").arg(seconds)
        if (seconds < 3600)
            return qsTr("%1 min %2 s").arg(Math.floor(seconds / 60)).arg(seconds % 60)
        return qsTr("%1 h %2 min").arg(Math.floor(seconds / 3600)).arg(Math.floor(seconds % 3600 / 60))
    }

    // The last part of a path
    function baseName(path) {
        return path.split(/[\\/]/).pop()
    }

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 54
            Layout.leftMargin: 18
            Layout.rightMargin: 10
            spacing: 6

            Label {
                Layout.fillWidth: true
                text: qsTr("Transfers")
                color: Theme.text
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            AppButton {
                compact: true
                visible: root.dcc.finishedCount > 0
                text: qsTr("Clear")
                onClicked: root.dcc.clearFinished()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Remove the finished ones from the list")
                ToolTip.delay: 400
            }
            ToolButton {
                implicitWidth: 30
                implicitHeight: 30
                onClicked: root.closeRequested()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close (Ctrl+T)")
                ToolTip.delay: 400
                Accessible.name: ToolTip.text
                contentItem: Label {
                    text: "✕"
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

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }

        ListView {
            id: list

            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: count > 0
            clip: true
            model: root.dcc
            spacing: 8
            topMargin: 12
            bottomMargin: 12
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            // A card, inside a row of the list's width: the list places
            // its rows at x 0
            delegate: Item {
                id: entry

                required property DccTransfer transfer

                width: ListView.view.width
                height: card.implicitHeight

                Rectangle {
                    id: card

                    readonly property DccTransfer t: entry.transfer
                    readonly property bool file: !t.chat
                    readonly property bool known: t.size >= 0
                    readonly property real fraction: known && t.size > 0 ? Math.min(1, t.position / t.size)
                                                                         : t.state === DccTransfer.Done ? 1 : 0
                    readonly property string network: t.session ? t.session.name : ""
                    readonly property string savedAs: root.baseName(t.filePath)

                    x: 12
                    width: parent.width - 24
                    implicitHeight: body.implicitHeight + 24
                    radius: 10
                    color: t.state === DccTransfer.Offered ? Theme.mentionBg : Theme.panel
                    border.width: 1
                    border.color: t.state === DccTransfer.Offered ? Qt.darker(Theme.mention, 2.2) : Theme.border

                    RowLayout {
                        id: body

                        x: 12
                        y: 12
                        width: parent.width - 24
                        spacing: 12

                        // What it is: a file coming, a file going, a chat
                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: 30
                            Layout.preferredHeight: 30
                            radius: 8
                            color: Theme.surface

                            Label {
                                anchors.centerIn: parent
                                text: card.t.chat ? "⇄" : card.t.incoming ? "↓" : "↑"
                                Accessible.ignored: true
                                color: card.t.chat ? Theme.mention : card.t.incoming ? Theme.online : Theme.accent
                                font.pixelSize: 16
                                font.weight: Font.Bold
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: card.t.chat ? qsTr("Direct chat") : card.t.fileName
                                color: Theme.text
                                font.weight: Font.DemiBold
                                elide: Text.ElideMiddle

                                HoverHandler { id: titleHover }
                                ToolTip.visible: titleHover.hovered && card.t.filePath.length > 0
                                ToolTip.text: card.t.filePath
                                ToolTip.delay: 500
                            }

                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: {
                                    const parts = [card.t.incoming ? qsTr("from %1").arg(card.t.nick)
                                                                   : qsTr("to %1").arg(card.t.nick)]
                                    if (card.network.length > 0)
                                        parts.push(card.network)
                                    if (card.file)
                                        parts.push(card.known ? root.size(card.t.size) : qsTr("size unknown"))
                                    return parts.join("  ·  ")
                                }
                                color: Theme.textSecondary
                                font.pixelSize: Theme.smallFontSize
                                elide: Text.ElideRight
                            }

                            // How far it is
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.topMargin: 4
                                Layout.preferredHeight: 6
                                visible: card.file && (card.t.state === DccTransfer.Active
                                                       || (card.t.state >= DccTransfer.Failed && card.t.position > 0))
                                radius: 3
                                color: Theme.surface

                                Rectangle {
                                    width: Math.max(height, parent.width * card.fraction)
                                    height: parent.height
                                    radius: 3
                                    visible: card.fraction > 0
                                    color: card.t.state === DccTransfer.Active ? Theme.accent : Theme.offline
                                }
                            }

                            Label {
                                id: status

                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                font.pixelSize: Theme.smallFontSize
                                color: card.t.state === DccTransfer.Failed ? Theme.error
                                     : card.t.state === DccTransfer.Offered ? Theme.mention
                                     : Theme.textSecondary
                                text: {
                                    const t = card.t
                                    switch (t.state) {
                                    case DccTransfer.Offered:
                                        if (t.chat)
                                            return qsTr("%1 wants to chat with you directly, not through the server.").arg(t.nick)
                                        if (t.partialSize > 0)
                                            return qsTr("%1 of it is already here: it resumes from there.")
                                                .arg(root.size(t.partialSize))
                                        return qsTr("Waiting for your answer.")
                                    case DccTransfer.Waiting:
                                        return t.incoming ? qsTr("Waiting for %1…").arg(t.nick)
                                                          : qsTr("Waiting for %1 to accept…").arg(t.nick)
                                    case DccTransfer.Connecting:
                                        return qsTr("Connecting to %1…").arg(t.peer)
                                    case DccTransfer.Active: {
                                        if (t.chat)
                                            return qsTr("Connected to %1.").arg(t.peer)
                                        const speed = t.speed > 0 ? root.size(t.speed) + qsTr("/s") : ""
                                        if (!card.known)
                                            return [root.size(t.position), speed].filter(s => s.length > 0).join("  ·  ")
                                        const left = t.speed > 0 ? qsTr("%1 left").arg(root.duration((t.size - t.position) / t.speed)) : ""
                                        return [qsTr("%1 of %2").arg(root.size(t.position)).arg(root.size(t.size)), speed, left]
                                            .filter(s => s.length > 0).join("  ·  ")
                                    }
                                    case DccTransfer.Done:
                                        if (t.chat)
                                            return qsTr("Closed.")
                                        return (t.incoming ? qsTr("Received in %1") : qsTr("Sent in %1")).arg(root.duration(t.seconds))
                                               + (t.resumedFrom > 0 ? qsTr(", resumed from %1").arg(root.size(t.resumedFrom)) : "")
                                               + (t.incoming && card.savedAs !== t.fileName && card.savedAs.length > 0
                                                  ? qsTr(", saved as %1").arg(card.savedAs) : "")
                                               + "."
                                    case DccTransfer.Failed:
                                        return t.error
                                    case DccTransfer.Cancelled:
                                        if (t.error.length > 0)
                                            return t.error
                                        return t.incoming && !t.started ? qsTr("Declined.") : qsTr("Cancelled.")
                                    }
                                    return ""
                                }
                            }

                            Flow {
                                Layout.fillWidth: true
                                Layout.topMargin: 4
                                spacing: 6

                                AppButton {
                                    compact: true
                                    primary: true
                                    visible: card.t.state === DccTransfer.Offered
                                    text: card.t.partialSize > 0 ? qsTr("Resume") : qsTr("Accept")
                                    onClicked: root.dcc.accept(card.t, true)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.t.state === DccTransfer.Offered && card.t.partialSize > 0
                                    text: qsTr("Start over")
                                    onClicked: root.dcc.accept(card.t, false)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.t.state === DccTransfer.Offered
                                    text: qsTr("Decline")
                                    onClicked: root.dcc.decline(card.t)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.t.chat && (card.t.state === DccTransfer.Active || card.t.started)
                                    text: qsTr("Open")
                                    onClicked: root.dcc.openChat(card.t)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.t.state >= DccTransfer.Waiting && !card.t.finished
                                    text: card.t.chat && card.t.state === DccTransfer.Active ? qsTr("Close") : qsTr("Cancel")
                                    onClicked: root.dcc.cancel(card.t)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.file && card.t.incoming && card.t.state === DccTransfer.Done
                                    text: qsTr("Show in folder")
                                    onClicked: root.dcc.showInFolder(card.t)
                                }
                                AppButton {
                                    compact: true
                                    visible: card.t.finished
                                    text: qsTr("Remove")
                                    onClicked: root.dcc.remove(card.t)
                                }
                            }
                        }
                    }
                }
            }
        }

        // Nothing yet
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 24
            visible: list.count === 0
            spacing: 10

            Item { Layout.fillHeight: true }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No transfers")
                color: Theme.textSecondary
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                text: qsTr("To send someone a file: right-click their nick › Send a file…, drop it on your "
                           + "conversation with them, or /dcc send nick. Files offered to you show here, and "
                           + "nothing comes in unless you accept it.")
            }
            Item { Layout.fillHeight: true }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }

        // Where the files go
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.leftMargin: 18
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    text: qsTr("Files received go to")
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                }
                Label {
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    text: root.dcc.downloadFolder
                    color: Theme.textSecondary
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideMiddle
                }
            }
            AppButton {
                compact: true
                text: qsTr("Open")
                onClicked: root.dcc.openDownloadFolder()
            }
        }
    }
}
