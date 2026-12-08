// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import AdIrc

// A conversation of the logs written to a file (Client.exporter): which one,
// over which days, as text or as a web page.
Dialog {
    id: dialog
    objectName: "exportDialog"

    readonly property ConversationExport exporter: Client.exporter
    // The last file written: { ok, lines, path, error }, null before
    property var written: null

    // Opened on this channel or conversation (none: the one chosen before)
    function openFor(buffer) {
        written = null
        if (buffer && buffer.session && (buffer.type === Buffer.Channel || buffer.type === Buffer.Query))
            exporter.load(buffer.session.logKey, buffer.name)
        else
            exporter.load()
        open()
    }

    function chooseFile() {
        fileDialog.currentFolder = exporter.folder
        fileDialog.selectedFile = exporter.suggestedFile
        fileDialog.open()
    }

    // How many lines, over which days
    function summary() {
        if (exporter.current < 0)
            return ""
        if (!exporter.datesValid)
            return qsTr("Write the days as %1, the first one before the last.")
                   .arg(Qt.formatDate(new Date(), "yyyy-MM-dd"))
        if (!exporter.counted)
            return qsTr("Counting the lines…")
        if (exporter.lines === 0)
            return qsTr("Nothing to export over these days.")
        const first = exporter.dateText(exporter.first)
        const last = exporter.dateText(exporter.last)
        if (exporter.lines === 1)
            return qsTr("One line, on %1.").arg(first)
        if (first === last)
            return qsTr("%1 lines, on %2.").arg(exporter.lines.toLocaleString(Qt.locale(), "f", 0)).arg(first)
        return qsTr("%1 lines, from %2 to %3.").arg(exporter.lines.toLocaleString(Qt.locale(), "f", 0))
                                                .arg(first).arg(last)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    // The keys move in the list of the conversations
    onOpened: conversationBox.forceActiveFocus()

    Connections {
        target: dialog.exporter
        function onFinished(ok, lines, path, error) {
            dialog.written = { ok: ok, lines: lines, path: path, error: error }
        }
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    // One of the values of exporter[setting]
    component Choice: RadioButton {
        id: choice
        required property string setting
        required property var value
        autoExclusive: false
        checked: dialog.exporter[setting] === value
        leftPadding: 0
        onClicked: {
            dialog.exporter[setting] = value
            checked = Qt.binding(() => dialog.exporter[choice.setting] === choice.value)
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
            color: choice.enabled ? Theme.text : Theme.textMuted
            leftPadding: choice.indicator.width + 10
            verticalAlignment: Text.AlignVCenter
        }
    }

    component FieldLabel: Label {
        color: Theme.textSecondary
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.DemiBold
    }

    header: ColumnLayout {
        spacing: 6

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: qsTr("Export a conversation")
            color: Theme.text
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 14
            text: qsTr("Its logs written to a file: as text, or as a web page to open in a browser.")
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.border
        }
    }

    contentItem: ColumnLayout {
        spacing: 8

        Item { Layout.preferredHeight: 10 }

        FieldLabel {
            Layout.leftMargin: 24
            text: qsTr("Conversation")
        }
        ComboBox {
            id: conversationBox
            objectName: "exportConversation"
            Accessible.description: qsTr("Conversation")
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            visible: count > 0
            model: dialog.exporter.conversations
            textRole: "label"
            currentIndex: dialog.exporter.current
            onActivated: index => dialog.exporter.current = index
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            visible: conversationBox.count === 0
            text: dialog.exporter.loading ? qsTr("Reading the logs…")
                                          : qsTr("No conversation logged yet.")
            color: Theme.textMuted
            wrapMode: Text.Wrap
        }

        FieldLabel {
            Layout.leftMargin: 24
            Layout.topMargin: 6
            text: qsTr("Days")
        }
        ComboBox {
            id: periodBox
            objectName: "exportPeriod"
            Accessible.description: qsTr("Days")
            Layout.leftMargin: 24
            Layout.preferredWidth: Math.max(implicitWidth, 220)
            implicitContentWidthPolicy: ComboBox.WidestText
            // In the order of ConversationExport.Period
            model: [qsTr("All of them"), qsTr("Today"), qsTr("The last 7 days"), qsTr("The last 30 days"),
                    qsTr("From one day to another")]
            currentIndex: dialog.exporter.period
            onActivated: index => dialog.exporter.period = index
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            visible: dialog.exporter.period === ConversationExport.Dates
            spacing: 10

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Label {
                    text: qsTr("First day")
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                }
                AppTextField {
                    objectName: "exportFrom"
                    Accessible.name: qsTr("First day")
                    Accessible.description: placeholderText
                    Layout.fillWidth: true
                    placeholderText: qsTr("The first one logged")
                    text: dialog.exporter.from
                    inputMethodHints: Qt.ImhDate
                    onTextEdited: dialog.exporter.from = text
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Label {
                    text: qsTr("Last day")
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                }
                AppTextField {
                    objectName: "exportTo"
                    Accessible.name: qsTr("Last day")
                    Accessible.description: placeholderText
                    Layout.fillWidth: true
                    placeholderText: qsTr("The last one logged")
                    text: dialog.exporter.to
                    inputMethodHints: Qt.ImhDate
                    onTextEdited: dialog.exporter.to = text
                }
            }
        }

        FieldLabel {
            Layout.leftMargin: 24
            Layout.topMargin: 6
            text: qsTr("Format")
        }
        RowLayout {
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            spacing: 24

            Choice {
                setting: "format"
                value: ConversationExport.Text
                text: qsTr("Text")
            }
            Choice {
                setting: "format"
                value: ConversationExport.Html
                text: qsTr("Web page (HTML)")
            }
        }
        AppSwitch {
            objectName: "exportArrivals"
            Layout.leftMargin: 24
            Layout.topMargin: 6
            text: qsTr("Arrivals, departures and nick changes")
            checked: dialog.exporter.arrivals
            onToggled: {
                dialog.exporter.arrivals = checked
                checked = Qt.binding(() => dialog.exporter.arrivals)
            }
        }

        Label {
            objectName: "exportSummary"
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.topMargin: 6
            Layout.bottomMargin: 16
            text: dialog.summary()
            color: dialog.exporter.datesValid ? Theme.textSecondary : Theme.error
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
        }
    }

    footer: Item {
        implicitHeight: footerColumn.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        ColumnLayout {
            id: footerColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 24
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            Label {
                objectName: "exportResult"
                Layout.fillWidth: true
                visible: text.length > 0
                text: dialog.exporter.busy ? qsTr("Writing the file…")
                      : dialog.written === null ? ""
                      : !dialog.written.ok ? qsTr("The file could not be written: %1").arg(dialog.written.error)
                      : dialog.written.lines === 1 ? qsTr("One line written to %1.").arg(dialog.written.path)
                      : qsTr("%1 lines written to %2.").arg(dialog.written.lines.toLocaleString(Qt.locale(), "f", 0))
                                                         .arg(dialog.written.path)
                color: dialog.written !== null && !dialog.written.ok && !dialog.exporter.busy ? Theme.error
                                                                                              : Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.WrapAnywhere
            }
            RowLayout {
                spacing: 10

                AppButton {
                    compact: true
                    visible: dialog.written !== null && dialog.written.ok && !dialog.exporter.busy
                    text: qsTr("Show in folder")
                    onClicked: dialog.exporter.showInFolder(dialog.written.path)
                }
                Item { Layout.fillWidth: true }
                AppButton {
                    compact: true
                    text: qsTr("Close")
                    onClicked: dialog.close()
                }
                AppButton {
                    objectName: "exportButton"
                    compact: true
                    primary: true
                    enabled: dialog.exporter.current >= 0 && dialog.exporter.counted && dialog.exporter.lines > 0
                             && !dialog.exporter.busy
                    text: qsTr("Export…")
                    onClicked: dialog.chooseFile()
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Export the conversation")
        fileMode: FileDialog.SaveFile
        defaultSuffix: dialog.exporter.format === ConversationExport.Html ? "html" : "txt"
        nameFilters: dialog.exporter.format === ConversationExport.Html ? [qsTr("Web pages (*.html *.htm)")]
                                                                       : [qsTr("Text files (*.txt)")]
        onAccepted: {
            dialog.written = null
            dialog.exporter.exportTo(selectedFile, AppSettings.view.timeFormat)
        }
    }
}
