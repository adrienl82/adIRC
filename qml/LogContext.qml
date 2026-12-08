// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// A line of the logs among those around it in its conversation, under a
// button back to the list it was chosen in and one that opens the
// conversation
ColumnLayout {
    id: root

    property MessageModel lines
    // The row of the line, -1 until the lines come
    property int row: -1
    property string title
    // The button back to the list
    property string backText
    signal backRequested()
    signal openRequested()

    spacing: 0

    onRowChanged: if (row >= 0) Qt.callLater(() => list.positionViewAtIndex(root.row, ListView.Center))

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 12
        Layout.bottomMargin: 6
        spacing: 6

        AppButton {
            compact: true
            text: root.backText
            onClicked: root.backRequested()
        }
        Label {
            Layout.fillWidth: true
            text: root.title
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.DemiBold
        }
        AppButton {
            compact: true
            primary: true
            text: qsTr("Open")
            onClicked: root.openRequested()
        }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: root.lines
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        delegate: Item {
            id: entry

            required property int index
            required property var time
            required property string timeText
            required property int kind
            required property string sender
            required property string senderColor
            required property string html

            readonly property bool isSeparator: kind === MessageModel.Separator
            readonly property bool isEvent: kind !== MessageModel.Message
                                            && kind !== MessageModel.Action
                                            && kind !== MessageModel.Notice

            width: ListView.view.width
            height: isSeparator ? 30 : body.implicitHeight + 8
            Accessible.role: Accessible.ListItem
            Accessible.name: isSeparator ? Theme.dayLabel(time)
                                         : Theme.spokenLine(kind, sender, Accessible.stripHtml(html)) + ", " + timeText

            Rectangle {
                anchors.fill: parent
                visible: entry.index === root.row
                color: Theme.mentionBg

                Rectangle {
                    width: 3
                    height: parent.height
                    color: Theme.mention
                }
            }

            Label {
                visible: entry.isSeparator
                anchors.centerIn: parent
                text: entry.isSeparator ? Theme.dayLabel(entry.time) : ""
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
            }

            Text {
                id: body
                visible: !entry.isSeparator
                Accessible.ignored: true
                x: 14
                y: 4
                width: parent.width - 26
                textFormat: Text.RichText
                wrapMode: Text.Wrap
                color: entry.isEvent ? Theme.textMuted : Theme.text
                font.pixelSize: Theme.fontSize - 1
                text: entry.isSeparator ? ""
                      : "<span style=\"color:" + Theme.textMuted + "\">" + entry.timeText + "</span>&nbsp; "
                        + Theme.logLineHtml(entry.kind, entry.sender, entry.senderColor, entry.html)
                onLinkActivated: link => Qt.openUrlExternally(link)
            }
        }
    }
}
