// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

Menu {
    id: menu

    // As wide as its widest item, 270 at least
    width: {
        let widest = 270
        for (let i = 0; i < count; ++i) {
            const item = itemAt(i)
            if (item && item.visible)
                widest = Math.max(widest, Math.ceil(item.implicitWidth))
        }
        return widest + leftPadding + rightPadding
    }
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
