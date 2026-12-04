// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Rectangle {
    id: root

    property Buffer buffer
    signal queryRequested(string nick)

    color: Theme.sidebar

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.topMargin: 18
            Layout.bottomMargin: 8
            text: qsTr("MEMBERS — %1").arg(root.buffer && root.buffer.users ? root.buffer.users.count : 0)
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.DemiBold
            font.letterSpacing: 0.6
        }

        ListView {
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

                width: ListView.view.width
                height: 28
                leftPadding: 16
                rightPadding: 8

                ToolTip.visible: hovered
                ToolTip.delay: 800
                ToolTip.text: qsTr("Double-click to open a private conversation")

                onDoubleClicked: root.queryRequested(nick)

                background: Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    radius: 6
                    color: row.hovered ? Theme.hover : "transparent"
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
                        color: row.nickColor
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
