// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A menu action for a setting, target[setting]: it switches it on and off,
// or, with a value, it is one of the choices
AppAction {
    id: action

    required property QtObject target
    required property string setting
    property var value: undefined

    function current() {
        return action.value === undefined ? action.target[action.setting]
                                          : action.target[action.setting] === action.value
    }

    checkable: true
    checked: action.current()
    onTriggered: {
        action.target[action.setting] = action.value === undefined ? checked : action.value
        checked = Qt.binding(() => action.current())
    }
}
