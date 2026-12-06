// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Switch {
    id: control

    leftPadding: 0

    indicator: Rectangle {
        x: control.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 38
        implicitHeight: 22
        radius: 11
        opacity: control.enabled ? 1 : 0.45
        color: control.checked ? Theme.accent : Theme.surface
        border.color: control.checked ? Theme.accent : Theme.border
        Behavior on color { ColorAnimation { duration: 120 } }

        Rectangle {
            x: control.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            height: 16
            radius: 8
            color: "white"
            Behavior on x { NumberAnimation { duration: 120 } }
        }
    }

    contentItem: Label {
        text: control.text
        color: control.enabled ? Theme.text : Theme.textMuted
        leftPadding: control.indicator.width + 10
        verticalAlignment: Text.AlignVCenter
    }
}
