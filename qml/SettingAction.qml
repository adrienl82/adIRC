// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A menu action that switches a setting on and off: target[setting]
AppAction {
    id: action

    required property QtObject target
    required property string setting

    checkable: true
    checked: action.target[action.setting]
    onTriggered: {
        action.target[action.setting] = checked
        checked = Qt.binding(() => action.target[action.setting])
    }
}
