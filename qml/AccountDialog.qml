// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// An account created on the network: with IRCv3 draft/account-registration
// (REGISTER, then VERIFY with the code sent by e-mail when the network wants
// it), else with NickServ (REGISTER <password> <email>, its answers shown).
// Once created, adIRC signs in to it from now on (SASL).
Dialog {
    id: dialog

    property IrcSession session: null
    // What the server offers (IrcSession::accountRegistration)
    property var offer: ({})
    // "form", "waiting", "verify", "service" (NickServ answers), "done"
    property string step: "form"
    property string error: ""
    property string account: ""
    property var serviceAnswers: []

    readonly property bool byService: offer.connected === true && offer.cap !== true
    readonly property int minPassword: offer.minPassword || 8
    readonly property bool valid: (offer.customAccountName !== true || accountField.text.trim().length > 0)
                                  && passwordField.text.length >= minPassword
                                  && passwordField.text === confirmField.text
                                  && !(byService && passwordField.text.indexOf(" ") >= 0)
                                  && (!emailNeeded || emailField.text.trim().indexOf("@") > 0)
    // NickServ, as Libera.Chat has it, asks for an address
    readonly property bool emailNeeded: offer.emailRequired === true || byService

    function openFor(target) {
        session = target
        offer = target ? target.accountRegistration() : {}
        step = "form"
        error = ""
        account = ""
        serviceAnswers = []
        accountField.text = offer.nick || ""
        emailField.text = ""
        passwordField.text = ""
        confirmField.text = ""
        codeField.text = ""
        open()
    }

    function submit() {
        if (step === "verify") {
            if (codeField.text.trim().length === 0)
                return
            error = ""
            step = "waiting"
            session.verifyAccount(account, codeField.text)
            return
        }
        if (!valid || !session || !session.connected)
            return
        error = ""
        account = offer.customAccountName === true ? accountField.text.trim() : (offer.nick || "")
        step = byService ? "service" : "waiting"
        session.registerAccount(offer.customAccountName === true ? account : "", emailField.text.trim(),
                                passwordField.text)
    }

    // Signed in to it from now on
    function useIt() {
        Client.useAccount(session, account, passwordField.text)
        step = "done"
    }

    function failure(code, text) {
        switch (code) {
        case "ACCOUNT_EXISTS": return qsTr("This account already exists: choose another nickname, or sign in to it in Servers and channels.")
        case "WEAK_PASSWORD":
        case "UNACCEPTABLE_PASSWORD": return qsTr("The network refuses this password: %1").arg(text)
        case "INVALID_EMAIL":
        case "UNACCEPTABLE_EMAIL": return qsTr("The network refuses this address: %1").arg(text)
        case "INVALID_CODE": return qsTr("This code is wrong, or too old: %1").arg(text)
        default: return text
        }
    }

    Connections {
        target: dialog.session
        function onRegistrationAnswered(state, account, code, text) {
            if (!dialog.visible)
                return
            if (state === "success") {
                dialog.account = account
                dialog.useIt()
            } else if (state === "verify") {
                dialog.account = account
                dialog.error = ""
                dialog.verifyText = text
                dialog.step = "verify"
            } else if (state === "failed") {
                dialog.error = dialog.failure(code, text)
                dialog.step = dialog.step === "waiting" && codeField.text.length > 0 ? "verify" : "form"
            } else if (state === "service") {
                dialog.serviceAnswers = dialog.serviceAnswers.concat([text])
            }
        }
        function onStateChanged() {
            if (dialog.visible && dialog.session && !dialog.session.connected && dialog.step !== "done") {
                dialog.error = qsTr("The connection to the network was lost.")
                dialog.step = "form"
            }
        }
    }
    property string verifyText: ""

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Math.max(480, buttons.implicitWidth + 48), parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 8
    onOpened: (offer.customAccountName === true ? accountField : (emailNeeded ? emailField : passwordField)).forceActiveFocus()
    onSessionChanged: if (!session && visible) close()
    // The password does not stay in the window
    onClosed: {
        passwordField.text = ""
        confirmField.text = ""
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Create an account on %1").arg(dialog.session ? dialog.session.name : "")
        textFormat: Text.PlainText
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        elide: Text.ElideRight
        padding: 24
        bottomPadding: 4
    }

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
            component Hint: Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
            }

            Hint {
                visible: dialog.step === "form"
                text: dialog.offer.connected !== true
                      ? qsTr("Connect to the network first.")
                      : dialog.byService
                        ? qsTr("The account is created by NickServ, for your nickname %1. The network may send you an e-mail with a command to confirm the address.").arg(dialog.offer.nick || "")
                        : qsTr("An account keeps your nickname for you, and lets you in where the network asks for one. adIRC signs in to it from now on.")
            }

            FieldLabel { text: qsTr("Account"); visible: dialog.step === "form" }
            AppTextField {
                id: accountField
                Layout.fillWidth: true
                visible: dialog.step === "form"
                // Its name is the nickname, unless the network allows another
                enabled: dialog.offer.customAccountName === true
                Accessible.name: qsTr("Account")
                onAccepted: dialog.submit()
            }

            FieldLabel {
                visible: dialog.step === "form"
                text: dialog.emailNeeded ? qsTr("E-mail address") : qsTr("E-mail address (optional)")
            }
            AppTextField {
                id: emailField
                objectName: "accountEmail"
                Layout.fillWidth: true
                visible: dialog.step === "form"
                inputMethodHints: Qt.ImhEmailCharactersOnly
                Accessible.name: qsTr("E-mail address")
                onAccepted: dialog.submit()
            }

            FieldLabel { text: qsTr("Password"); visible: dialog.step === "form" }
            PasswordField {
                id: passwordField
                objectName: "accountPassword"
                Layout.fillWidth: true
                visible: dialog.step === "form"
                Accessible.name: qsTr("Password")
                onAccepted: dialog.submit()
            }
            FieldLabel { text: qsTr("Password again"); visible: dialog.step === "form" }
            PasswordField {
                id: confirmField
                objectName: "accountConfirm"
                Layout.fillWidth: true
                visible: dialog.step === "form"
                Accessible.name: qsTr("Password again")
                onAccepted: dialog.submit()
            }
            Hint {
                visible: dialog.step === "form" && passwordField.text.length > 0
                text: passwordField.text.length < dialog.minPassword
                      ? qsTr("At least %1 characters.").arg(dialog.minPassword)
                      : dialog.byService && passwordField.text.indexOf(" ") >= 0
                        ? qsTr("NickServ takes a password without spaces.")
                        : passwordField.text !== confirmField.text ? qsTr("The two passwords differ.") : ""
            }

            // A code to give (e-mail, captcha...)
            Hint {
                visible: dialog.step === "verify"
                text: dialog.verifyText
            }
            FieldLabel { text: qsTr("Code"); visible: dialog.step === "verify" }
            AppTextField {
                id: codeField
                objectName: "accountCode"
                Layout.fillWidth: true
                visible: dialog.step === "verify"
                Accessible.name: qsTr("Code")
                onAccepted: dialog.submit()
            }

            // NickServ's answers
            Repeater {
                model: dialog.step === "service" ? dialog.serviceAnswers : []
                delegate: Label {
                    required property string modelData
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    color: Theme.text
                    text: qsTr("NickServ: %1").arg(modelData)
                }
            }
            Hint {
                visible: dialog.step === "service"
                text: dialog.serviceAnswers.length === 0
                      ? qsTr("Waiting for NickServ…")
                      : qsTr("If NickServ says the account was created, adIRC can sign in to it from now on. If it sent you an e-mail, run the command it gives first.")
            }

            Label {
                Layout.fillWidth: true
                visible: dialog.step === "done"
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                color: Theme.text
                text: qsTr("The account %1 is created: adIRC signs in to it from now on (Servers and channels › Authentication).").arg(dialog.account)
            }

            Label {
                Layout.fillWidth: true
                visible: dialog.step === "waiting" || dialog.error.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: dialog.step === "waiting" ? Theme.textMuted : Theme.error
                text: dialog.step === "waiting" ? qsTr("Waiting for the network…") : dialog.error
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
                text: dialog.step === "done" ? qsTr("Close") : qsTr("Cancel")
                onClicked: dialog.close()
            }
            AppButton {
                visible: dialog.step === "form" || dialog.step === "verify"
                text: dialog.step === "verify" ? qsTr("Verify") : qsTr("Create the account")
                primary: true
                enabled: dialog.step === "verify" ? codeField.text.trim().length > 0
                                                  : dialog.valid && dialog.session !== null && dialog.session.connected
                onClicked: dialog.submit()
            }
            AppButton {
                visible: dialog.step === "service" && dialog.serviceAnswers.length > 0
                text: qsTr("Sign in to it from now on")
                primary: true
                onClicked: dialog.useIt()
            }
        }
    }
}
