// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The certificate of a server cannot be verified: the user looks at it, and
// trusts it or not. Servers refused meanwhile wait their turn.
Dialog {
    id: dialog

    property IrcSession session: null
    // session.rejectedCertificate, as it was when shown
    property var info: ({})
    property var waiting: []

    function review(target) {
        if (!target || Object.keys(target.rejectedCertificate).length === 0)
            return
        if (visible) {
            if (target === session)
                info = target.rejectedCertificate
            else if (waiting.indexOf(target) < 0)
                waiting = waiting.concat([target])
            return
        }
        session = target
        info = target.rejectedCertificate
        open()
    }

    function next() {
        while (waiting.length > 0) {
            const target = waiting[0]
            waiting = waiting.slice(1)
            // Unless it was removed, trusted or connected meanwhile
            const sessions = Client.sessions
            for (let i = 0; i < sessions.length; ++i) {
                if (sessions[i] === target && Object.keys(target.rejectedCertificate).length > 0) {
                    review(target)
                    return
                }
            }
        }
    }

    function party(name, organization) {
        if (name && organization && name !== organization)
            return name + " (" + organization + ")"
        return name || organization || qsTr("(no name)")
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(580, parent.width - 40)
    modal: true
    focus: true
    padding: 24
    topPadding: 4
    closePolicy: Popup.CloseOnEscape

    onClosed: Qt.callLater(next)

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Untrusted certificate")
        color: Theme.text
        font.pixelSize: 17
        font.weight: Font.DemiBold
        elide: Text.ElideRight
        padding: 24
        bottomPadding: 8
    }

    component Field: Label {
        Layout.alignment: Qt.AlignTop
        color: Theme.textSecondary
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.DemiBold
        topPadding: 1
    }

    component Value: Label {
        Layout.fillWidth: true
        color: Theme.text
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }

    contentItem: ColumnLayout {
        spacing: 12

        Label {
            Layout.fillWidth: true
            color: Theme.textSecondary
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTr("The certificate of %1 cannot be verified, so adIRC did not connect:")
                  .arg((dialog.info.host || "") + ":" + (dialog.info.port || ""))
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Repeater {
                model: dialog.info.errors || []

                Label {
                    required property string modelData

                    Layout.fillWidth: true
                    color: Theme.error
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: "•  " + modelData
                }
            }
        }

        // Not the certificate trusted before
        Rectangle {
            visible: !!dialog.info.changed
            Layout.fillWidth: true
            implicitHeight: changedNotice.implicitHeight + 20
            radius: 8
            color: Theme.surface
            border.color: Theme.error

            Label {
                id: changedNotice

                anchors.fill: parent
                anchors.margins: 10
                color: Theme.error
                wrapMode: Text.Wrap
                text: qsTr("It is not the certificate you trusted for this server. It may have been renewed, "
                           + "but someone may also be intercepting the connection: trust it only if you know "
                           + "why it changed.")
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 16
            rowSpacing: 7

            Field { text: qsTr("Issued to") }
            Value { text: dialog.party(dialog.info.subject, dialog.info.subjectOrganization) }

            Field { text: qsTr("Issued by") }
            Value {
                text: dialog.info.selfSigned ? qsTr("Itself (self-signed)")
                                             : dialog.party(dialog.info.issuer, dialog.info.issuerOrganization)
            }

            Field {
                visible: hostNames.visible
                text: qsTr("For")
            }
            Value {
                id: hostNames
                visible: text.length > 0
                text: (dialog.info.names || []).join(", ")
            }

            Field { text: qsTr("Valid") }
            Value {
                color: dialog.info.expired || dialog.info.notYetValid ? Theme.error : Theme.text
                text: qsTr("From %1 to %2").arg(dialog.info.validFrom || "?").arg(dialog.info.validUntil || "?")
                      + (dialog.info.expired ? "  " + qsTr("(expired)")
                                             : dialog.info.notYetValid ? "  " + qsTr("(not yet valid)") : "")
            }

            Field { text: qsTr("Fingerprint") }
            TextEdit {
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                color: Theme.text
                selectionColor: Theme.accent
                selectedTextColor: Theme.accentText
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize + 1
                text: dialog.info.fingerprintText || ""
            }
        }

        Label {
            Layout.fillWidth: true
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
            text: qsTr("Trust it only if you expect it: a server of your own, or a network that publishes this "
                       + "fingerprint (SHA-256). adIRC will then accept this very certificate for this server, "
                       + "not any other that cannot be verified.")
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
                text: qsTr("Trust and connect")
                primary: !dialog.info.changed
                danger: !!dialog.info.changed
                onClicked: {
                    const target = dialog.session
                    const fingerprint = dialog.info.fingerprint
                    dialog.close()
                    Client.trustCertificate(target, fingerprint)
                }
            }
        }
    }
}
