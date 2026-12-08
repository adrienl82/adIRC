// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// A proxy between adIRC and a server (IrcConnection::Settings::Proxy): its
// kind, its address, and the account it may ask for
ColumnLayout {
    id: fields

    // "" (none), "socks5" or "http"
    property string type: ""
    // An address to go with the kind chosen
    readonly property bool valid: type === "" || hostField.text.trim().length > 0
    readonly property int defaultPort: type === "http" ? 8080 : 1080

    spacing: 6

    // As ClientController reads them: nothing kept without a proxy
    function values() {
        const used = type !== ""
        return {
            proxyType: type,
            proxyHost: used ? hostField.text.trim() : "",
            proxyPort: used ? (parseInt(portField.text) || defaultPort) : 0,
            proxyUser: used ? userField.text.trim() : "",
            proxyPassword: used ? passwordField.text : ""
        }
    }

    function load(c) {
        type = c.proxyType || ""
        hostField.text = c.proxyHost || ""
        portField.text = c.proxyPort ? String(c.proxyPort) : ""
        userField.text = c.proxyUser || ""
        passwordField.text = c.proxyPassword || ""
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

    component TypeChoice: RadioButton {
        id: choice
        required property string value
        autoExclusive: false
        checked: fields.type === value
        leftPadding: 0
        onClicked: {
            fields.type = value
            checked = Qt.binding(() => fields.type === choice.value)
        }
        indicator: Rectangle {
            x: choice.leftPadding
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 18
            implicitHeight: 18
            radius: 9
            color: "transparent"
            border.width: 2
            border.color: choice.checked ? Theme.accent : Theme.border

            Rectangle {
                anchors.centerIn: parent
                width: 8
                height: 8
                radius: 4
                color: Theme.accent
                visible: choice.checked
            }
        }
        contentItem: Label {
            text: choice.text
            color: Theme.text
            leftPadding: choice.indicator.width + 10
            verticalAlignment: Text.AlignVCenter
        }
    }

    RowLayout {
        spacing: 20

        TypeChoice { objectName: "proxyNone"; value: ""; text: qsTr("None") }
        TypeChoice { objectName: "proxySocks5"; value: "socks5"; text: "SOCKS5" }
        TypeChoice { objectName: "proxyHttp"; value: "http"; text: "HTTP" }
    }

    GridLayout {
        visible: fields.type !== ""
        Layout.fillWidth: true
        columns: 2
        columnSpacing: 10
        rowSpacing: 6

        FieldLabel { text: qsTr("Proxy") }
        FieldLabel { text: qsTr("Port") }
        AppTextField {
            id: hostField
            objectName: "proxyHost"
            Layout.fillWidth: true
            Accessible.name: qsTr("Proxy")
            placeholderText: "127.0.0.1"
        }
        AppTextField {
            id: portField
            objectName: "proxyPort"
            Layout.preferredWidth: 160
            Accessible.name: qsTr("Port")
            placeholderText: String(fields.defaultPort)
            validator: IntValidator { bottom: 1; top: 65535 }
        }
        FieldLabel { text: qsTr("Account") }
        FieldLabel { text: qsTr("Password") }
        AppTextField {
            id: userField
            objectName: "proxyUser"
            Layout.fillWidth: true
            Accessible.name: qsTr("Account")
            placeholderText: qsTr("If it asks for one")
        }
        PasswordField {
            id: passwordField
            objectName: "proxyPassword"
            Layout.preferredWidth: 160
            Accessible.name: qsTr("Password")
        }
    }

    Hint {
        text: fields.type === "" ? qsTr("adIRC connects to the server directly.")
            : (fields.type === "socks5"
               ? qsTr("The proxy finds the server by its name: adIRC asks no DNS server of its own. For Tor: "
                      + "127.0.0.1, port 9050.")
               : qsTr("The proxy must let adIRC through to the server's port (CONNECT)."))
              + " " + qsTr("Without its address, adIRC does not connect. Transfers and direct chats (DCC) do "
                           + "not go through it.")
    }
}
