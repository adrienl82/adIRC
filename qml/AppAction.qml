// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick.Controls

// A menu action. The keyboard shortcut itself is a Shortcut in Main.qml:
// `hint` only displays it in the menu.
Action {
    property string hint: ""
    // Shown in red: removes something
    property bool danger: false
}
