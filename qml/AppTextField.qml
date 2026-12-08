// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

TextField {
    id: control

    // Read by screen readers: the label of the field, when it has one
    Accessible.name: placeholderText

    color: control.enabled ? Theme.text : Theme.textSecondary
    placeholderTextColor: Theme.textMuted
    selectionColor: Theme.accent
    selectedTextColor: Theme.accentText
    leftPadding: 12
    rightPadding: 12
    topPadding: 9
    bottomPadding: 9
    font.pixelSize: Theme.fontSize

    background: Rectangle {
        radius: 8
        opacity: control.enabled ? 1 : 0.55
        color: Theme.surface
        border.width: 1
        border.color: control.activeFocus ? Theme.accent : Theme.border
        Behavior on border.color { ColorAnimation { duration: 120 } }
    }
}
