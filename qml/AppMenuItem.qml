// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

MenuItem {
    id: item

    // Shortcut shown on the right (from an AppAction, or set directly)
    property string hint: action && action.hint !== undefined ? action.hint : ""
    property bool danger: action && action.danger !== undefined ? action.danger : false

    // Hidden items take no room
    height: visible ? implicitHeight : 0
    implicitHeight: 32
    leftPadding: 10
    rightPadding: 14

    indicator: Item {}
    arrow: Item {}

    contentItem: RowLayout {
        spacing: 8

        Label {
            Layout.preferredWidth: 14
            text: item.checkable && item.checked ? "✓" : ""
            color: Theme.accent
            horizontalAlignment: Text.AlignHCenter
        }
        Label {
            Layout.fillWidth: true
            text: item.text
            elide: Text.ElideRight
            color: !item.enabled ? Theme.textMuted : item.danger ? Theme.error : Theme.text
        }
        Label {
            visible: text.length > 0
            text: item.subMenu ? "›" : Theme.shortcutText(item.hint)
            color: Theme.textMuted
            font.pixelSize: item.subMenu ? Theme.fontSize + 2 : Theme.smallFontSize
        }
    }

    background: Rectangle {
        x: 6
        width: item.width - 12
        height: item.height
        radius: 6
        color: item.highlighted && item.enabled ? Theme.selection : "transparent"
    }
}
