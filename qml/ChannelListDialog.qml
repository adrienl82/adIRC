// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The channels of a network (LIST): search them, sort them, join them
Dialog {
    id: dialog

    property IrcSession session: null
    readonly property ChannelListModel channels: session ? session.channelList : null
    readonly property bool online: session !== null && session.connected
    readonly property bool loading: channels !== null && channels.loading

    readonly property int nameWidth: 230
    readonly property int usersWidth: 76

    function openFor(target) {
        session = target
        open()
        // The list is kept: it is asked for the first time only
        if (channels && channels.total === 0 && !channels.loading)
            refresh()
    }

    function refresh() {
        if (online && !loading)
            session.requestChannelList("")
    }

    function join(row) {
        const name = shown.nameAt(row)
        if (name.length > 0 && online)
            Client.runCommand(session.serverBuffer, "/join " + name)
    }

    function number(n) {
        return Number(n).toLocaleString(Qt.locale(), "f", 0)
    }

    function sortBy(key) {
        if (shown.sortKey === key) {
            shown.ascending = !shown.ascending
        } else {
            shown.sortKey = key
            // The most users first, names from A
            shown.ascending = key === ChannelListFilter.ByName
        }
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(900, parent.width - 40)
    height: Math.min(660, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    onOpened: {
        filterField.forceActiveFocus()
        filterField.selectAll()
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: dialog.session ? qsTr("Channels of %1").arg(dialog.session.name) : qsTr("Channels")
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        padding: 24
        bottomPadding: 12
    }

    ChannelListFilter {
        id: shown
        channels: dialog.channels
    }

    // The search waits for a pause in the typing: the list can be long
    Timer {
        id: searchDelay
        interval: 200
        onTriggered: dialog.search()
    }

    function search() {
        searchDelay.stop()
        shown.text = filterField.text
        shown.minUsers = parseInt(minField.text) || 0
    }

    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 12
            spacing: 10

            AppTextField {
                id: filterField
                Layout.fillWidth: true
                placeholderText: qsTr("Search the names and topics")
                onTextEdited: searchDelay.restart()
                onAccepted: {
                    dialog.search()
                    dialog.join(list.currentIndex)
                }
                Keys.onDownPressed: list.incrementCurrentIndex()
                Keys.onUpPressed: list.decrementCurrentIndex()
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp) {
                        const page = Math.max(1, Math.floor(list.height / 34) - 1)
                        list.currentIndex = Math.max(0, Math.min(list.count - 1,
                            list.currentIndex + (event.key === Qt.Key_PageDown ? page : -page)))
                        event.accepted = true
                    }
                }
            }
            Label {
                text: qsTr("At least")
                color: Theme.textSecondary
            }
            AppTextField {
                id: minField
                Layout.preferredWidth: 72
                Accessible.name: qsTr("At least") + " … " + qsTr("users")
                horizontalAlignment: Text.AlignRight
                placeholderText: "0"
                inputMethodHints: Qt.ImhDigitsOnly
                validator: IntValidator { bottom: 0; top: 9999999 }
                onTextEdited: searchDelay.restart()
                onAccepted: dialog.search()
            }
            Label {
                text: qsTr("users")
                color: Theme.textSecondary
            }
            AppButton {
                compact: true
                text: qsTr("Refresh")
                enabled: dialog.online && !dialog.loading
                onClicked: dialog.refresh()
            }
        }

        // The columns, which sort the list
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 30
            color: Theme.sidebar

            // An inline component does not see the ids of this file
            component ColumnTitle: Label {
                id: title
                property bool sortable: false
                property bool sorted: false
                signal clicked()
                color: sorted ? Theme.text : Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
                verticalAlignment: Text.AlignVCenter
                MouseArea {
                    anchors.fill: parent
                    enabled: title.sortable
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: title.clicked()
                }
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 0
                anchors.rightMargin: 12
                spacing: 12

                ColumnTitle {
                    Layout.preferredWidth: dialog.nameWidth
                    Layout.leftMargin: 12
                    Layout.fillHeight: true
                    sortable: true
                    sorted: shown.sortKey === ChannelListFilter.ByName
                    text: qsTr("Channel") + (sorted ? (shown.ascending ? "  ▲" : "  ▼") : "")
                    onClicked: dialog.sortBy(ChannelListFilter.ByName)
                }
                ColumnTitle {
                    Layout.preferredWidth: dialog.usersWidth
                    Layout.fillHeight: true
                    horizontalAlignment: Text.AlignRight
                    sortable: true
                    sorted: shown.sortKey === ChannelListFilter.ByUsers
                    text: (sorted ? (shown.ascending ? "▲  " : "▼  ") : "") + qsTr("Users")
                    onClicked: dialog.sortBy(ChannelListFilter.ByUsers)
                }
                ColumnTitle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    text: qsTr("Topic")
                }
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.channels ? shown : null
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            keyNavigationEnabled: true
            ScrollBar.vertical: ScrollBar {}

            onCountChanged: if (currentIndex < 0 && count > 0) currentIndex = 0
            // To a screen reader: the channel the arrows are on, while the
            // focus stays in the field
            onCurrentIndexChanged: if (filterField.activeFocus && currentItem)
                                       filterField.Accessible.announce(currentItem.Accessible.name)

            delegate: ItemDelegate {
                id: row
                required property int index
                required property string name
                required property int users
                required property string topic
                required property bool joined

                width: ListView.view.width
                height: 34
                highlighted: ListView.isCurrentItem
                Accessible.name: [name, dialog.number(users) + " " + qsTr("users")]
                                 .concat(joined ? [qsTr("joined")] : []).concat(topic ? [topic] : []).join(", ")
                onClicked: list.currentIndex = index
                onDoubleClicked: dialog.join(index)

                ToolTip.visible: hovered && topicLabel.truncated
                ToolTip.delay: 600
                ToolTip.text: row.topic

                background: Rectangle {
                    color: row.highlighted ? Theme.selection : row.hovered ? Theme.hover : "transparent"
                }

                contentItem: RowLayout {
                    spacing: 12
                    Label {
                        Layout.preferredWidth: dialog.nameWidth
                        Layout.leftMargin: 12
                        text: (row.joined ? "✓ " : "") + row.name
                        color: row.joined ? Theme.join : Theme.text
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.preferredWidth: dialog.usersWidth
                        horizontalAlignment: Text.AlignRight
                        text: dialog.number(row.users)
                        color: Theme.textSecondary
                        font.features: ({ "tnum": 1 })
                    }
                    Label {
                        id: topicLabel
                        Layout.fillWidth: true
                        Layout.rightMargin: 12
                        text: row.topic
                        color: Theme.textSecondary
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        textFormat: Text.PlainText
                    }
                }
            }

            // Nothing to show: why
            Label {
                anchors.centerIn: parent
                width: parent.width - 80
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.textMuted
                text: dialog.loading ? qsTr("Loading the channels…")
                    : dialog.channels && dialog.channels.total > 0 ? qsTr("No channel matches.")
                    : dialog.channels && dialog.channels.error.length > 0 ? dialog.channels.error
                    : !dialog.online ? qsTr("Connect to this network to see its channels.")
                    : qsTr("No channel.")
            }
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
            anchors.leftMargin: 24
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            BusyIndicator {
                visible: dialog.loading
                running: visible
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                // The Basic style draws it in palette.dark, the color of the sidebar here
                palette.dark: Theme.textSecondary
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: dialog.channels && dialog.channels.error.length > 0 ? Theme.error : Theme.textSecondary
                font.pixelSize: Theme.smallFontSize + 1
                text: {
                    const c = dialog.channels
                    if (!c)
                        return ""
                    let status = c.loading ? qsTr("Loading… %1 channels").arg(dialog.number(c.total))
                                           : qsTr("%1 channels").arg(dialog.number(c.total))
                    if (shown.count !== c.total)
                        status += " · " + qsTr("%1 shown").arg(dialog.number(shown.count))
                    if (c.error.length > 0)
                        status += " · " + c.error
                    else if (!c.loading && !isNaN(c.updated))
                        status += " · " + qsTr("updated at %1").arg(Qt.formatTime(c.updated, "HH:mm"))
                    return status
                }
            }
            AppButton {
                compact: true
                text: qsTr("Close")
                onClicked: dialog.close()
            }
            AppButton {
                readonly property bool joined: list.currentItem !== null && list.currentItem.joined
                compact: true
                primary: true
                text: joined ? qsTr("Joined") : qsTr("Join")
                enabled: dialog.online && list.currentIndex >= 0 && list.count > 0 && !joined
                onClicked: dialog.join(list.currentIndex)
            }
        }
    }
}
