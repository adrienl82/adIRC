// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import AdIrc

// Servers on the left, the settings and channels of the selected one on the right
Dialog {
    id: dialog

    property IrcSession session: null
    // IRCv3 STS: the policy of the server's host, if any (port, until)
    property var stsPolicy: ({})
    // The settings as loaded, to detect changes
    property var original: ({})
    property bool reconnectSuggested: false
    // Why the passwords and commands on connect could not be read from the
    // keychain ("" when they could)
    property string secretsError: ""
    // Certificates of the server trusted in the certificate dialog
    property int trustedCount: 0
    // The client certificate chosen: CertificateInfo, and error
    readonly property var certificateInfo: certificateField.text.trim().length > 0
                                           ? Client.clientCertificateInfo(certificateField.text) : ({})

    readonly property bool valid: hostField.text.trim().length > 0 && nickField.text.trim().length > 0
                                  && proxyFields.valid
    readonly property bool dirty: session !== null && JSON.stringify(values()) !== JSON.stringify(original)

    signal addServerRequested()
    signal removeServerRequested(IrcSession session)
    signal addNetworkRequested(IrcSession bouncer)

    // A network of a bouncer opens the bouncer, whose settings it takes
    function openFor(target) {
        open()
        const list = Client.servers
        const bouncer = target ? Client.bouncerOf(target) : null
        select(bouncer ? bouncer : target ? target : (list.length > 0 ? list[0] : null))
    }

    function select(target) {
        session = target
        reconnectSuggested = false
        load()
    }

    function splitList(text, separator) {
        return text.split(separator).map(item => item.trim()).filter(item => item.length > 0)
    }

    function values() {
        const channels = splitList(channelsArea.text, /[\s,]+/)
                         .map(c => c.startsWith("#") || c.startsWith("&") ? c : "#" + c)
        return Object.assign({
            name: nameField.text.trim(),
            host: hostField.text.trim(),
            port: parseInt(portField.text) || (tlsSwitch.checked ? 6697 : 6667),
            tls: tlsSwitch.checked,
            nick: nickField.text.trim(),
            user: userField.text.trim(),
            realName: realNameField.text,
            password: passwordField.text,
            saslUser: saslUserField.text.trim(),
            saslPassword: saslPasswordField.text,
            channels: channels,
            clientCertificate: certificateField.text.trim(),
            commands: splitList(commandsArea.text, /[\r\n]+/),
            ignores: splitList(ignoresArea.text, /[\r\n]+/),
            autoConnect: autoConnectSwitch.checked,
            encoding: encodingBox.currentValue || "UTF-8"
        }, proxyFields.values())
    }

    function load() {
        stsPolicy = session ? Client.stsPolicy(session) : ({})
        const c = session ? Client.serverConfig(session) : ({})
        nameField.text = c.name || ""
        hostField.text = c.host || ""
        portField.text = c.port ? String(c.port) : ""
        tlsSwitch.checked = c.tls !== false
        nickField.text = c.nick || ""
        userField.text = c.user || ""
        realNameField.text = c.realName || ""
        passwordField.text = c.password || ""
        saslUserField.text = c.saslUser || ""
        saslPasswordField.text = c.saslPassword || ""
        channelsArea.text = c.channels ? Array.from(c.channels).join("\n") : ""
        commandsArea.text = c.commands ? Array.from(c.commands).join("\n") : ""
        ignoresArea.text = c.ignores ? Array.from(c.ignores).join("\n") : ""
        autoConnectSwitch.checked = c.autoConnect !== false
        certificateField.text = c.clientCertificate || ""
        trustedCount = c.trustedCertificates ? c.trustedCertificates.length : 0
        secretsError = c.secretsError || ""
        authToggle.checked = !!(c.password || c.saslUser || c.saslPassword || c.clientCertificate || secretsError)
        proxyFields.load(c)
        proxyToggle.checked = proxyFields.type !== ""
        encodingBox.currentIndex = Math.max(0, encodingBox.indexOfValue(c.encoding || "UTF-8"))
        encodingToggle.checked = encodingBox.currentValue !== "UTF-8"
        original = values()
    }

    // What the client certificate is, or why it cannot be used
    function certificateSummary() {
        const info = certificateInfo
        if (info.error)
            return qsTr("It cannot be used: %1.").arg(info.error)
        const about = [info.subject, info.keyType].filter(part => !!part).join(", ")
        let text = info.expired ? qsTr("%1, expired on %2.").arg(about).arg(info.validUntil)
                                : qsTr("%1, valid until %2.").arg(about).arg(info.validUntil)
        if (!tlsSwitch.checked)
            return text + " " + qsTr("It is only used with a secure connection (TLS).")
        return text + " " + qsTr("adIRC shows it to the server, and signs in with it (SASL EXTERNAL) where the "
                                 + "network allows it. Once connected, /msg NickServ CERT ADD links it to your account.")
    }

    function save() {
        if (!session || !valid)
            return
        reconnectSuggested = Client.updateServer(session, values())
        load()
    }

    FileDialog {
        id: certificateFileDialog
        title: qsTr("Client certificate")
        nameFilters: [qsTr("Certificates (*.pem *.crt *.cer)"), qsTr("All files (*)")]
        onAccepted: certificateField.text = Client.localPath(selectedFile)
    }

    // /ignore and /unignore change the list while the dialog is open
    Connections {
        target: dialog.session
        function onIgnoresChanged() {
            if (!dialog.dirty)
                dialog.load()
        }
        // A certificate trusted meanwhile
        function onConfigChanged() {
            const c = Client.serverConfig(dialog.session)
            dialog.trustedCount = c.trustedCertificates ? c.trustedCertificates.length : 0
        }
    }

    // The selected server was removed
    Connections {
        target: Client
        function onSessionsChanged() {
            const list = Client.servers
            for (let i = 0; i < list.length; ++i) {
                if (list[i] === dialog.session)
                    return
            }
            dialog.select(list.length > 0 ? list[0] : null)
        }
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(920, parent.width - 40)
    height: Math.min(680, parent.height - 40)
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Servers and channels")
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        padding: 20
        bottomPadding: 14
    }

    component FieldLabel: Label {
        color: Theme.textSecondary
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.DemiBold
    }

    component Hint: Label {
        Layout.fillWidth: true
        color: Theme.textMuted
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.Wrap
    }

    contentItem: RowLayout {
        spacing: 0

        // Server list
        ColumnLayout {
            Layout.preferredWidth: 230
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 12
            spacing: 10

            ListView {
                id: serverList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: Client.servers
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: ItemDelegate {
                    id: entry

                    required property var modelData
                    readonly property bool isSelected: dialog.session === modelData

                    width: ListView.view.width
                    height: 50
                    leftPadding: 12
                    rightPadding: 10
                    Accessible.name: modelData.name + ", " + modelData.host
                    // Save or revert before switching
                    enabled: !dialog.dirty || isSelected

                    onClicked: dialog.select(modelData)

                    background: Rectangle {
                        radius: 8
                        color: entry.isSelected ? Theme.selection : entry.hovered ? Theme.hover : "transparent"
                    }

                    contentItem: RowLayout {
                        spacing: 10
                        opacity: entry.enabled ? 1 : 0.5

                        Rectangle {
                            Layout.preferredWidth: 8
                            Layout.preferredHeight: 8
                            radius: 4
                            color: entry.modelData.connected ? Theme.online : Theme.offline
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            Label {
                                Layout.fillWidth: true
                                text: entry.modelData.name
                                elide: Text.ElideRight
                                color: Theme.text
                                font.weight: Font.DemiBold
                            }
                            Label {
                                Layout.fillWidth: true
                                text: entry.modelData.host
                                elide: Text.ElideRight
                                color: Theme.textMuted
                                font.pixelSize: Theme.smallFontSize
                            }
                        }
                    }
                }
            }

            AppButton {
                Layout.fillWidth: true
                compact: true
                text: qsTr("Add a server…")
                enabled: !dialog.dirty
                onClicked: dialog.addServerRequested()
            }
        }

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 1
            color: Theme.border
        }

        // Settings of the selected server
        ScrollView {
            id: formScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: dialog.session !== null
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                x: 20
                width: formScroll.availableWidth - 40
                spacing: 12

                // The passwords and commands could not be read from the keychain
                Rectangle {
                    visible: dialog.secretsError.length > 0
                    Layout.fillWidth: true
                    implicitHeight: secretsNotice.implicitHeight + 20
                    radius: 8
                    color: Theme.surface
                    border.color: Theme.error

                    RowLayout {
                        id: secretsNotice

                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            color: Theme.error
                            text: qsTr("The passwords and commands on connect of this server could not be read "
                                       + "from %1 (%2). Enter them again, or forget them.")
                                  .arg(Client.keychainName.length > 0 ? Client.keychainName : qsTr("the keychain"))
                                  .arg(dialog.secretsError)
                        }
                        AppButton {
                            compact: true
                            text: qsTr("Forget them")
                            onClicked: {
                                Client.forgetSecrets(dialog.session)
                                dialog.secretsError = ""
                            }
                        }
                    }
                }

                // A bouncer (soju): its networks on their own, with its settings
                Rectangle {
                    visible: dialog.session !== null && dialog.session.bouncer
                    Layout.fillWidth: true
                    implicitHeight: bouncerNotice.implicitHeight + 20
                    radius: 8
                    color: Theme.surface
                    border.color: Theme.border

                    RowLayout {
                        id: bouncerNotice

                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10

                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            color: Theme.textSecondary
                            text: qsTr("A bouncer: each of its networks shows on its own in the list of channels, "
                                       + "and connects with the settings of this server.")
                        }
                        AppButton {
                            compact: true
                            text: qsTr("Add a network…")
                            onClicked: dialog.addNetworkRequested(dialog.session)
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 6

                    FieldLabel { text: qsTr("Name"); Layout.columnSpan: 2 }
                    AppTextField {
                        id: nameField
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Name")
                        placeholderText: qsTr("Automatic (the network's name)")
                    }

                    FieldLabel { text: qsTr("Server") }
                    FieldLabel { text: qsTr("Port") }
                    AppTextField {
                        id: hostField
                        Layout.fillWidth: true
                        placeholderText: "irc.example.org"
                        Accessible.name: qsTr("Server")
                    }
                    AppTextField {
                        id: portField
                        Layout.preferredWidth: 90
                        Accessible.name: qsTr("Port")
                        validator: IntValidator { bottom: 1; top: 65535 }
                    }
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 24

                    AppSwitch {
                        id: tlsSwitch
                        text: qsTr("Secure connection (TLS)")
                        onToggled: if (portField.text === "6667" || portField.text === "6697")
                                       portField.text = checked ? "6697" : "6667"
                    }
                    AppSwitch {
                        id: autoConnectSwitch
                        text: qsTr("Connect at startup")
                    }
                }
                Hint {
                    objectName: "stsHint"
                    visible: dialog.stsPolicy.port !== undefined
                    Layout.fillWidth: true
                    text: qsTr("The server requires a secure connection (STS) until %1: adIRC connects to it with "
                               + "TLS, on port %2, whatever is set here.")
                              .arg(dialog.stsPolicy.until).arg(dialog.stsPolicy.port)
                }

                // Certificates that could not be verified, trusted all the same
                RowLayout {
                    visible: tlsSwitch.checked && dialog.trustedCount > 0
                    Layout.fillWidth: true
                    spacing: 10

                    Hint {
                        text: dialog.trustedCount === 1
                              ? qsTr("You trusted the certificate of this server, which could not be verified.")
                              : qsTr("You trusted %1 certificates of this server, which could not be verified.")
                                .arg(dialog.trustedCount)
                    }
                    AppButton {
                        compact: true
                        text: qsTr("Forget")
                        onClicked: {
                            Client.forgetCertificates(dialog.session)
                            dialog.trustedCount = 0
                        }
                    }
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 10
                    rowSpacing: 6

                    FieldLabel { text: qsTr("Nickname") }
                    FieldLabel { text: qsTr("Username") }
                    FieldLabel { text: qsTr("Real name") }
                    AppTextField { id: nickField; Layout.fillWidth: true; Accessible.name: qsTr("Nickname") }
                    AppTextField {
                        id: userField
                        Layout.fillWidth: true
                        placeholderText: nickField.text
                        Accessible.name: qsTr("Username")
                    }
                    AppTextField { id: realNameField; Layout.fillWidth: true; Accessible.name: qsTr("Real name") }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    // A bouncer has none: its networks have
                    ColumnLayout {
                        visible: !(dialog.session !== null && dialog.session.bouncer) || channelsArea.text.length > 0
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.alignment: Qt.AlignTop
                        spacing: 6

                        FieldLabel { text: qsTr("Channels") }
                        AppTextArea {
                            id: channelsArea
                            Layout.fillWidth: true
                            accessibleName: qsTr("Channels")
                            Layout.preferredHeight: 160
                            placeholderText: qsTr("#channel")
                        }
                        Hint {
                            text: qsTr("One per line, joined on connection. Joining or leaving a channel updates the list.")
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.alignment: Qt.AlignTop
                        spacing: 6

                        FieldLabel { text: qsTr("Commands on connect") }
                        AppTextArea {
                            id: commandsArea
                            Layout.fillWidth: true
                            accessibleName: qsTr("Commands on connect")
                            Layout.preferredHeight: 160
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize + 1
                            placeholderText: "msg NickServ IDENTIFY …"
                        }
                        Hint {
                            text: qsTr("One per line, run before joining the channels, e.g. to identify; $me stands for your nick. Messages sent here are neither shown nor logged.")
                        }
                    }
                }

                Button {
                    id: authToggle
                    checkable: true
                    flat: true
                    leftPadding: 0
                    text: (checked ? "▾  " : "▸  ") + qsTr("Authentication")
                    Accessible.name: text.replace(/^[▾▸]\s*/, "")
                    contentItem: Label {
                        text: authToggle.text
                        color: authToggle.hovered ? Theme.text : Theme.textSecondary
                        font.weight: Font.DemiBold
                    }
                    background: null
                }

                GridLayout {
                    visible: authToggle.checked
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
                    FieldLabel { text: qsTr("Client certificate (CertFP)"); Layout.columnSpan: 2 }
                    RowLayout {
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        spacing: 8

                        AppTextField {
                            id: certificateField
                            Layout.fillWidth: true
                            Accessible.name: qsTr("Client certificate (CertFP)")
                            Accessible.description: placeholderText
                            placeholderText: qsTr("None (a PEM file with the certificate and its private key)")
                        }
                        AppButton {
                            compact: true
                            text: qsTr("Choose…")
                            onClicked: certificateFileDialog.open()
                        }
                    }
                    Hint {
                        Layout.columnSpan: 2
                        visible: certificateField.text.trim().length > 0
                        color: dialog.certificateInfo.error ? Theme.error : Theme.textMuted
                        text: dialog.certificateSummary()
                    }
                    Hint {
                        Layout.columnSpan: 2
                        text: Client.keychainName.length > 0
                              ? qsTr("Passwords and commands on connect are kept in %1, not in adIRC.ini.")
                                .arg(Client.keychainName)
                              : qsTr("There is no keychain on this system: passwords and commands on connect "
                                     + "are kept in adIRC.ini, which anyone who can open the file can read.")
                    }
                }

                Button {
                    id: proxyToggle
                    checkable: true
                    flat: true
                    leftPadding: 0
                    text: (checked ? "▾  " : "▸  ") + qsTr("Proxy")
                          + (proxyFields.type === "socks5" ? "  (SOCKS5)" : proxyFields.type === "http" ? "  (HTTP)" : "")
                    Accessible.name: text.replace(/^[▾▸]\s*/, "")
                    contentItem: Label {
                        text: proxyToggle.text
                        color: proxyToggle.hovered ? Theme.text : Theme.textSecondary
                        font.weight: Font.DemiBold
                    }
                    background: null
                }

                ProxyFields {
                    id: proxyFields
                    visible: proxyToggle.checked
                    Layout.fillWidth: true
                }

                Button {
                    id: encodingToggle
                    checkable: true
                    flat: true
                    leftPadding: 0
                    text: (checked ? "▾  " : "▸  ") + qsTr("Encoding")
                          + (encodingBox.currentValue && encodingBox.currentValue !== "UTF-8"
                             ? "  (" + encodingBox.currentValue + ")" : "")
                    Accessible.name: text.replace(/^[▾▸]\s*/, "")
                    contentItem: Label {
                        text: encodingToggle.text
                        color: encodingToggle.hovered ? Theme.text : Theme.textSecondary
                        font.weight: Font.DemiBold
                    }
                    background: null
                }

                ColumnLayout {
                    visible: encodingToggle.checked
                    Layout.fillWidth: true
                    spacing: 6

                    ComboBox {
                        id: encodingBox
                        objectName: "encodingBox"
                        Accessible.name: qsTr("Encoding")
                        Layout.preferredWidth: Math.max(implicitWidth, 320)
                        implicitContentWidthPolicy: ComboBox.WidestText
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            { value: "UTF-8", text: qsTr("UTF-8 (recommended)") },
                            { value: "Windows-1252", text: qsTr("Windows-1252 (Western Europe)") },
                            { value: "ISO-8859-1", text: qsTr("ISO-8859-1 (Latin-1)") },
                            { value: "ISO-8859-15", text: qsTr("ISO-8859-15 (Latin-9, with the euro sign)") }
                        ]
                    }
                    Hint {
                        text: qsTr("For an older network whose users still write in Windows-1252 or Latin-1. A line "
                                   + "in UTF-8 is read as such whatever the choice, another one in this encoding; what "
                                   + "you write goes in it, with ? for a character it does not have. It changes at "
                                   + "once, without reconnecting.")
                    }
                }

                Button {
                    id: ignoreToggle
                    readonly property int count: dialog.splitList(ignoresArea.text, /[\r\n]+/).length
                    checkable: true
                    flat: true
                    leftPadding: 0
                    text: (checked ? "▾  " : "▸  ") + qsTr("Ignored") + (count > 0 ? "  (" + count + ")" : "")
                    Accessible.name: text.replace(/^[▾▸]\s*/, "")
                    contentItem: Label {
                        text: ignoreToggle.text
                        color: ignoreToggle.hovered ? Theme.text : Theme.textSecondary
                        font.weight: Font.DemiBold
                    }
                    background: null
                }

                ColumnLayout {
                    visible: ignoreToggle.checked
                    Layout.fillWidth: true
                    spacing: 6

                    AppTextArea {
                        id: ignoresArea
                        Layout.fillWidth: true
                        accessibleName: qsTr("Ignored")
                        Layout.preferredHeight: 110
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize + 1
                        placeholderText: "*!*@spam.example"
                    }
                    Hint {
                        text: qsTr("One per line: a nick or a mask (nick!user@host, with * and ? as wildcards), then what "
                                   + "to ignore if not all of it: channel private notice ctcp invite dcc. /ignore and "
                                   + "/unignore change the list too.")
                    }
                }

                Item { Layout.preferredHeight: 8 }
            }
        }

        Label {
            visible: dialog.session === null
            Layout.fillWidth: true
            Layout.fillHeight: true
            text: qsTr("No server yet: add one to start.")
            color: Theme.textSecondary
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    footer: Item {
        implicitHeight: footerRow.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        RowLayout {
            id: footerRow
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 20
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            AppButton {
                visible: dialog.session !== null
                compact: true
                text: qsTr("Remove…")
                onClicked: dialog.removeServerRequested(dialog.session)
            }
            AppButton {
                visible: dialog.session !== null
                compact: true
                text: dialog.session && dialog.session.state !== 0 ? qsTr("Disconnect") : qsTr("Connect")
                onClicked: dialog.session.state !== 0 ? Client.disconnectServer(dialog.session)
                                                      : Client.connectServer(dialog.session)
            }

            Item { Layout.fillWidth: true }

            Label {
                visible: dialog.dirty
                text: qsTr("Unsaved changes")
                color: Theme.mention
                font.pixelSize: Theme.smallFontSize
            }
            // On two lines rather than pushing the buttons out (in French)
            Label {
                visible: !dialog.dirty && dialog.reconnectSuggested
                Layout.fillWidth: true
                Layout.maximumWidth: implicitWidth
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                text: qsTr("Saved: reconnect to use the new settings.")
                color: Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
            }
            AppButton {
                visible: !dialog.dirty && dialog.reconnectSuggested
                compact: true
                text: qsTr("Reconnect")
                onClicked: {
                    Client.reconnectServer(dialog.session)
                    dialog.reconnectSuggested = false
                }
            }
            AppButton {
                visible: dialog.dirty
                compact: true
                text: qsTr("Revert")
                onClicked: dialog.load()
            }
            AppButton {
                text: qsTr("Close")
                onClicked: dialog.close()
            }
            AppButton {
                text: qsTr("Save")
                primary: true
                enabled: dialog.dirty && dialog.valid
                onClicked: dialog.save()
            }
        }
    }
}
