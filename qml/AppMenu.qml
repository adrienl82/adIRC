// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Menu {
    id: menu

    topPadding: 6
    bottomPadding: 6
    delegate: AppMenuItem {}

    background: Rectangle {
        implicitWidth: 270
        color: Theme.surface
        radius: 10
        border.color: Theme.border
    }
}
