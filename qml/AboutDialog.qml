// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Dialog {
    id: dialog

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 40)
    modal: true
    focus: true
    padding: 28

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 10

        Label {
            text: "adIRC"
            color: Theme.text
            font.pixelSize: 26
            font.weight: Font.DemiBold
        }
        Label {
            text: qsTr("Version %1 · Qt %2").arg(Client.version).arg(Client.qtVersion)
            color: Theme.textSecondary
        }
        Label {
            Layout.fillWidth: true
            Layout.topMargin: 6
            text: qsTr("A modern IRC client.")
            color: Theme.text
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Free software, under the GNU General Public License version 3 or later.")
            color: Theme.textSecondary
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Profile (settings and logs): %1").arg(Client.profilePath)
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WrapAnywhere
        }
        Label {
            Layout.fillWidth: true
            visible: Client.logPath.length === 0
            text: qsTr("Logs are disabled.")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WrapAnywhere
        }
        AppButton {
            Layout.alignment: Qt.AlignRight
            Layout.topMargin: 8
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }
}
