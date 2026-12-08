// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// Log search: the results, then the conversation around the chosen one
Rectangle {
    id: root

    signal closeRequested()

    readonly property LogSearch search: Client.logSearch
    readonly property bool searchFocused: field.activeFocus
    property int selected: 0

    function focusSearch() {
        field.text = search.text
        field.forceActiveFocus()
        field.selectAll()
    }

    function choose(row) {
        if (row < 0 || row >= search.results.count)
            return
        selected = row
        search.showContext(row)
    }

    color: Theme.sidebar

    Connections {
        target: root.search
        function onBusyChanged() {
            if (!root.search.busy)
                root.selected = 0
        }
    }

    component ScopeChip: AbstractButton {
        id: chip

        property bool selected: false

        width: Math.min(implicitWidth, 170)
        implicitWidth: chipLabel.implicitWidth + leftPadding + rightPadding
        implicitHeight: 26
        leftPadding: 10
        rightPadding: 10

        contentItem: Label {
            id: chipLabel
            text: chip.text
            elide: Text.ElideRight
            font.pixelSize: Theme.smallFontSize
            color: chip.selected ? Theme.accentText : Theme.textSecondary
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 13
            color: chip.selected ? Theme.accent : chip.hovered ? Theme.surface : "transparent"
            border.color: chip.selected ? Theme.accent : Theme.border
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
            Layout.bottomMargin: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("SEARCH THE LOGS")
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

        AppTextField {
            id: field
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            enabled: root.search.available
            placeholderText: qsTr("Words, \"exact phrase\", from:nick")
            onTextEdited: root.search.text = text
            onAccepted: root.choose(root.selected)
            Keys.onEscapePressed: root.search.contextOpen ? root.search.closeContext() : root.closeRequested()
            Keys.onDownPressed: root.selected = Math.min(root.selected + 1, root.search.results.count - 1)
            Keys.onUpPressed: root.selected = Math.max(root.selected - 1, 0)
        }

        Flow {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.topMargin: 10
            spacing: 6

            ScopeChip {
                visible: root.search.bufferLabel.length > 0
                text: root.search.bufferLabel
                selected: root.search.scope === LogSearch.ThisBuffer
                onClicked: root.search.scope = LogSearch.ThisBuffer
            }
            ScopeChip {
                visible: root.search.networkLabel.length > 0 && root.search.networkLabel !== root.search.bufferLabel
                text: root.search.networkLabel
                selected: root.search.scope === LogSearch.ThisNetwork
                onClicked: root.search.scope = LogSearch.ThisNetwork
            }
            ScopeChip {
                text: qsTr("Everywhere")
                selected: root.search.scope === LogSearch.AllNetworks
                onClicked: root.search.scope = LogSearch.AllNetworks
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 10
            Layout.bottomMargin: 6
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.Wrap
            text: {
                const count = root.search.results.count
                if (!root.search.available)
                    return qsTr("Logs are disabled (logging/enabled in the settings).")
                if (root.search.busy)
                    return qsTr("Searching…")
                if (!root.search.searched)
                    return root.search.fullText ? qsTr("Accents and case are ignored, the last word can be incomplete.")
                                                : qsTr("Type to search the logs.")
                if (count === 0)
                    return qsTr("No results.")
                if (count >= 200)
                    return qsTr("The 200 most recent results")
                return count === 1 ? qsTr("1 result") : qsTr("%1 results").arg(count)
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.search.contextOpen ? 1 : 0

            ListView {
                id: results
                clip: true
                model: root.search.results
                currentIndex: root.selected
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

                delegate: LogHit {
                    selected: index === root.selected
                    showNetwork: root.search.scope === LogSearch.AllNetworks
                    onClicked: root.choose(index)
                }
            }

            LogContext {
                lines: root.search.context
                row: root.search.contextRow
                title: root.search.contextTitle
                backText: qsTr("‹ Results")
                onBackRequested: root.search.closeContext()
                onOpenRequested: root.search.openResult(root.selected)
            }
        }
    }
}
