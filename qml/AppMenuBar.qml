// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

MenuBar {
    id: bar

    leftPadding: 6
    topPadding: 3
    bottomPadding: 3
    spacing: 2

    delegate: MenuBarItem {
        id: item

        leftPadding: 10
        rightPadding: 10
        topPadding: 4
        bottomPadding: 4

        contentItem: Label {
            text: item.text
            font.pixelSize: Theme.smallFontSize + 1
            color: item.highlighted || item.down ? Theme.text : Theme.textSecondary
        }

        background: Rectangle {
            radius: 6
            color: item.highlighted || item.down ? Theme.surface : "transparent"
        }
    }

    background: Rectangle {
        implicitHeight: 30
        color: Theme.sidebar

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }
    }
}
