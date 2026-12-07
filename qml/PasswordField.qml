// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

// A password, hidden: the eye on its right shows it, until clicked again
// or out of sight (its dialog closed)
AppTextField {
    id: control

    property bool revealed: false

    echoMode: revealed ? TextInput.Normal : TextInput.Password
    rightPadding: eye.width + 8

    onVisibleChanged: if (!visible) revealed = false

    AbstractButton {
        id: eye
        objectName: "revealPassword"
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        width: 30
        height: 26
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        enabled: control.enabled
        onClicked: control.revealed = !control.revealed

        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: control.revealed ? qsTr("Hide the password") : qsTr("Show the password")
        Accessible.name: ToolTip.text

        // An eye, crossed out while the password is shown
        contentItem: Canvas {
            id: icon

            property color ink: eye.hovered ? Theme.text : Theme.textSecondary
            property bool crossed: control.revealed

            onInkChanged: requestPaint()
            onCrossedChanged: requestPaint()

            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const x = width / 2
                const y = height / 2
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.lineWidth = 1.6
                ctx.strokeStyle = ink
                ctx.fillStyle = ink
                ctx.beginPath()
                ctx.moveTo(x - 8, y)
                ctx.quadraticCurveTo(x, y - 9, x + 8, y)
                ctx.quadraticCurveTo(x, y + 9, x - 8, y)
                ctx.closePath()
                ctx.stroke()
                ctx.beginPath()
                ctx.arc(x, y, 2.5, 0, 2 * Math.PI)
                ctx.fill()
                if (crossed) {
                    // Cut out of the eye, then drawn
                    ctx.beginPath()
                    ctx.moveTo(x - 7, y + 7)
                    ctx.lineTo(x + 7, y - 7)
                    ctx.globalCompositeOperation = "destination-out"
                    ctx.lineWidth = 4.5
                    ctx.stroke()
                    ctx.globalCompositeOperation = "source-over"
                    ctx.lineWidth = 1.6
                    ctx.stroke()
                }
            }
        }
        background: Rectangle {
            radius: 6
            color: eye.hovered ? Theme.hover : "transparent"
        }
    }
}
