// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import AdIrc

// The preferences of the interface, the notifications, the transfers, the
// logs and the scripts. They apply at once.
Dialog {
    id: dialog

    // Whether the system has a notification area
    property bool trayAvailable: true
    property int page: 0

    readonly property QtObject view: AppSettings.view
    readonly property QtObject behavior: AppSettings.window
    readonly property QtObject input: AppSettings.input
    readonly property QtObject notifier: Client.notifier
    readonly property QtObject away: Client.away
    readonly property QtObject dcc: Client.dcc
    readonly property QtObject scripts: Client.scripts
    readonly property var pages: [qsTr("Window"), qsTr("Messages"), qsTr("Notifications"), qsTr("Away"),
                                  qsTr("Transfers"), qsTr("Logs"), qsTr("Scripts")]

    // Servers and channels, where the ignore lists are
    signal serversRequested()
    signal exportRequested()

    function timeSample(format) {
        return Qt.formatTime(new Date(), format)
    }

    // The words to highlight as typed: kept a moment after the last key
    function saveHighlights() {
        highlightTimer.stop()
        notifier.highlightWords = highlightWords.text
        notifier.highlightExceptions = highlightExceptions.text
    }

    // The personal commands, the same way: the lines refused shown
    property var refusedAliases: []
    function saveAliases() {
        aliasesTimer.stop()
        refusedAliases = Client.setAliasesText(aliasesText.text)
    }

    // The words added to the dictionary, the same way
    function saveWords() {
        wordsTimer.stop()
        Client.spelling.words = dictionaryWords.text.split("\n")
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(800, parent.width - 40)
    height: Math.min(620, parent.height - 40)
    modal: true
    focus: true
    padding: 0

    onAboutToShow: {
        highlightWords.text = notifier.highlightWords
        highlightExceptions.text = notifier.highlightExceptions
        highlightTimer.stop()
        dictionaryWords.text = Client.spelling.words.join("\n")
        wordsTimer.stop()
        aliasesText.text = Client.aliasesText()
        aliasesTimer.stop()
        refusedAliases = []
    }
    onClosed: {
        saveHighlights()
        saveWords()
        saveAliases()
    }

    Timer {
        id: highlightTimer
        interval: 500
        onTriggered: dialog.saveHighlights()
    }
    Timer {
        id: aliasesTimer
        interval: 800
        onTriggered: dialog.saveAliases()
    }
    Timer {
        id: wordsTimer
        interval: 500
        onTriggered: dialog.saveWords()
    }

    Overlay.modal: Rectangle { color: Theme.overlay }

    background: Rectangle {
        color: Theme.panel
        radius: 14
        border.color: Theme.border
    }

    header: Label {
        text: qsTr("Preferences")
        color: Theme.text
        font.pixelSize: 18
        font.weight: Font.DemiBold
        padding: 24
        bottomPadding: 12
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

    // A switch for target[setting]
    component SettingSwitch: AppSwitch {
        id: settingSwitch
        required property QtObject target
        required property string setting
        checked: target[setting]
        onToggled: {
            target[setting] = checked
            checked = Qt.binding(() => settingSwitch.target[settingSwitch.setting])
        }
    }

    // One of the values of target[setting]
    component SettingChoice: RadioButton {
        id: choice
        required property QtObject target
        required property string setting
        required property var value
        autoExclusive: false
        checked: target[setting] === value
        leftPadding: 0
        onClicked: {
            target[setting] = value
            checked = Qt.binding(() => choice.target[choice.setting] === choice.value)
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

    // A port, or nothing for any
    component PortField: AppTextField {
        id: portField
        required property QtObject target
        required property string setting
        Layout.preferredWidth: 90
        horizontalAlignment: Text.AlignHCenter
        placeholderText: qsTr("any")
        validator: IntValidator { bottom: 0; top: 65535 }
        text: target[setting] > 0 ? target[setting] : ""
        onEditingFinished: {
            target[setting] = text.length > 0 ? parseInt(text) : 0
            text = Qt.binding(() => portField.target[portField.setting] > 0 ? portField.target[portField.setting] : "")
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
                height: 38
                leftPadding: 14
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

            // Window
            Page {
                Heading { text: qsTr("Language") }
                SettingChoice {
                    text: qsTr("Match the system (%1)").arg(Client.systemLanguageName)
                    target: dialog.view
                    setting: "language"
                    value: "system"
                }
                Repeater {
                    model: Client.languages
                    SettingChoice {
                        required property var modelData
                        text: modelData.name
                        target: dialog.view
                        setting: "language"
                        value: modelData.code
                    }
                }

                Heading { text: qsTr("Theme") }
                SettingChoice {
                    text: qsTr("Dark")
                    target: dialog.view
                    setting: "theme"
                    value: "dark"
                }
                SettingChoice {
                    text: qsTr("Light")
                    target: dialog.view
                    setting: "theme"
                    value: "light"
                }
                SettingChoice {
                    text: qsTr("Match the system")
                    target: dialog.view
                    setting: "theme"
                    value: "system"
                }

                Heading { text: qsTr("Closing the window") }
                SettingSwitch {
                    text: Qt.platform.os === "osx" ? qsTr("Keep running when the window is closed")
                                                   : qsTr("Close to the notification area")
                    enabled: dialog.trayAvailable
                    target: dialog.behavior
                    setting: "closeToTray"
                }
                Hint {
                    text: !dialog.trayAvailable
                          ? qsTr("This system has no notification area: the close button quits adIRC.")
                          : Qt.platform.os === "osx"
                            ? qsTr("adIRC stays connected: click its icon in the Dock or in the menu bar to bring the window back.")
                            : qsTr("adIRC stays connected, with its icon in the notification area: click it to bring the "
                                   + "window back, right-click it to quit. adIRC › Quit (Ctrl+Q) quits too.")
                }

                Heading { text: qsTr("Channels and conversations") }
                SettingChoice {
                    text: qsTr("In a list on the left")
                    target: dialog.view
                    setting: "bufferList"
                    value: "sidebar"
                }
                SettingChoice {
                    text: qsTr("In tabs at the bottom")
                    target: dialog.view
                    setting: "bufferList"
                    value: "tabs"
                }
                SettingSwitch {
                    text: qsTr("Show the members of the channel")
                    target: dialog.view
                    setting: "showNickList"
                }

                Heading { text: qsTr("Order of the members") }
                SettingChoice {
                    text: qsTr("By status")
                    target: dialog.view
                    setting: "memberSort"
                    value: "status"
                }
                SettingChoice {
                    text: qsTr("By status, in sections")
                    target: dialog.view
                    setting: "memberSort"
                    value: "sections"
                }
                SettingChoice {
                    text: qsTr("By name")
                    target: dialog.view
                    setting: "memberSort"
                    value: "name"
                }
                SettingChoice {
                    text: qsTr("Present first")
                    target: dialog.view
                    setting: "memberSort"
                    value: "present"
                }
                Hint {
                    text: qsTr("By status: operators, voiced, then the others. In sections: each under its title. "
                               + "Present first: those who are away at the end.")
                }
            }

            // Messages
            Page {
                Heading { text: qsTr("Text") }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("Size")
                        color: Theme.text
                        Layout.preferredWidth: 90
                    }
                    AppButton {
                        compact: true
                        text: "−"
                        enabled: dialog.view.fontSize > AppSettings.minFontSize
                        onClicked: dialog.view.fontSize = dialog.view.fontSize - 1
                    }
                    Label {
                        text: dialog.view.fontSize
                        color: Theme.text
                        horizontalAlignment: Text.AlignHCenter
                        Layout.preferredWidth: 28
                    }
                    AppButton {
                        compact: true
                        text: "+"
                        enabled: dialog.view.fontSize < AppSettings.maxFontSize
                        onClicked: dialog.view.fontSize = dialog.view.fontSize + 1
                    }
                    AppButton {
                        compact: true
                        visible: dialog.view.fontSize !== 14
                        text: qsTr("Reset")
                        onClicked: dialog.view.fontSize = 14
                    }
                }
                SettingSwitch {
                    text: qsTr("Monospace font")
                    target: dialog.view
                    setting: "monospace"
                }
                SettingSwitch {
                    text: qsTr("Colored nicknames")
                    target: dialog.view
                    setting: "nickColors"
                }

                Heading { text: qsTr("Time of the messages") }
                SettingChoice {
                    text: qsTr("24-hour (%1)").arg(dialog.timeSample("HH:mm"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "HH:mm"
                }
                SettingChoice {
                    text: qsTr("24-hour with seconds (%1)").arg(dialog.timeSample("HH:mm:ss"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "HH:mm:ss"
                }
                SettingChoice {
                    text: qsTr("12-hour (%1)").arg(dialog.timeSample("h:mm AP"))
                    target: dialog.view
                    setting: "timeFormat"
                    value: "h:mm AP"
                }
                SettingChoice {
                    text: qsTr("None", "time of the messages")
                    target: dialog.view
                    setting: "timeFormat"
                    value: ""
                }

                // What the messages look like now
                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    implicitHeight: preview.implicitHeight + 20
                    radius: 8
                    color: Theme.bg
                    border.color: Theme.border

                    Column {
                        id: preview
                        x: 14
                        y: 10
                        width: parent.width - 28
                        spacing: 6

                        Repeater {
                            model: [
                                { nick: "alice", color: "#56b6c2", text: qsTr("Hello everyone!") },
                                { nick: "bob", color: "#e5c07b", text: qsTr("Has anyone tried the new client?") }
                            ]
                            delegate: Row {
                                id: previewLine
                                required property var modelData
                                readonly property string family: dialog.view.monospace ? Theme.monoFamily
                                                                                       : Qt.application.font.family
                                spacing: 12

                                Text {
                                    visible: dialog.view.timeFormat.length > 0
                                    anchors.baseline: previewText.baseline
                                    text: dialog.timeSample(dialog.view.timeFormat)
                                    color: Theme.textMuted
                                    font.family: Theme.monoFamily
                                    font.pixelSize: dialog.view.fontSize - 2
                                }
                                Text {
                                    anchors.baseline: previewText.baseline
                                    text: previewLine.modelData.nick
                                    color: AppSettings.nickColor(previewLine.modelData.color)
                                    font.family: previewLine.family
                                    font.pixelSize: dialog.view.fontSize
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    id: previewText
                                    text: previewLine.modelData.text
                                    color: Theme.text
                                    font.family: previewLine.family
                                    font.pixelSize: dialog.view.fontSize
                                }
                            }
                        }
                    }
                }

                Heading { text: qsTr("Links") }
                SettingSwitch {
                    text: qsTr("Offer a preview of links")
                    target: dialog.view
                    setting: "linkPreviews"
                }
                Hint {
                    text: qsTr("A Preview button on the messages with a link shows the title, description and "
                               + "picture of the page, or the image. Nothing is loaded before you click it: the "
                               + "site then sees your IP address, as when you open the link.")
                }
                // adIRC as the program of the system for irc:// links
                AppSwitch {
                    id: linkHandlerSwitch
                    objectName: "linkHandlerSwitch"
                    visible: Client.linkHandlerState() !== 0
                    text: qsTr("Open irc:// links with adIRC")
                    Component.onCompleted: checked = Client.linkHandlerState() === 2
                    onToggled: {
                        Client.setLinkHandler(checked)
                        checked = Client.linkHandlerState() === 2
                    }
                }
                Hint {
                    visible: linkHandlerSwitch.visible
                    text: qsTr("The links to IRC channels (irc://, ircs://) clicked in the browser or another "
                               + "program open in adIRC, with this profile. Those of the conversations always do.")
                }

                Heading { text: qsTr("Several lines at once") }
                SettingSwitch {
                    text: qsTr("Ask before sending more than %1 lines at once").arg(AppSettings.linesWithoutAsking)
                    target: dialog.input
                    setting: "confirmLines"
                }
                Hint {
                    text: qsTr("Where the server takes messages of several lines (IRCv3 multiline), they go as one "
                               + "message. Elsewhere each line is a message of its own.")
                }

                Heading { text: qsTr("Spelling") }
                SettingSwitch {
                    objectName: "spellingSwitch"
                    text: qsTr("Check the spelling of what I write")
                    target: Client.spelling
                    setting: "enabled"
                    enabled: Client.spelling.available
                }
                RowLayout {
                    visible: Client.spelling.available
                    spacing: 8
                    Label {
                        text: qsTr("Dictionary")
                        color: Client.spelling.enabled ? Theme.text : Theme.textMuted
                        Layout.preferredWidth: 90
                    }
                    ComboBox {
                        objectName: "dictionaryBox"
                        Accessible.description: qsTr("Dictionary")
                        Layout.preferredWidth: Math.max(implicitWidth, 300)
                        implicitContentWidthPolicy: ComboBox.WidestText
                        enabled: Client.spelling.enabled
                        textRole: "name"
                        valueRole: "tag"
                        // First that of the interface's language, whatever it is
                        model: [{ tag: "", name: qsTr("That of the interface: %1").arg(Client.spelling.defaultName) }]
                               .concat(Client.spelling.languages)
                        currentIndex: Math.max(0, indexOfValue(Client.spelling.language))
                        onActivated: index => Client.spelling.language = valueAt(index)
                    }
                }
                Hint {
                    text: !Client.spelling.available
                          ? (Qt.platform.os === "windows" || Qt.platform.os === "osx"
                             ? qsTr("No dictionary was found on this system.")
                             : qsTr("No dictionary was found: install those of Hunspell for your languages "
                                    + "(hunspell-fr, hunspell-en-us…)."))
                          : qsTr("A wavy line under a word that is not in the dictionary: right-click it to see "
                                 + "what it could be, or to add it. Nicks, links, channels, and words with digits "
                                 + "or capitals inside are left alone.") + " "
                            + (Qt.platform.os === "windows" ? qsTr("The dictionaries are those of the languages "
                                                                   + "added to Windows.")
                               : Qt.platform.os === "osx" ? qsTr("The dictionaries are those of macOS.")
                               : qsTr("The dictionaries are those of Hunspell installed on the system "
                                      + "(hunspell-fr, hunspell-en-us…)."))
                }
                Label {
                    visible: Client.spelling.available
                    Layout.topMargin: 4
                    text: qsTr("Words added to the dictionary, one per line")
                    color: Theme.text
                }
                AppTextArea {
                    id: dictionaryWords
                    objectName: "dictionaryWords"
                    accessibleName: qsTr("Words added to the dictionary, one per line")
                    visible: Client.spelling.available
                    Layout.fillWidth: true
                    implicitHeight: 90
                    placeholderText: "Libera\nweechat"
                    onTextChanged: wordsTimer.restart()
                }

                Heading { text: qsTr("Typing") }
                SettingSwitch {
                    text: qsTr("Show who is typing")
                    target: dialog.view
                    setting: "showTyping"
                }
                SettingSwitch {
                    text: qsTr("Let the others know when I am typing")
                    target: dialog.input
                    setting: "sendTyping"
                }
                Hint {
                    text: qsTr("Where the server passes it on (IRCv3 typing): the others see that you are writing to "
                               + "them, never what. Nothing is told for a command.")
                }

                Heading { text: qsTr("Joins and departures") }
                SettingChoice {
                    text: qsTr("All of them")
                    target: dialog.view
                    setting: "events"
                    value: "all"
                }
                SettingChoice {
                    text: qsTr("Of people who spoke in the last 10 minutes")
                    target: dialog.view
                    setting: "events"
                    value: "active"
                }
                SettingChoice {
                    text: qsTr("None")
                    target: dialog.view
                    setting: "events"
                    value: "none"
                }
                Hint { text: qsTr("Arrivals, departures, disconnections and nick changes. Yours are always shown, and the history follows the same choice.") }

                Heading { text: qsTr("Ignored people") }
                Hint {
                    text: qsTr("Each network has its own list: /ignore nick, Ignore in a member's menu, or the Ignored "
                               + "section of Servers and channels.")
                }
                AppButton {
                    compact: true
                    text: qsTr("Servers and channels…")
                    onClicked: {
                        dialog.close()
                        dialog.serversRequested()
                    }
                }
                Item { Layout.preferredHeight: 8 }
            }

            // Notifications
            Page {
                Heading { text: qsTr("Notify me") }
                SettingSwitch {
                    text: qsTr("When my nick is mentioned")
                    target: dialog.notifier
                    setting: "mentions"
                }
                SettingSwitch {
                    text: qsTr("Of private messages")
                    target: dialog.notifier
                    setting: "privateMessages"
                }
                Hint { text: qsTr("Only in the conversations you are not looking at.") }
                Hint {
                    text: qsTr("A channel or a private conversation can have its own: all its messages, its mentions "
                               + "only, or nothing at all. Right-click it, then Notifications.")
                }
                SettingSwitch {
                    text: qsTr("When a friend comes online")
                    target: dialog.notifier
                    setting: "friends"
                }
                Hint { text: qsTr("Friends: /notify nick, or View › Friends.") }

                Heading { text: qsTr("Highlight") }
                Hint {
                    text: qsTr("Besides your nick, the messages with these words, one per line: whole words, in any "
                               + "case, with * and ? as wildcards. A line written /like this/ is a regular "
                               + "expression, found anywhere in the message.")
                }
                AppTextArea {
                    id: highlightWords
                    accessibleName: qsTr("Highlight")
                    Layout.fillWidth: true
                    implicitHeight: 100
                    placeholderText: "adIRC\nrelease*\n/build (failed|broken)/"
                    onTextChanged: highlightTimer.restart()
                }
                Repeater {
                    model: dialog.notifier.highlightErrors
                    Label {
                        required property string modelData
                        Layout.fillWidth: true
                        text: qsTr("Not used: %1").arg(modelData)
                        color: Theme.error
                        font.pixelSize: Theme.smallFontSize
                        wrapMode: Text.Wrap
                    }
                }
                Label {
                    Layout.topMargin: 4
                    text: qsTr("Never from")
                    color: Theme.textSecondary
                }
                AppTextArea {
                    id: highlightExceptions
                    accessibleName: qsTr("Never from")
                    Layout.fillWidth: true
                    implicitHeight: 76
                    placeholderText: "ChanServ\n*!*@bots.example.org"
                    onTextChanged: highlightTimer.restart()
                }
                Hint {
                    text: qsTr("Bots, services: their nicks, or nick!user@host masks with * and ?, one per line. "
                               + "Their messages never highlight, even with your nick.")
                }

                Heading { text: qsTr("How") }
                SettingSwitch {
                    text: qsTr("Show a notification")
                    target: dialog.notifier
                    setting: "popups"
                }
                SettingSwitch {
                    text: qsTr("Play a sound")
                    target: dialog.notifier
                    setting: "sound"
                }
                SettingSwitch {
                    text: Qt.platform.os === "osx" ? qsTr("Bounce the Dock icon") : qsTr("Flash the taskbar button")
                    target: dialog.notifier
                    setting: "flash"
                }
                Hint { text: qsTr("While adIRC is in front (another conversation is shown), only the sound plays.") }
                SettingSwitch {
                    text: qsTr("Show their number on adIRC's icon")
                    target: dialog.notifier
                    setting: "badge"
                }
                Hint {
                    text: Qt.platform.os === "osx"
                          ? qsTr("The mentions and private messages not read yet, on the Dock icon.")
                          : Qt.platform.os === "windows"
                            ? qsTr("The mentions and private messages not read yet, on the taskbar button and on the icon "
                                   + "in the notification area.")
                            : qsTr("The mentions and private messages not read yet, on the icon in the notification "
                                   + "area, and on the launcher where the desktop shows it (KDE, Dash to Dock).")
                }
                AppButton {
                    compact: true
                    text: qsTr("Try them")
                    onClicked: dialog.notifier.preview()
                }
                Hint {
                    visible: Qt.platform.os === "windows"
                    text: qsTr("Windows plays its own sound with each notification: change it or turn it off in "
                               + "Settings › System › Notifications › adIRC. The sound of adIRC is the “Instant Message "
                               + "Notification” of the Windows sound scheme.")
                }
                Hint {
                    visible: Qt.platform.os === "linux"
                    text: qsTr("The notifications go through the icon in the notification area (StatusNotifierItem): "
                               + "on GNOME, the AppIndicator extension is needed.")
                }

                // What a screen reader reads as it comes (Announcer)
                Heading { text: qsTr("Screen reader") }
                SettingChoice {
                    objectName: "announceEverything"
                    text: qsTr("Read the new messages of the conversation shown, and those for me elsewhere")
                    target: Client.announcer
                    setting: "mode"
                    value: Announcer.Everything
                }
                SettingChoice {
                    objectName: "announceForUser"
                    text: qsTr("Read only those for me: mentions, private messages")
                    target: Client.announcer
                    setting: "mode"
                    value: Announcer.ForUser
                }
                SettingChoice {
                    objectName: "announceNothing"
                    text: qsTr("Read nothing as it comes")
                    target: Client.announcer
                    setting: "mode"
                    value: Announcer.Nothing
                }
                Hint {
                    text: qsTr("While adIRC is in front, with NVDA, JAWS, Narrator, VoiceOver or Orca. Those for you "
                               + "follow the notifications above; the errors of the conversation shown are read too. "
                               + "F6 goes from the conversations to the messages, the field and the members.")
                }
            }

            // Away
            Page {
                Heading { text: qsTr("Away from the computer") }
                SettingSwitch {
                    text: qsTr("Tell the servers when I am away")
                    target: dialog.away
                    setting: "enabled"
                }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("After")
                        color: Theme.text
                        Layout.preferredWidth: 110
                    }
                    AppTextField {
                        id: minutesField
                        objectName: "awayMinutes"
                        Accessible.name: qsTr("After") + " … " + qsTr("minutes without using the computer")
                        Layout.preferredWidth: 70
                        horizontalAlignment: Text.AlignHCenter
                        validator: IntValidator { bottom: 1; top: 1440 }
                        text: dialog.away.minutes
                        onEditingFinished: {
                            if (text.length > 0)
                                dialog.away.minutes = parseInt(text)
                            text = Qt.binding(() => dialog.away.minutes)
                        }
                        // Left empty or at 0: back to the setting
                        onActiveFocusChanged: {
                            if (!activeFocus && !acceptableInput)
                                text = Qt.binding(() => dialog.away.minutes)
                        }
                    }
                    Label {
                        text: qsTr("minutes without using the computer")
                        color: Theme.text
                    }
                }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("Message")
                        color: Theme.text
                        Layout.preferredWidth: 110
                    }
                    AppTextField {
                        objectName: "awayMessage"
                        Accessible.name: qsTr("Message")
                        Accessible.description: placeholderText
                        Layout.preferredWidth: 300
                        enabled: dialog.away.enabled
                        placeholderText: dialog.away.defaultMessage
                        text: dialog.away.message
                        onEditingFinished: {
                            dialog.away.message = text
                            text = Qt.binding(() => dialog.away.message)
                        }
                    }
                }
                Hint {
                    text: qsTr("After this time without keyboard or mouse, the servers are told that you are away, with "
                               + "this message (the others see it), and that you are back as soon as you use the "
                               + "computer again. An away you set yourself (/away) stays until /back. On Linux, "
                               + "except with GNOME or with KDE on X11, only the time without using adIRC counts.")
                }

                Heading { text: qsTr("On your return") }
                SettingSwitch {
                    text: qsTr("Show what was said while I was away")
                    target: dialog.away
                    setting: "recapEnabled"
                }
                Hint {
                    text: qsTr("The conversations with new messages, those that mention you and the private ones "
                               + "first; a click shows one. Muted conversations are left out.")
                }
            }

            // Transfers
            Page {
                Heading { text: qsTr("Files received") }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: dialog.dcc.downloadFolder
                        color: Theme.text
                        elide: Text.ElideMiddle
                    }
                    AppButton {
                        compact: true
                        text: qsTr("Change…")
                        onClicked: folderDialog.open()
                    }
                    AppButton {
                        compact: true
                        text: qsTr("Open")
                        onClicked: dialog.dcc.openDownloadFolder()
                    }
                }
                Hint {
                    text: qsTr("Nothing comes in unless you accept it: each file and each direct chat offered waits for "
                               + "your answer, in Transfers (Ctrl+T). A file whose name is taken is saved as “name (2)”; "
                               + "one that stops midway stays as .part, and resumes when it is offered again.")
                }

                Heading { text: qsTr("Connection") }
                Hint {
                    text: qsTr("The other side connects to you when you send a file, or when it offers one passively. "
                               + "Behind a router, it can only if the ports below are forwarded to this computer.")
                }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("Your address")
                        color: Theme.text
                        Layout.preferredWidth: 110
                    }
                    AppTextField {
                        id: addressField
                        Accessible.name: qsTr("Your address")
                        Layout.preferredWidth: 260
                        placeholderText: qsTr("found out")
                        text: dialog.dcc.address
                        onEditingFinished: {
                            dialog.dcc.address = text
                            text = Qt.binding(() => dialog.dcc.address)
                        }
                    }
                }
                Hint {
                    text: qsTr("Found out: that of this computer, or, behind a router, the one the server sees. Set it "
                               + "(an IP address or a host name) when the other side cannot reach you.")
                }
                RowLayout {
                    spacing: 8
                    Label {
                        text: qsTr("Ports")
                        color: Theme.text
                        Layout.preferredWidth: 110
                    }
                    PortField {
                        target: dialog.dcc
                        setting: "firstPort"
                        Accessible.name: qsTr("Ports")
                    }
                    Label {
                        text: qsTr("to")
                        color: Theme.textSecondary
                    }
                    PortField {
                        target: dialog.dcc
                        setting: "lastPort"
                        Accessible.name: qsTr("to")
                    }
                }
                SettingSwitch {
                    text: qsTr("Ask the other side to connect to me (passive DCC)")
                    target: dialog.dcc
                    setting: "passive"
                }
                Hint {
                    text: qsTr("For when nobody can connect to you: the other side opens the connection, if its client "
                               + "knows how and it can receive connections itself.")
                }

                Heading { text: qsTr("Refusing offers") }
                Hint { text: qsTr("To never see the offers of someone: /ignore nick dcc.") }
                Item { Layout.preferredHeight: 8 }
            }

            // Logs
            Page {
                Heading { text: qsTr("Logs") }
                AppSwitch {
                    id: loggingSwitch
                    text: qsTr("Keep a log of the conversations")
                    checked: Client.loggingEnabled
                    onToggled: {
                        Client.loggingEnabled = checked
                        checked = Qt.binding(() => Client.loggingEnabled)
                    }
                }
                Hint {
                    visible: Client.loggingEnabled !== (Client.logPath.length > 0)
                    color: Theme.mention
                    text: qsTr("Applied the next time adIRC starts.")
                }
                Hint {
                    text: qsTr("Each channel shows its last 200 lines when adIRC starts, and Ctrl+F and Ctrl+Shift+F "
                               + "search the logs. Not logged: information messages, the server's notices, the commands "
                               + "sent at connection, and identification messages.")
                }
                AppButton {
                    visible: Client.exporter.available
                    compact: true
                    text: qsTr("Export a conversation…")
                    onClicked: {
                        dialog.close()
                        dialog.exportRequested()
                    }
                }

                Heading { text: qsTr("Profile folder") }
                TextEdit {
                    Layout.fillWidth: true
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    text: Client.profilePath
                    color: Theme.text
                    selectionColor: Theme.accent
                    selectedTextColor: Theme.accentText
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize + 1
                }
                AppButton {
                    compact: true
                    text: qsTr("Open the folder")
                    onClicked: Client.openProfileFolder()
                }
                Hint {
                    text: qsTr("The settings (adIRC.ini) and the logs (logs.sqlite). adIRC --profile <folder> uses "
                               + "another folder; adIRC --import-hexchat adds HexChat's logs.")
                }
            }

            // Scripts
            Page {
                Heading { text: qsTr("Personal commands") }
                Hint {
                    text: qsTr("One per line: its name, =, then what it runs, as typed in a conversation; several "
                               + "commands separated by \" | \". $1 to $9 stand for the words given, $1- for all from "
                               + "the first, $me for your nick, $chan for the conversation. Also /alias and /unalias.")
                }
                AppTextArea {
                    id: aliasesText
                    objectName: "aliasesText"
                    accessibleName: qsTr("Personal commands, one per line")
                    Layout.fillWidth: true
                    implicitHeight: 100
                    placeholderText: "hi = say Hello $1!\nj2 = join #$1 | join #$2"
                    onTextChanged: aliasesTimer.restart()
                }
                Repeater {
                    model: dialog.refusedAliases
                    delegate: Label {
                        required property string modelData
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: Theme.error
                        font.pixelSize: Theme.smallFontSize
                        text: qsTr("Not a personal command: %1").arg(modelData)
                    }
                }

                Heading { text: qsTr("Scripts") }
                Hint {
                    text: qsTr("JavaScript files (.js) of the scripts folder, loaded when adIRC starts: they hear the "
                               + "messages and the events of the networks, add commands, answer and show things. Each "
                               + "one runs on its own; none can open files or other connections, nor see a password.")
                }

                Repeater {
                    // Read while shown: the list changes with their errors
                    model: dialog.visible ? dialog.scripts.scripts : []

                    delegate: ColumnLayout {
                        id: script
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 2

                        AppSwitch {
                            text: script.modelData.name
                            checked: script.modelData.enabled
                            onToggled: dialog.scripts.setEnabled(script.modelData.name, checked)
                        }
                        Hint {
                            // Under the name, past the switch
                            Layout.leftMargin: 48
                            text: {
                                const about = [!script.modelData.enabled ? qsTr("Off")
                                               : script.modelData.running ? qsTr("Running") : qsTr("Stopped")]
                                if (script.modelData.commands.length > 0)
                                    about.push(qsTr("commands: %1").arg(script.modelData.commands.join(" ")))
                                if (script.modelData.events.length > 0)
                                    about.push(qsTr("events: %1").arg(script.modelData.events.join(", ")))
                                return about.join(" · ")
                            }
                        }
                        Hint {
                            Layout.leftMargin: 48
                            visible: script.modelData.error.length > 0
                            color: Theme.mention
                            text: script.modelData.error
                        }
                    }
                }
                Hint {
                    visible: dialog.visible && dialog.scripts.scripts.length === 0
                    text: qsTr("None yet: put .js files in the folder below, then reload the scripts.")
                }
                RowLayout {
                    Layout.topMargin: 4
                    spacing: 8

                    AppButton {
                        compact: true
                        text: qsTr("Reload the scripts")
                        onClicked: dialog.scripts.reload()
                    }
                    AppButton {
                        compact: true
                        text: qsTr("Open the folder")
                        onClicked: dialog.scripts.openFolder()
                    }
                }

                Heading { text: qsTr("Scripts folder") }
                TextEdit {
                    Layout.fillWidth: true
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    text: dialog.scripts.folder
                    color: Theme.text
                    selectionColor: Theme.accent
                    selectedTextColor: Theme.accentText
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize + 1
                }
                Hint {
                    textFormat: Text.StyledText
                    linkColor: Theme.accent
                    text: qsTr("/scripts lists them in a window, /scripts reload loads them again. What they can do: "
                               + "<a href=\"%1\">the Scripts section of the README</a>.")
                              .arg("https://github.com/adrienl82/adIRC#scripts")
                    onLinkActivated: link => Qt.openUrlExternally(link)

                    HoverHandler {
                        cursorShape: parent.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }
                }
                Item { Layout.preferredHeight: 8 }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Where to save the files received")
        onAccepted: dialog.dcc.setDownloadFolderUrl(selectedFolder)
    }

    footer: Item {
        implicitHeight: closeButton.implicitHeight + 28

        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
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
