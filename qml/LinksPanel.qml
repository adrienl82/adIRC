// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The links posted in the conversation shown, newest first. A click opens
// one in the browser; Show finds it where it was said (in the
// conversation, or here among the lines of the logs around it); Copy puts
// it on the clipboard. The filter keeps the links, senders and messages
// that hold a text.
Rectangle {
    id: root

    signal closeRequested()

    readonly property LinkList links: Client.links
    readonly property Buffer buffer: Client.currentBuffer
    // Its name, or that of its network for the console
    readonly property string bufferName: !buffer ? ""
                                         : buffer.type === Buffer.Server && buffer.session ? buffer.session.name
                                         : buffer.name

    function focusFilter() {
        filterField.forceActiveFocus()
        filterField.selectAll()
    }

    // The link of a row opened in the browser
    function open(row) {
        const item = list.itemAtIndex(row)
        if (!item)
            return
        list.currentIndex = row
        Qt.openUrlExternally(item.link)
    }

    // A link as the list shows it: its host first, the rest muted
    function linkHtml(link) {
        const match = /^([a-z][a-z0-9+.-]*:\/\/)([^\/?#]*)(.*)$/i.exec(link)
        const escape = text => text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
        if (!match)
            return escape(link)
        const web = /^https?:\/\/$/i.test(match[1])
        return (web ? "" : "<span style=\"color:" + Theme.textMuted + "\">" + escape(match[1]) + "</span>")
                + "<b>" + escape(match[2]) + "</b>"
                + "<span style=\"color:" + Theme.textSecondary + "\">" + escape(match[3]) + "</span>"
    }

    // Listed while the panel is shown: those of the conversation shown
    Binding {
        target: root.links
        property: "buffer"
        value: root.visible ? root.buffer : null
    }

    color: Theme.sidebar

    Keys.onEscapePressed: {
        if (root.links.contextOpen) {
            root.links.closeContext()
            list.forceActiveFocus()
        } else {
            root.closeRequested()
        }
    }

    // A small button on the row under the mouse
    component RowButton: AbstractButton {
        id: rowButton
        implicitWidth: rowButtonLabel.implicitWidth + leftPadding + rightPadding
        implicitHeight: rowButtonLabel.implicitHeight + topPadding + bottomPadding
        leftPadding: 8
        rightPadding: 8
        topPadding: 2
        bottomPadding: 2
        focusPolicy: Qt.NoFocus
        hoverEnabled: true

        contentItem: Label {
            id: rowButtonLabel
            text: rowButton.text
            color: rowButton.hovered ? Theme.text : Theme.textSecondary
            font.pixelSize: Theme.smallFontSize
        }
        background: Rectangle {
            radius: 6
            color: rowButton.hovered ? Theme.selection : Theme.surface
            border.color: Theme.border
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 12
            Layout.bottomMargin: 4

            Label {
                Layout.fillWidth: true
                text: qsTr("LINKS")
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }
            ToolButton {
                id: closeButton
                implicitWidth: 26
                implicitHeight: 26
                padding: 0
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close (Esc)")
                Accessible.name: ToolTip.text
                onClicked: root.closeRequested()
                contentItem: Label {
                    text: "×"
                    font.pixelSize: 18
                    color: closeButton.hovered ? Theme.text : Theme.textMuted
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 6
                    color: closeButton.hovered ? Theme.surface : "transparent"
                }
            }
        }

        Label {
            objectName: "linksIntro"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 8
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
            text: {
                if (!root.buffer)
                    return ""
                if (root.links.loading && root.links.total === 0)
                    return qsTr("Loading…")
                const what = root.links.total === 0
                             ? qsTr("No link posted in %1 yet.").arg(root.bufferName)
                             : qsTr("The links posted in %1, newest first. Click one to open it.").arg(root.bufferName)
                return root.links.logged ? what
                                         : what + " " + qsTr("Logs are disabled: only those of the lines here.")
            }
        }

        AppTextField {
            id: filterField
            objectName: "linksFilter"
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 6
            visible: root.links.total > 0 || root.links.filter.length > 0
            placeholderText: qsTr("Filter: a site, a nick, a word")
            text: root.links.filter
            onTextEdited: root.links.filter = text
            onAccepted: root.open(Math.max(list.currentIndex, 0))
            Keys.onEscapePressed: {
                if (text.length > 0) {
                    clear()
                    root.links.filter = ""
                } else {
                    root.closeRequested()
                }
            }
            Keys.onDownPressed: {
                list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
                list.forceActiveFocus()
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.links.contextOpen ? 1 : 0

            ListView {
                id: list
                objectName: "linksList"
                clip: true
                model: root.links.results
                currentIndex: -1
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                Keys.onDownPressed: currentIndex = Math.min(currentIndex + 1, count - 1)
                Keys.onUpPressed: {
                    if (currentIndex <= 0)
                        filterField.forceActiveFocus()
                    else
                        currentIndex = currentIndex - 1
                }
                Keys.onReturnPressed: root.open(currentIndex)
                Keys.onEnterPressed: root.open(currentIndex)

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 32
                    visible: list.count === 0 && root.links.filter.length > 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.textMuted
                    text: qsTr("No link matches %1.").arg(root.links.filter)
                }

                delegate: ItemDelegate {
                    id: row

                    required property int index
                    required property string link
                    required property string sender
                    required property string senderColor
                    required property string timeText

                    width: ListView.view.width
                    leftInset: 6
                    rightInset: 6
                    leftPadding: 16
                    rightPadding: 10
                    topPadding: 7
                    bottomPadding: 7
                    focusPolicy: Qt.NoFocus
                    hoverEnabled: true

                    ToolTip.visible: hovered && !showButton.hovered && !copyButton.hovered
                    ToolTip.delay: 700
                    ToolTip.text: row.link
                    Accessible.name: row.link + ", " + row.sender + ", " + row.timeText

                    onClicked: root.open(index)

                    background: Rectangle {
                        radius: 6
                        color: row.ListView.isCurrentItem ? Theme.selection : row.hovered ? Theme.hover : "transparent"
                    }

                    contentItem: RowLayout {
                        spacing: 6

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                objectName: "linkText"
                                Layout.fillWidth: true
                                text: root.linkHtml(row.link)
                                textFormat: Text.StyledText
                                elide: Text.ElideRight
                                color: Theme.link
                            }
                            Label {
                                Layout.fillWidth: true
                                text: "<span style=\"color:" + AppSettings.nickColor(row.senderColor) + "\">"
                                      + row.sender.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</span>  ·  "
                                      + row.timeText
                                textFormat: Text.StyledText
                                elide: Text.ElideRight
                                color: Theme.textMuted
                                font.pixelSize: Theme.smallFontSize
                            }
                        }
                        RowButton {
                            id: showButton
                            objectName: "showLinkButton"
                            visible: row.hovered || row.ListView.isCurrentItem
                            text: qsTr("Show")
                            onClicked: {
                                list.currentIndex = row.index
                                root.links.show(row.index)
                            }
                        }
                        RowButton {
                            id: copyButton
                            objectName: "copyLinkButton"
                            visible: row.hovered || row.ListView.isCurrentItem
                            text: qsTr("Copy")
                            onClicked: Client.copyText(row.link)
                        }
                    }
                }
            }

            LogContext {
                lines: root.links.context
                row: root.links.contextRow
                title: root.links.contextTitle
                backText: qsTr("‹ Links")
                onBackRequested: {
                    root.links.closeContext()
                    list.forceActiveFocus()
                }
                onOpenRequested: root.links.openConversation(list.currentIndex)
            }
        }
    }
}
