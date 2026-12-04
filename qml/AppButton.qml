// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Button {
    id: control

    // Filled accent button when true, subtle button otherwise
    property bool primary: false

    implicitHeight: 38
    leftPadding: 18
    rightPadding: 18
    font.pixelSize: Theme.fontSize
    font.weight: primary ? Font.DemiBold : Font.Normal

    contentItem: Label {
        text: control.text
        font: control.font
        color: control.primary ? Theme.accentText : Theme.text
        opacity: control.enabled ? 1 : 0.45
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: 8
        opacity: control.enabled ? 1 : 0.45
        color: control.primary
               ? (control.down ? Qt.darker(Theme.accent, 1.2) : control.hovered ? Qt.lighter(Theme.accent, 1.08) : Theme.accent)
               : (control.down ? Theme.border : control.hovered ? Theme.surface : "transparent")
        border.width: control.primary ? 0 : 1
        border.color: Theme.border
    }
}
