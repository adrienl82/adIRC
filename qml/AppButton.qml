// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Button {
    id: control

    // Filled accent button when true, subtle button otherwise
    property bool primary: false
    // Filled red button, for destructive actions
    property bool danger: false
    property bool compact: false

    readonly property bool filled: primary || danger
    readonly property color fill: danger ? Theme.error : Theme.accent

    implicitHeight: compact ? 30 : 38
    leftPadding: compact ? 12 : 18
    rightPadding: compact ? 12 : 18
    font.pixelSize: compact ? Theme.smallFontSize + 1 : Theme.fontSize
    font.weight: filled ? Font.DemiBold : Font.Normal

    contentItem: Label {
        text: control.text
        font: control.font
        color: control.filled ? Theme.accentText : Theme.text
        opacity: control.enabled ? 1 : 0.45
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: 8
        opacity: control.enabled ? 1 : 0.45
        color: control.filled
               ? (control.down ? Qt.darker(control.fill, 1.2) : control.hovered ? Qt.lighter(control.fill, 1.08) : control.fill)
               : (control.down ? Theme.border : control.hovered ? Theme.surface : "transparent")
        // Reached with Tab: Enter or Space presses it
        border.width: control.visualFocus ? 2 : control.filled ? 0 : 1
        border.color: control.visualFocus ? (control.filled ? Theme.text : Theme.accent) : Theme.border
    }
}
