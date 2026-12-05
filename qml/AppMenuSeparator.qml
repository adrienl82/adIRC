// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

MenuSeparator {
    height: visible ? implicitHeight : 0
    topPadding: 5
    bottomPadding: 5
    leftPadding: 12
    rightPadding: 12

    contentItem: Rectangle {
        implicitWidth: 200
        implicitHeight: 1
        color: Theme.border
    }
}
