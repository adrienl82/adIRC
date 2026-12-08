// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// A network of a soju bouncer, added there or changed: the bouncer stays on
// it, and adIRC shows it on its own, like a server
Dialog {
    id: dialog

    // The connection to the bouncer, and the id of the network changed ("" to add one)
    property IrcSession bouncer: null
    property string networkId: ""
    // To fill the form with a known network (ConnectDialog.networks)
    property var presets: []
    // The network as the bouncer has it, when changed: only what differs is sent
    property var original: ({})
    // Sent, the bouncer's answer not there yet; what it refused
    property bool waiting: false
    property string error: ""

    readonly property bool adding: networkId.length === 0
    readonly property bool valid: hostField.text.trim().length > 0
    readonly property string bouncerName: bouncer ? bouncer.name : ""

    // Adds a network to `target`, a bouncer
    function openToAdd(target) {
        bouncer = target
        networkId = ""
        original = {}
        load()
        open()
    }

    // Changes the network `id` of `target`
    function openFor(target, id) {
        bouncer = target
        networkId = id
        original = target.bouncerNetworks.find(network => network.id === id) || {}
        load()
        open()
    }

    function load() {
        networkBox.currentIndex = 0
        nameField.text = original.name || ""
        hostField.text = original.host || ""
        portField.text = original.port || ""
        tlsSwitch.checked = original.tls !== "0"
        nickField.text = original.nickname || ""
        realNameField.text = original.realname || ""
        passwordField.text = ""
        waiting = false
        error = ""
    }

    // What to send: all that is set for a new network, what changed
    // otherwise (emptied: the bouncer's default again)
    function attributes() {
        const values = {
            name: nameField.text.trim(),
            host: hostField.text.trim(),
            port: portField.text.trim(),
            tls: tlsSwitch.checked ? "1" : "0",
            nickname: nickField.text.trim(),
            realname: realNameField.text.trim()
        }
        const out = {}
        for (const key in values) {
            if (adding ? values[key].length > 0 : values[key] !== (original[key] || ""))
                out[key] = values[key]
        }
        // The bouncer never tells it: sent when typed
        if (passwordField.text.length > 0)
            out.pass = passwordField.text
        return out
    }

    function submit() {
        if (!valid || waiting || !bouncer || !bouncer.bouncer)
            return
        const values = attributes()
        error = ""
        if (adding) {
            waiting = true
            bouncer.addBouncerNetwork(values)
        } else if (Object.keys(values).length > 0) {
            waiting = true
            bouncer.changeBouncerNetwork(networkId, values)
        } else {
            close()
        }
    }

    // The field of what the bouncer calls `attribute`
    function fieldName(attribute) {
        switch (attribute) {
        case "name": return qsTr("Name")
        case "host": return qsTr("Server")
        case "port": return qsTr("Port")
        case "tls": return qsTr("Secure connection (TLS)")
        case "nickname": return qsTr("Nickname")
        case "realname": return qsTr("Real name")
        case "pass": return qsTr("Server password")
        default: return attribute
        }
    }

    Connections {
        target: dialog.bouncer

        function onBouncerReplied(command, id) {
            if (!dialog.waiting || command !== (dialog.adding ? "ADDNETWORK" : "CHANGENETWORK"))
                return
            if (dialog.adding || id === dialog.networkId) {
                dialog.waiting = false
                dialog.close()
            }
        }
        function onBouncerFailed(command, code, attribute, text) {
            if (!dialog.waiting || command !== (dialog.adding ? "ADDNETWORK" : "CHANGENETWORK"))
                return
            dialog.waiting = false
            dialog.error = attribute.length > 0 ? qsTr("%1: %2").arg(dialog.fieldName(attribute)).arg(text) : text
        }
        // Removed meanwhile, from another client
        function onBouncerChanged() {
            if (!dialog.adding && dialog.bouncer.bouncer
                    && !dialog.bouncer.bouncerNetworks.some(network => network.id === dialog.networkId))
                dialog.close()
        }
        function onStateChanged() {
            if (dialog.waiting && !dialog.bouncer.connected) {
                dialog.waiting = false
                dialog.error = qsTr("The connection to the bouncer was lost.")
            }
        }
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    // Wider when its buttons need it (in French)
    width: Math.min(Math.max(480, buttons.implicitWidth + 48), parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 8

    onOpened: (dialog.adding ? networkBox : nameField).forceActiveFocus()
    // Gone with its server
    onBouncerChanged: if (!bouncer && visible) close()

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: dialog.adding ? qsTr("Add a network to %1").arg(dialog.bouncerName)
                            : qsTr("Edit %1").arg(dialog.original.label || "")
        textFormat: Text.PlainText
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        elide: Text.ElideRight
        padding: 24
        bottomPadding: 4
    }

    // The form scrolls when the window is too short for it
    contentItem: ScrollView {
        id: formScroll
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: formScroll.availableWidth
            spacing: 12

            component FieldLabel: Label {
                color: Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
            }

            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: dialog.original.error ? Theme.error : Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                text: dialog.adding
                      ? qsTr("%1 connects to it and stays there, even while adIRC is closed. It shows here on "
                             + "its own, like a server.").arg(dialog.bouncerName)
                      : dialog.original.error ? qsTr("%1 cannot connect to it: %2").arg(dialog.bouncerName)
                                                                                    .arg(dialog.original.error)
                                              : ""
            }

            FieldLabel { visible: dialog.adding; text: qsTr("Network") }
            ComboBox {
                id: networkBox
                objectName: "networkPresets"
                visible: dialog.adding
                Layout.fillWidth: true
                model: dialog.presets
                textRole: "name"
                onActivated: index => {
                    const n = dialog.presets[index]
                    nameField.text = index > 0 ? n.name : ""
                    hostField.text = n.host
                    portField.text = n.host.length > 0 ? n.port : ""
                    tlsSwitch.checked = n.tls
                }
            }

            FieldLabel { text: qsTr("Name") }
            AppTextField {
                id: nameField
                Accessible.name: qsTr("Name")
                objectName: "networkName"
                Layout.fillWidth: true
                placeholderText: hostField.text.trim().length > 0 ? hostField.text.trim() : "Libera.Chat"
                onAccepted: dialog.submit()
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
                        Accessible.name: qsTr("Server")
                        objectName: "networkHost"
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
                        Accessible.name: qsTr("Port")
                        objectName: "networkPort"
                        Layout.preferredWidth: 80
                        placeholderText: tlsSwitch.checked ? "6697" : "6667"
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
                    AppTextField {
                        id: nickField
                        Accessible.name: qsTr("Nickname")
                        objectName: "networkNick"
                        Layout.fillWidth: true
                        // The bouncer's, when empty
                        placeholderText: dialog.bouncer ? dialog.bouncer.nick : ""
                        onAccepted: dialog.submit()
                    }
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

            FieldLabel { text: qsTr("Server password") }
            PasswordField {
                id: passwordField
                Accessible.name: qsTr("Server password")
                objectName: "networkPassword"
                Layout.fillWidth: true
                // The bouncer keeps it, and never tells it
                placeholderText: dialog.adding ? "" : qsTr("Unchanged")
                onAccepted: dialog.submit()
            }

            Label {
                Layout.fillWidth: true
                visible: dialog.waiting || dialog.error.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: dialog.waiting ? Theme.textMuted : Theme.error
                text: dialog.waiting ? qsTr("Waiting for the bouncer…") : dialog.error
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

            Item { Layout.fillWidth: true }
            AppButton {
                text: qsTr("Cancel")
                onClicked: dialog.close()
            }
            AppButton {
                text: dialog.adding ? qsTr("Add") : qsTr("Save")
                primary: true
                enabled: dialog.valid && !dialog.waiting && dialog.bouncer !== null && dialog.bouncer.bouncer
                onClicked: dialog.submit()
            }
        }
    }
}
