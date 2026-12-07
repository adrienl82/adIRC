// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// Before several lines go at once (a paste): sent as they are, on one line,
// or kept in the input to be changed (Cancel, Escape). Enter sends them.
Dialog {
    id: dialog
    objectName: "sendLinesDialog"

    property int lines: 0
    // 1 where the server takes messages of several lines
    property int messages: 0
    property string target

    signal sendRequested()
    signal oneLineRequested()

    function ask(lines, messages, target) {
        dialog.lines = lines
        dialog.messages = messages
        dialog.target = target
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 4
    title: qsTr("Send %1 lines?").arg(lines)

    onOpened: sendButton.forceActiveFocus()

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
        text: dialog.messages === 1
              ? qsTr("They go to %1 as one message.").arg(dialog.target)
              : qsTr("They go to %1 as %2 messages, one after the other.").arg(dialog.target).arg(dialog.messages)
        textFormat: Text.PlainText
        color: Theme.textSecondary
        wrapMode: Text.Wrap
    }

    // Enter presses the button reached with Tab
    component DialogButton: AppButton {
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
    }

    footer: Item {
        implicitHeight: buttons.implicitHeight + 40

        RowLayout {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            DialogButton {
                text: qsTr("Cancel")
                onClicked: dialog.reject()
            }
            DialogButton {
                objectName: "oneLineButton"
                text: qsTr("On one line")
                onClicked: {
                    dialog.close()
                    dialog.oneLineRequested()
                }
            }
            DialogButton {
                id: sendButton
                objectName: "sendLinesButton"
                text: qsTr("Send")
                primary: true
                onClicked: {
                    dialog.close()
                    dialog.sendRequested()
                }
            }
        }
    }
}
