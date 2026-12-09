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
                                  && proxyFields.valid

    signal serverAdded(IrcSession session)
    // Import from another client… instead
    signal importRequested()

    parent: Overlay.overlay
    anchors.centerIn: parent
    // Wider when its buttons need it (in French)
    width: Math.min(Math.max(480, buttons.implicitWidth + 48), parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 8

    // The section last opened (authentication, proxy): kept in view as it
    // grows, when the form scrolls
    property Item revealing: null

    function reveal() {
        if (!revealing || !revealing.visible)
            return
        const flick = formScroll.contentItem
        const bottom = revealing.mapToItem(form, 0, revealing.height).y
        const end = Math.max(0, flick.contentHeight - flick.height)
        if (bottom > flick.contentY + flick.height)
            flick.contentY = Math.min(bottom - flick.height, end)
    }

    function submit() {
        if (!valid)
            return
        const session = Client.addServer(Object.assign({
            host: hostField.text.trim(),
            port: parseInt(portField.text) || (tlsSwitch.checked ? 6697 : 6667),
            tls: tlsSwitch.checked,
            nick: nickField.text.trim(),
            realName: realNameField.text,
            password: passwordField.text,
            saslUser: saslUserField.text.trim(),
            saslPassword: saslPasswordField.text,
            channels: channelsField.text
        }, proxyFields.values()))
        dialog.close()
        if (session)
            dialog.serverAdded(session)
    }

    // The server of an irc:// link, its channel to join: one of the networks
    // above when it is its server, else a server of its own
    function openWith(link) {
        let index = 0
        for (let i = 1; i < networks.length; ++i) {
            if (networks[i].host === link.host)
                index = i
        }
        networkBox.currentIndex = index
        networkBox.activated(index)
        hostField.text = link.host
        portField.text = link.port
        tlsSwitch.checked = link.tls
        channelsField.text = link.channel
        open()
    }

    onOpened: {
        const d = Client.defaults()
        if (nickField.text.length === 0)
            nickField.text = d.nick
        if (realNameField.text.length === 0)
            realNameField.text = d.realName
        networkBox.forceActiveFocus()
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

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

    // The form scrolls when the window is too short for it
    contentItem: ScrollView {
        id: formScroll
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            id: form
            width: formScroll.availableWidth
            spacing: 12
            onImplicitHeightChanged: Qt.callLater(dialog.reveal)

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
                Accessible.description: qsTr("Network")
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
                        Accessible.name: qsTr("Server")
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
                        Accessible.name: qsTr("Port")
                        validator: IntValidator { bottom: 1; top: 65535 }
                        onAccepted: dialog.submit()
                    }
                }
            }

            AppSwitch {
                id: tlsSwitch
                text: qsTr("Secure connection (TLS)")
                checked: true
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
                    AppTextField { id: nickField; Layout.fillWidth: true; Accessible.name: qsTr("Nickname"); onAccepted: dialog.submit() }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    FieldLabel { text: qsTr("Real name") }
                    AppTextField {
                        id: realNameField
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Real name")
                        onAccepted: dialog.submit()
                    }
                }
            }

            FieldLabel { text: qsTr("Channels to join") }
            AppTextField {
                id: channelsField
                Layout.fillWidth: true
                Accessible.name: qsTr("Channels to join")
                placeholderText: qsTr("#channel, #other")
                onAccepted: dialog.submit()
            }

            Button {
                id: advancedToggle
                checkable: true
                flat: true
                text: (checked ? "▾ " : "▸ ") + qsTr("Authentication")
                Accessible.name: text.replace(/^[▾▸]\s*/, "")
                leftPadding: 0
                background: null
                onToggled: dialog.revealing = checked ? authGrid : null
            }

            GridLayout {
                id: authGrid
                visible: advancedToggle.checked
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 10
                rowSpacing: 6

                FieldLabel { text: qsTr("SASL account") }
                FieldLabel { text: qsTr("SASL password") }
                // As wide as each other, whatever they hold
                AppTextField {
                    id: saslUserField
                    Layout.fillWidth: true
                    Layout.preferredWidth: 200
                    Accessible.name: qsTr("SASL account")
                }
                PasswordField {
                    id: saslPasswordField
                    Layout.fillWidth: true
                    Layout.preferredWidth: 200
                    Accessible.name: qsTr("SASL password")
                }
                FieldLabel { text: qsTr("Server password"); Layout.columnSpan: 2 }
                PasswordField {
                    id: passwordField
                    Layout.fillWidth: true
                    Layout.columnSpan: 2
                    Accessible.name: qsTr("Server password")
                }
                Label {
                    Layout.fillWidth: true
                    Layout.columnSpan: 2
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    wrapMode: Text.Wrap
                    text: Client.keychainName.length > 0
                          ? qsTr("Passwords are kept in %1, not in adIRC.ini.").arg(Client.keychainName)
                          : qsTr("There is no keychain on this system: passwords are kept in adIRC.ini, which "
                                 + "anyone who can open the file can read.")
                }
            }

            // Before the first connection, for one that is to go through it
            Button {
                id: proxyToggle
                checkable: true
                flat: true
                text: (checked ? "▾ " : "▸ ") + qsTr("Proxy")
                leftPadding: 0
                background: null
                onToggled: dialog.revealing = checked ? proxyFields : null
            }

            ProxyFields {
                id: proxyFields
                visible: proxyToggle.checked
                Layout.fillWidth: true
            }
        }
    }

    footer: Item {
        implicitHeight: buttons.implicitHeight + 40

        RowLayout {
            id: buttons
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 24
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            // Another client is there (HexChat, mIRC): its networks, rather
            // than one by one. Those found come first.
            AppButton {
                visible: Client.importClients.length > 0 && Client.importClients[0].folder.length > 0
                text: qsTr("Import from another client…")
                onClicked: {
                    dialog.close()
                    dialog.importRequested()
                }
            }
            Item { Layout.fillWidth: true }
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
