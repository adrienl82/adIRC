// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

// Multi-line text field with its own scroll bar
ScrollView {
    id: root

    property alias text: area.text
    property alias placeholderText: area.placeholderText
    // Read by screen readers: the label of the field, when it has one
    property string accessibleName: placeholderText

    implicitHeight: 120
    clip: true
    // Inherited by the text area
    font.pixelSize: Theme.fontSize

    background: Rectangle {
        radius: 8
        color: Theme.surface
        border.width: 1
        border.color: area.activeFocus ? Theme.accent : Theme.border
        Behavior on border.color { ColorAnimation { duration: 120 } }
    }

    TextArea {
        id: area
        Accessible.name: root.accessibleName

        color: Theme.text
        placeholderTextColor: Theme.textMuted
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentText
        wrapMode: TextArea.NoWrap
        leftPadding: 12
        rightPadding: 12
        topPadding: 9
        bottomPadding: 9
        background: null
    }
}
