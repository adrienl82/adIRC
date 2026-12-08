// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// The settings of a channel (/channel, Channel settings… in its menu, a click
// on its topic): its topic, its modes, and its lists of bans and exceptions.
// What can be changed depends on the user's rank there; each change goes to
// the server at once, and shows here once the server made it.
Dialog {
    id: dialog

    property Buffer buffer: null
    property int page: 0
    // Our own modes there ("+o"...), read again as the members change
    property string ownModes: ""
    // The channel modes of the network: letter → {mode, param, description}
    property var networkModes: ({})
    // Those of below the network has
    property var lists: []
    property var switches: []
    property var values: []
    // Modes switched here that the server has not confirmed yet: letter → on
    property var pending: ({})
    // The topic the field started from: what was typed stays when the topic
    // changes meanwhile
    property string topicBase: ""
    property int topicLimit: 0
    // The last refusal of the server since the dialog opened
    property string refusal: ""

    readonly property IrcSession session: buffer ? buffer.session : null
    readonly property bool joined: session !== null && session.connected && buffer !== null && buffer.active
    readonly property bool moderator: joined && /[qaoh]/.test(ownModes)
    readonly property var modes: buffer ? buffer.modes : ({})
    readonly property bool modesKnown: buffer !== null && buffer.modesKnown
    readonly property bool canSetTopic: joined && (moderator || (modesKnown && modes.t === undefined))
    readonly property string topicTyped: Client.fromMarkers(topicField.text)
    readonly property bool topicEdited: topicTyped !== topicBase
    readonly property int topicBytes: utf8Length(topicTyped)
    readonly property var pages: [qsTr("Topic"), qsTr("Modes")].concat(lists.map(list => list.title))
    // The modes set that have no place above
    readonly property var otherModes: {
        const out = []
        for (const mode in modes) {
            if ("ntimkl".indexOf(mode) >= 0)
                continue
            const known = networkModes[mode]
            out.push({ mode: mode, value: modes[mode], description: known ? known.description : "" })
        }
        return out.sort((a, b) => a.mode < b.mode ? -1 : a.mode > b.mode ? 1 : 0)
    }

    readonly property var allLists: [
        { mode: "b", title: qsTr("Bans"), empty: qsTr("Nobody is banned."), one: qsTr("1 ban"), many: qsTr("%1 bans"),
          about: qsTr("Whoever matches a ban cannot join the channel and, on most networks, cannot write in it "
                      + "either.") },
        { mode: "e", title: qsTr("Ban exceptions"), empty: qsTr("No ban exceptions."), one: qsTr("1 exception"),
          many: qsTr("%1 exceptions"),
          about: qsTr("Whoever matches an exception can join even when a ban matches them.") },
        { mode: "I", title: qsTr("Invite exceptions"), empty: qsTr("No invite exceptions."), one: qsTr("1 exception"),
          many: qsTr("%1 exceptions"),
          about: qsTr("Whoever matches one can join without an invitation when the channel is invite only (+i).") },
    ]
    readonly property var allSwitches: [
        { mode: "n", title: qsTr("No messages from outside"), about: qsTr("Only its members can write to the channel.") },
        { mode: "t", title: qsTr("Protected topic"), about: qsTr("Only its operators can change the topic.") },
        { mode: "i", title: qsTr("Invite only"),
          about: qsTr("Joining takes an invitation (/invite), or a mask among the invite exceptions.") },
        { mode: "m", title: qsTr("Moderated"), about: qsTr("Only its operators and voiced members (+v) can write.") },
    ]
    readonly property var allValues: [
        { mode: "k", title: qsTr("Key"), about: qsTr("A password to join the channel."), placeholder: qsTr("Password") },
        { mode: "l", title: qsTr("Member limit"), about: qsTr("How many members the channel can have at most."),
          placeholder: qsTr("Number") },
    ]

    // Opens on a page: 0 its topic, 1 its modes, then its lists
    function openFor(target, startPage) {
        if (!target || target.type !== Buffer.Channel)
            return
        buffer = target
        const known = {}
        target.session.modeOptions().forEach(option => known[option.mode] = option)
        networkModes = known
        lists = allLists.filter(list => known[list.mode] !== undefined && known[list.mode].param === "mask")
        switches = allSwitches.filter(spec => known[spec.mode] !== undefined && known[spec.mode].param === "")
        values = allValues.filter(spec => known[spec.mode] !== undefined && known[spec.mode].param === "value")
        page = Math.min(startPage || 0, pages.length - 1)
        pending = ({})
        refusal = ""
        topicLimit = target.session.topicLength()
        resetTopic()
        readOwnModes()
        if (joined)
            session.requestChannelModes(buffer)
        loadList()
        if (!visible)
            open()
    }

    function readOwnModes() {
        ownModes = buffer && session ? (buffer.users.member(session.nick).modes || "") : ""
    }

    // The list of the page shown, when it is not known yet, or was refused:
    // the rank may have changed since
    function loadList() {
        if (page < 2 || page - 2 >= lists.length || !joined)
            return
        const mode = lists[page - 2].mode
        const state = buffer.maskList(mode).state
        if (state === MaskListModel.Unknown || state === MaskListModel.Refused)
            session.requestMaskList(buffer, mode)
    }

    function utf8Length(text) {
        let bytes = 0
        for (const c of text) {
            const code = c.codePointAt(0)
            bytes += code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4
        }
        return bytes
    }

    function when(date) {
        return date.toLocaleString(Qt.locale(), Locale.ShortFormat)
    }

    function known(date) {
        return date !== undefined && date !== null && !isNaN(date.getTime())
    }

    function resetTopic() {
        topicBase = buffer ? buffer.topic : ""
        topicField.text = Client.toMarkers(topicBase)
    }

    // The topic changed: shown, unless something else was typed
    function followTopic() {
        const typed = Client.fromMarkers(topicField.text)
        if (typed === topicBase) {
            topicBase = buffer.topic
            topicField.text = Client.toMarkers(buffer.topic)
        } else if (typed === buffer.topic) {
            topicBase = buffer.topic
        }
    }

    function applyTopic() {
        if (canSetTopic && topicEdited) {
            refusal = ""
            session.setTopic(buffer, topicTyped)
        }
    }

    // Bold, italic... on the selection of the topic
    function formatTopic(command) {
        const selection = command(topicField.selectionStart, topicField.selectionEnd)
        if (selection.start === selection.end)
            topicField.cursorPosition = selection.end
        else
            topicField.select(selection.start, selection.end)
    }

    function isOn(mode) {
        return pending[mode] !== undefined ? pending[mode] : modes[mode] !== undefined
    }

    function setMode(mode, set, value) {
        const next = Object.assign({}, pending)
        next[mode] = set
        pending = next
        pendingTimer.restart()
        refusal = ""
        session.setChannelMode(buffer, mode, set, value || "")
    }

    // A new key replaces the one set
    function setValue(mode, value) {
        if (mode === "k" && modes.k !== undefined && modes.k !== value)
            session.setChannelMode(buffer, "k", false, modes.k)
        setMode(mode, true, value)
    }

    // What the server confirmed is no longer pending
    function confirmPending() {
        const current = buffer.modes
        const next = {}
        let confirmed = false
        for (const mode in pending) {
            if ((current[mode] !== undefined) === pending[mode])
                confirmed = true
            else
                next[mode] = pending[mode]
        }
        if (confirmed)
            pending = next
    }

    function count(n, one, many) {
        return n === 1 ? one : many.arg(n)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(780, parent.width - 40)
    height: Math.min(620, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    onPageChanged: loadList()
    onJoinedChanged: {
        readOwnModes()
        if (joined && visible) {
            session.requestChannelModes(buffer)
            loadList()
        }
    }
    onModeratorChanged: if (moderator && visible) loadList()
    onClosed: pending = ({})

    // Not confirmed after a while: refused, or lost
    Timer {
        id: pendingTimer
        interval: 6000
        onTriggered: dialog.pending = ({})
    }

    Connections {
        target: dialog.buffer
        enabled: dialog.visible
        function onTopicChanged() { dialog.followTopic() }
        function onModesChanged() { dialog.confirmPending() }
        function onErrorAdded(text) { dialog.refusal = text }
    }
    Connections {
        target: dialog.buffer ? dialog.buffer.users : null
        enabled: dialog.visible
        function onRowsInserted() { dialog.readOwnModes() }
        function onRowsRemoved() { dialog.readOwnModes() }
        function onModelReset() { dialog.readOwnModes() }
        function onDataChanged() { dialog.readOwnModes() }
    }
    Connections {
        target: dialog.session
        enabled: dialog.visible
        function onNickChanged() { dialog.readOwnModes() }
    }

    property IntValidator limitValidator: IntValidator { bottom: 1; top: 999999 }
    property RegularExpressionValidator keyValidator: RegularExpressionValidator { regularExpression: /[^\s,]{1,64}/ }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: ColumnLayout {
        spacing: 4

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: dialog.buffer ? dialog.buffer.name : ""
            color: Theme.text
            textFormat: Text.PlainText
            font.pixelSize: 18
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 14
            text: {
                if (!dialog.buffer)
                    return ""
                const parts = [dialog.session.name]
                if (dialog.known(dialog.buffer.created))
                    parts.push(qsTr("Created on %1").arg(dialog.when(dialog.buffer.created)))
                parts.push(!dialog.session.connected ? qsTr("Not connected")
                           : !dialog.buffer.active ? qsTr("Not in the channel")
                           : dialog.moderator ? qsTr("You can change its settings")
                           : dialog.canSetTopic ? qsTr("You can change its topic")
                           : qsTr("Only its operators can change its settings"))
                return parts.join("  ·  ")
            }
            color: Theme.textSecondary
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
    }

    // The ids of this file are not seen from the inline components
    component Heading: Label {
        Layout.topMargin: 10
        color: Theme.text
        font.weight: Font.DemiBold
    }

    component Hint: Label {
        Layout.fillWidth: true
        color: Theme.textMuted
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.Wrap
    }

    // The letter of a mode, as IRC writes it
    component ModeLetter: Label {
        leftPadding: 6
        rightPadding: 6
        topPadding: 1
        bottomPadding: 1
        color: Theme.textSecondary
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
        background: Rectangle {
            radius: 4
            color: Theme.surface
            border.color: Theme.border
        }
    }

    // A page that scrolls when it is taller than the dialog
    component Page: ScrollView {
        id: page
        default property alias content: column.data
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            id: column
            x: 24
            width: page.availableWidth - 48
            spacing: 10

            Item { Layout.preferredHeight: 2 }
        }
    }

    contentItem: RowLayout {
        spacing: 0

        // The pages
        ListView {
            id: pageList
            Layout.preferredWidth: 190
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            model: dialog.pages
            spacing: 2
            interactive: false

            delegate: ItemDelegate {
                id: entry
                required property string modelData
                required property int index

                width: ListView.view.width
                // A long name takes two lines
                implicitHeight: Math.max(38, implicitContentHeight + topPadding + bottomPadding)
                leftPadding: 14
                rightPadding: 10
                topPadding: 8
                bottomPadding: 8
                Accessible.name: modelData
                Accessible.checkable: true
                Accessible.checked: dialog.page === index
                onClicked: dialog.page = index

                background: Rectangle {
                    radius: 8
                    color: dialog.page === entry.index ? Theme.selection : entry.hovered ? Theme.hover : "transparent"
                }
                contentItem: Label {
                    text: entry.modelData
                    color: dialog.page === entry.index ? Theme.text : Theme.textSecondary
                    font.weight: dialog.page === entry.index ? Font.DemiBold : Font.Normal
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }
        }

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 1
            color: Theme.border
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: dialog.page

            // Topic
            Page {
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(96, topicField.implicitHeight)
                    radius: 8
                    color: Theme.surface
                    border.width: 1
                    border.color: topicField.activeFocus ? Theme.accent : Theme.border

                    TextArea {
                        id: topicField
                        objectName: "topicField"
                        Accessible.name: qsTr("Topic")

                        anchors.fill: parent
                        leftPadding: 12
                        rightPadding: 12
                        topPadding: 10
                        bottomPadding: 10
                        wrapMode: TextArea.Wrap
                        textFormat: TextEdit.PlainText
                        selectByMouse: true
                        readOnly: !dialog.canSetTopic
                        color: Theme.text
                        placeholderText: dialog.canSetTopic ? qsTr("No topic: write one") : qsTr("No topic")
                        placeholderTextColor: Theme.textMuted
                        selectionColor: Theme.accent
                        selectedTextColor: Theme.accentText
                        font.pixelSize: Theme.fontSize
                        background: null

                        // One line: Enter changes it
                        Keys.onReturnPressed: dialog.applyTopic()
                        Keys.onEnterPressed: dialog.applyTopic()
                        // Ctrl+B bold, Ctrl+I italic, Ctrl+U underline, Ctrl+R
                        // reverse, Ctrl+O plain
                        Keys.onPressed: event => {
                            if (readOnly || !(event.modifiers & Qt.ControlModifier)
                                || (event.modifiers & (Qt.AltModifier | Qt.ShiftModifier)))
                                return
                            const codes = { [Qt.Key_B]: 0x02, [Qt.Key_I]: 0x1D, [Qt.Key_U]: 0x1F, [Qt.Key_R]: 0x16 }
                            if (event.key === Qt.Key_O)
                                dialog.formatTopic((start, end) => topicFormatter.clear(start, end))
                            else if (codes[event.key] !== undefined)
                                dialog.formatTopic((start, end) => topicFormatter.toggle(codes[event.key], start, end))
                            else
                                return
                            event.accepted = true
                        }
                    }
                }
                InputFormatter {
                    id: topicFormatter
                    document: topicField.textDocument
                    codeColor: Theme.textMuted
                    textColor: Theme.text
                    backgroundColor: Theme.surface
                    monoFamily: Theme.monoFamily
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        text: {
                            if (!dialog.buffer || dialog.buffer.topicSetBy.length === 0)
                                return ""
                            const nick = dialog.buffer.topicSetBy.split("!")[0]
                            return dialog.known(dialog.buffer.topicTime)
                                   ? qsTr("Set by %1 on %2").arg(nick).arg(dialog.when(dialog.buffer.topicTime))
                                   : qsTr("Set by %1").arg(nick)
                        }
                        color: Theme.textMuted
                        font.pixelSize: Theme.smallFontSize
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                    }
                    // In bytes, as the server counts
                    Label {
                        visible: dialog.topicLimit > 0 && dialog.canSetTopic
                        text: dialog.topicBytes + " / " + dialog.topicLimit
                        color: dialog.topicBytes > dialog.topicLimit ? Theme.error : Theme.textMuted
                        font.pixelSize: Theme.smallFontSize
                    }
                }

                RowLayout {
                    visible: dialog.canSetTopic
                    spacing: 8

                    AppButton {
                        objectName: "applyTopic"
                        compact: true
                        primary: true
                        enabled: dialog.topicEdited
                        text: dialog.topicTyped.length > 0 ? qsTr("Change the topic") : qsTr("Remove the topic")
                        onClicked: dialog.applyTopic()
                    }
                    AppButton {
                        compact: true
                        enabled: dialog.topicEdited
                        text: qsTr("Cancel the changes")
                        onClicked: dialog.resetTopic()
                    }
                }
                Hint {
                    visible: dialog.canSetTopic && dialog.topicLimit > 0 && dialog.topicBytes > dialog.topicLimit
                    color: Theme.error
                    text: qsTr("The server keeps only the first %1 bytes.").arg(dialog.topicLimit)
                }
                Hint {
                    text: !dialog.joined ? qsTr("Join the channel to change its topic.")
                          : dialog.canSetTopic ? qsTr("Enter changes it. Ctrl+B bold, Ctrl+I italic, Ctrl+U underline, "
                                                      + "Ctrl+O plain.")
                          : dialog.modesKnown ? qsTr("Only its operators can change the topic (+t).")
                          : ""
                }
            }

            // Modes
            Page {
                Hint {
                    visible: dialog.joined && !dialog.moderator
                    text: qsTr("Only its operators can change the modes of the channel.")
                }
                Hint {
                    visible: !dialog.joined
                    text: qsTr("Join the channel to see its modes.")
                }
                Hint {
                    visible: dialog.joined && !dialog.modesKnown
                    text: qsTr("Asking the server…")
                }

                Repeater {
                    model: dialog.switches

                    RowLayout {
                        id: switchRow
                        required property var modelData

                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 12
                        opacity: dialog.modesKnown ? 1 : 0.5

                        AppSwitch {
                            objectName: "modeSwitch_" + switchRow.modelData.mode
                            Accessible.name: switchRow.modelData.title
                            Accessible.description: switchRow.modelData.about
                            Layout.alignment: Qt.AlignTop
                            enabled: dialog.moderator && dialog.modesKnown
                            checked: dialog.isOn(switchRow.modelData.mode)
                            onToggled: {
                                dialog.setMode(switchRow.modelData.mode, checked)
                                checked = Qt.binding(() => dialog.isOn(switchRow.modelData.mode))
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            RowLayout {
                                spacing: 8
                                Label {
                                    text: switchRow.modelData.title
                                    color: Theme.text
                                }
                                ModeLetter { text: "+" + switchRow.modelData.mode }
                            }
                            Hint { text: switchRow.modelData.about }
                        }
                    }
                }

                Repeater {
                    model: dialog.values

                    RowLayout {
                        id: valueRow
                        required property var modelData
                        readonly property bool isSet: dialog.isOn(modelData.mode)
                        readonly property string current: dialog.modes[modelData.mode] !== undefined
                                                          ? dialog.modes[modelData.mode] : ""
                        readonly property string typed: valueField.text.trim()

                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 12
                        opacity: dialog.modesKnown ? 1 : 0.5
                        onCurrentChanged: valueField.text = current
                        Component.onCompleted: valueField.text = current

                        AppSwitch {
                            objectName: "modeSwitch_" + valueRow.modelData.mode
                            Accessible.name: valueRow.modelData.title
                            Accessible.description: valueRow.modelData.about
                            Layout.alignment: Qt.AlignTop
                            enabled: dialog.moderator && dialog.modesKnown
                                     && (valueRow.isSet || (valueRow.typed.length > 0 && valueField.acceptableInput))
                            checked: valueRow.isSet
                            onToggled: {
                                if (checked)
                                    dialog.setMode(valueRow.modelData.mode, true, valueRow.typed)
                                else
                                    dialog.setMode(valueRow.modelData.mode, false, valueRow.current)
                                checked = Qt.binding(() => valueRow.isSet)
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            RowLayout {
                                spacing: 8
                                Label {
                                    text: valueRow.modelData.title
                                    color: Theme.text
                                }
                                ModeLetter { text: "+" + valueRow.modelData.mode }
                            }
                            Hint { text: valueRow.modelData.about }
                        }
                        AppTextField {
                            id: valueField
                            objectName: "modeValue_" + valueRow.modelData.mode
                            Accessible.name: valueRow.modelData.title
                            Accessible.description: placeholderText
                            Layout.preferredWidth: 150
                            Layout.alignment: Qt.AlignTop
                            enabled: dialog.moderator && dialog.modesKnown
                            placeholderText: valueRow.modelData.placeholder
                            validator: valueRow.modelData.mode === "l" ? dialog.limitValidator : dialog.keyValidator
                            // Set, or changed
                            onAccepted: if (valueRow.typed.length > 0 && acceptableInput && valueRow.typed !== valueRow.current)
                                            dialog.setValue(valueRow.modelData.mode, valueRow.typed)
                        }
                    }
                }
                Hint {
                    visible: dialog.values.length > 0 && dialog.moderator
                    text: qsTr("Type the value, then turn it on, or press Enter to change it.")
                }

                Heading {
                    visible: dialog.otherModes.length > 0
                    text: qsTr("Other modes")
                }
                Repeater {
                    model: dialog.otherModes

                    RowLayout {
                        id: otherRow
                        required property var modelData

                        Layout.fillWidth: true
                        spacing: 10

                        ModeLetter {
                            text: "+" + otherRow.modelData.mode
                                  + (otherRow.modelData.value.length > 0 ? " " + otherRow.modelData.value : "")
                        }
                        Label {
                            Layout.fillWidth: true
                            text: otherRow.modelData.description
                            color: Theme.textSecondary
                            wrapMode: Text.Wrap
                        }
                    }
                }
                Hint {
                    visible: dialog.otherModes.length > 0 && dialog.moderator
                    text: qsTr("Change them with /mode, e.g. /mode %1 -%2.").arg(dialog.buffer ? dialog.buffer.name : "")
                                                                          .arg(dialog.otherModes.length > 0
                                                                               ? dialog.otherModes[0].mode : "")
                }
            }

            // The lists
            Repeater {
                model: dialog.lists

                ColumnLayout {
                    id: listPage
                    required property var modelData
                    required property int index
                    readonly property MaskListModel list: dialog.buffer ? dialog.buffer.maskList(modelData.mode) : null
                    readonly property int listState: list ? list.state : MaskListModel.Unknown
                    readonly property string typed: maskField.text.trim()

                    spacing: 10

                    Item { Layout.preferredHeight: 2 }

                    Hint {
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        text: listPage.modelData.about
                    }

                    RowLayout {
                        visible: dialog.moderator
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        spacing: 8

                        AppTextField {
                            id: maskField
                            objectName: "maskField_" + listPage.modelData.mode
                            Layout.fillWidth: true
                            placeholderText: qsTr("nick!user@host, with * and ? for any part")
                            onAccepted: addButton.clicked()
                        }
                        AppButton {
                            id: addButton
                            objectName: "addMask_" + listPage.modelData.mode
                            compact: true
                            primary: true
                            enabled: listPage.typed.length > 0 && listPage.typed.indexOf(" ") < 0
                            text: qsTr("Add")
                            onClicked: {
                                if (!enabled)
                                    return
                                dialog.refusal = ""
                                dialog.session.setChannelMode(dialog.buffer, listPage.modelData.mode, true, listPage.typed)
                                maskField.text = ""
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        spacing: 8

                        Label {
                            Layout.fillWidth: true
                            text: !listPage.list ? ""
                                  : listPage.listState === MaskListModel.Loaded
                                    ? (listPage.list.count === 0 ? ""
                                       : dialog.count(listPage.list.count, listPage.modelData.one, listPage.modelData.many))
                                  : listPage.listState === MaskListModel.Loading ? qsTr("Asking the server…")
                                  : listPage.listState === MaskListModel.Refused
                                    ? qsTr("The server did not give the list: %1").arg(listPage.list.error)
                                  : dialog.joined ? "" : qsTr("Join the channel to see this list.")
                            color: listPage.listState === MaskListModel.Refused ? Theme.error : Theme.textSecondary
                            font.pixelSize: Theme.smallFontSize
                            wrapMode: Text.Wrap
                        }
                        AppTextField {
                            objectName: "maskFilter_" + listPage.modelData.mode
                            visible: listPage.list !== null && listPage.list.count > 6
                            Layout.preferredWidth: 180
                            placeholderText: qsTr("Search")
                            onTextChanged: listPage.list.filter = text
                            Component.onCompleted: if (listPage.list) listPage.list.filter = ""
                        }
                        AppButton {
                            compact: true
                            enabled: dialog.joined && listPage.listState !== MaskListModel.Loading
                            text: qsTr("Refresh")
                            onClicked: dialog.session.requestMaskList(dialog.buffer, listPage.modelData.mode)
                        }
                    }

                    ListView {
                        id: maskView
                        objectName: "maskList_" + listPage.modelData.mode
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.bottomMargin: 8
                        clip: true
                        model: listPage.list
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}

                        delegate: Rectangle {
                            id: maskRow
                            required property string mask
                            required property string setBy
                            required property string setByNick
                            required property var time

                            width: ListView.view.width
                            height: 50
                            radius: 8
                            color: rowHover.hovered ? Theme.hover : "transparent"

                            HoverHandler { id: rowHover }

                            ColumnLayout {
                                anchors.left: parent.left
                                anchors.right: removeButton.left
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 2

                                // Selectable, to be copied
                                TextEdit {
                                    Layout.fillWidth: true
                                    Accessible.role: Accessible.StaticText
                                    Accessible.name: text
                                    readOnly: true
                                    selectByMouse: true
                                    textFormat: TextEdit.PlainText
                                    text: maskRow.mask
                                    color: Theme.text
                                    selectionColor: Theme.accent
                                    selectedTextColor: Theme.accentText
                                    font.family: Theme.monoFamily
                                    font.pixelSize: Theme.fontSize
                                    clip: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: {
                                        const parts = []
                                        if (maskRow.setByNick.length > 0)
                                            parts.push(qsTr("by %1").arg(maskRow.setByNick))
                                        if (dialog.known(maskRow.time))
                                            parts.push(dialog.when(maskRow.time))
                                        return parts.join("  ·  ")
                                    }
                                    color: Theme.textMuted
                                    font.pixelSize: Theme.smallFontSize
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight

                                    HoverHandler { id: setByHover }
                                    ToolTip.visible: setByHover.hovered && maskRow.setBy !== maskRow.setByNick
                                    ToolTip.text: maskRow.setBy
                                    ToolTip.delay: 500
                                }
                            }
                            AppButton {
                                id: removeButton
                                objectName: "removeMask"
                                anchors.right: parent.right
                                anchors.rightMargin: 8
                                anchors.verticalCenter: parent.verticalCenter
                                visible: dialog.moderator && (rowHover.hovered || activeFocus)
                                compact: true
                                text: qsTr("Remove")
                                onClicked: {
                                    dialog.refusal = ""
                                    dialog.session.setChannelMode(dialog.buffer, listPage.modelData.mode, false,
                                                                  maskRow.mask)
                                }
                            }
                        }

                        Label {
                            anchors.centerIn: parent
                            visible: maskView.count === 0 && listPage.listState === MaskListModel.Loaded
                            text: listPage.list && listPage.list.count > 0 ? qsTr("Nothing matches.")
                                                                             : listPage.modelData.empty
                            color: Theme.textMuted
                        }
                    }
                }
            }
        }
    }

    footer: Item {
        implicitHeight: closeButton.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        // What the server refused
        Label {
            objectName: "refusal"
            anchors.left: parent.left
            anchors.right: closeButton.left
            anchors.leftMargin: 24
            anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            text: dialog.refusal
            color: Theme.error
            elide: Text.ElideRight
            textFormat: Text.PlainText
        }

        AppButton {
            id: closeButton
            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            primary: true
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }
}
