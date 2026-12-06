// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// confirmDialog.ask(title, message, buttonText, () => { ... })
Dialog {
    id: dialog

    property string message
    property string confirmText: qsTr("OK")
    property var callback: null

    function ask(title, message, confirmText, callback) {
        dialog.title = title
        dialog.message = message
        dialog.confirmText = confirmText
        dialog.callback = callback
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, parent.width - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 4

    onAccepted: {
        if (callback)
            callback()
        callback = null
    }
    onRejected: callback = null

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: dialog.title
        color: Theme.text
        font.pixelSize: 17
        font.weight: Font.DemiBold
        elide: Text.ElideRight
        padding: 24
        bottomPadding: 8
    }

    contentItem: Label {
        text: dialog.message
        color: Theme.textSecondary
        wrapMode: Text.Wrap
    }

    footer: Item {
        implicitHeight: buttons.implicitHeight + 40

        RowLayout {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            AppButton {
                text: qsTr("Cancel")
                onClicked: dialog.reject()
            }
            AppButton {
                text: dialog.confirmText
                danger: true
                onClicked: dialog.accept()
            }
        }
    }
}
