// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

Dialog {
    id: dialog

    readonly property var networks: [
        { name: qsTr("Custom server"), host: "", port: 6697, tls: true },
        { name: "Libera.Chat", host: "irc.libera.chat", port: 6697, tls: true },
        { name: "OFTC", host: "irc.oftc.net", port: 6697, tls: true },
        { name: "EFnet", host: "irc.efnet.org", port: 6697, tls: true },
        { name: "Rizon", host: "irc.rizon.net", port: 6697, tls: true },
        { name: "IRCnet", host: "open.ircnet.net", port: 6667, tls: false },
        { name: "Undernet", host: "irc.undernet.org", port: 6667, tls: false }
    ]

    readonly property bool valid: hostField.text.trim().length > 0 && nickField.text.trim().length > 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent.width - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 8

    function submit() {
        if (!valid)
            return
        Client.addServer({
            host: hostField.text.trim(),
            port: parseInt(portField.text) || (tlsSwitch.checked ? 6697 : 6667),
            tls: tlsSwitch.checked,
            nick: nickField.text.trim(),
            realName: realNameField.text,
            password: passwordField.text,
            saslUser: saslUserField.text.trim(),
            saslPassword: saslPasswordField.text,
            channels: channelsField.text
        })
        dialog.close()
    }

    onOpened: {
        const d = Client.defaults()
        if (nickField.text.length === 0)
            nickField.text = d.nick
        if (realNameField.text.length === 0)
            realNameField.text = d.realName
        networkBox.forceActiveFocus()
    }

    Overlay.modal: Rectangle { color: "#a0000000" }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Connect to a network")
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        padding: 24
        bottomPadding: 4
    }

    contentItem: ColumnLayout {
        spacing: 12

        component FieldLabel: Label {
            color: Theme.textSecondary
            font.pixelSize: Theme.smallFontSize
            font.weight: Font.DemiBold
        }

        FieldLabel { text: qsTr("Network") }
        ComboBox {
            id: networkBox
            Layout.fillWidth: true
            model: dialog.networks
            textRole: "name"
            currentIndex: 1
            onActivated: index => {
                const n = dialog.networks[index]
                hostField.text = n.host
                portField.text = n.port
                tlsSwitch.checked = n.tls
            }
            Component.onCompleted: activated(currentIndex)
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                FieldLabel { text: qsTr("Server") }
                AppTextField {
                    id: hostField
                    Layout.fillWidth: true
                    placeholderText: "irc.example.org"
                    onAccepted: dialog.submit()
                }
            }
            ColumnLayout {
                spacing: 6
                FieldLabel { text: qsTr("Port") }
                AppTextField {
                    id: portField
                    Layout.preferredWidth: 80
                    validator: IntValidator { bottom: 1; top: 65535 }
                    onAccepted: dialog.submit()
                }
            }
        }

        Switch {
            id: tlsSwitch
            text: qsTr("Secure connection (TLS)")
            checked: true
            leftPadding: 0

            indicator: Rectangle {
                x: tlsSwitch.leftPadding
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 38
                implicitHeight: 22
                radius: 11
                color: tlsSwitch.checked ? Theme.accent : Theme.surface
                border.color: tlsSwitch.checked ? Theme.accent : Theme.border
                Behavior on color { ColorAnimation { duration: 120 } }

                Rectangle {
                    x: tlsSwitch.checked ? parent.width - width - 3 : 3
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    height: 16
                    radius: 8
                    color: "white"
                    Behavior on x { NumberAnimation { duration: 120 } }
                }
            }

            contentItem: Label {
                text: tlsSwitch.text
                color: Theme.text
                leftPadding: tlsSwitch.indicator.width + 10
                verticalAlignment: Text.AlignVCenter
            }
            onToggled: if (portField.text === "6667" || portField.text === "6697")
                           portField.text = checked ? "6697" : "6667"
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                FieldLabel { text: qsTr("Nickname") }
                AppTextField { id: nickField; Layout.fillWidth: true; onAccepted: dialog.submit() }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                FieldLabel { text: qsTr("Real name") }
                AppTextField { id: realNameField; Layout.fillWidth: true; onAccepted: dialog.submit() }
            }
        }

        FieldLabel { text: qsTr("Channels to join") }
        AppTextField {
            id: channelsField
            Layout.fillWidth: true
            placeholderText: "#channel, #other"
            onAccepted: dialog.submit()
        }

        Button {
            id: advancedToggle
            checkable: true
            flat: true
            text: (checked ? "▾ " : "▸ ") + qsTr("Authentication")
            leftPadding: 0
        }

        GridLayout {
            visible: advancedToggle.checked
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 10
            rowSpacing: 6

            FieldLabel { text: qsTr("SASL account") }
            FieldLabel { text: qsTr("SASL password") }
            AppTextField { id: saslUserField; Layout.fillWidth: true }
            AppTextField { id: saslPasswordField; Layout.fillWidth: true; echoMode: TextInput.Password }
            FieldLabel { text: qsTr("Server password"); Layout.columnSpan: 2 }
            AppTextField {
                id: passwordField
                Layout.fillWidth: true
                Layout.columnSpan: 2
                echoMode: TextInput.Password
            }
        }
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
                onClicked: dialog.close()
            }
            AppButton {
                text: qsTr("Connect")
                primary: true
                enabled: dialog.valid
                onClicked: dialog.submit()
            }
        }
    }
}
