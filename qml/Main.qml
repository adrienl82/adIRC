// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Qt.labs.platform as Platform
import AdIrc

ApplicationWindow {
    id: window

    width: 1200
    height: 780
    minimumWidth: 760
    minimumHeight: 440
    visible: true
    color: Theme.bg
    title: Client.currentBuffer ? Client.currentBuffer.name + " — adIRC" : "adIRC"

    font.pixelSize: Theme.fontSize

    palette {
        window: Theme.bg
        windowText: Theme.text
        base: Theme.surface
        alternateBase: Theme.panel
        text: Theme.text
        button: Theme.surface
        buttonText: Theme.text
        highlight: Theme.accent
        highlightedText: Theme.accentText
        placeholderText: Theme.textMuted
        mid: Theme.border
        light: Theme.hover
        dark: Theme.sidebar
        toolTipBase: Theme.tooltip
        toolTipText: Theme.tooltipText
    }

    // The preferences, kept between sessions
    readonly property Settings viewSettings: AppSettings.view
    readonly property Settings windowSettings: AppSettings.window

    // Whether the system has a notification area (on Linux, one that knows
    // StatusNotifierItem)
    property bool trayAvailable: tray.available
    readonly property bool closesToTray: windowSettings.closeToTray && trayAvailable

    readonly property bool tabsLayout: viewSettings.bufferList === "tabs"
    readonly property int events: viewSettings.events === "none" ? MessageFilter.NoEvents
                                : viewSettings.events === "active" ? MessageFilter.ActiveEvents
                                : MessageFilter.AllEvents
    readonly property Buffer current: Client.currentBuffer
    readonly property IrcSession currentSession: current ? current.session : null
    property bool searchOpen: false
    // The files and direct chats (DCC), in place of the members
    property bool transfersOpen: false
    // The mentions and private messages, in place of the members
    property bool mentionsOpen: false
    // The links posted in the conversation, in place of the members
    property bool linksOpen: false
    // A panel in place of the members
    readonly property bool panelOpen: searchOpen || transfersOpen || mentionsOpen || linksOpen
    // The conversation of the last desktop notification: a click on it opens it
    property Buffer notifiedBuffer: null
    // How to show the window again once minimized
    property int shownVisibility: Window.Windowed

    onVisibilityChanged: shown => {
        if (shown === Window.Windowed || shown === Window.Maximized || shown === Window.FullScreen)
            shownVisibility = shown
    }

    // The close button: adIRC goes on in the notification area, unless it
    // is quitting
    onClosing: close => {
        if (!window.closesToTray || Client.quitting)
            return
        close.accepted = false
        window.hide()
        if (!windowSettings.trayHintShown) {
            windowSettings.trayHintShown = true
            window.notifiedBuffer = null
            tray.showMessage(qsTr("adIRC is still running"),
                             Qt.platform.os === "osx"
                             ? qsTr("It stays connected. Click its icon in the Dock or the menu bar to bring it back.")
                             : qsTr("It stays connected in the notification area. Click its icon to bring it back, "
                                    + "right-click it to quit."),
                             Platform.SystemTrayIcon.NoIcon, 10000)
        }
    }

    // An irc:// link adIRC was started with, or given by an adIRC started
    // again with one
    function openLink(link) {
        Client.openLink(link)
    }

    function bringToFront() {
        if (visibility === Window.Minimized || visibility === Window.Hidden) {
            // Setting visibility would conflict with visible: true above
            if (shownVisibility === Window.Maximized)
                showMaximized()
            else if (shownVisibility === Window.FullScreen)
                showFullScreen()
            else
                showNormal()
        }
        raise()
        requestActivate()
    }

    function openSearch(scope) {
        Client.logSearch.scope = scope
        transfersOpen = false
        mentionsOpen = false
        linksOpen = false
        searchOpen = true
        searchPanel.focusSearch()
    }

    function openTransfers() {
        searchOpen = false
        mentionsOpen = false
        linksOpen = false
        transfersOpen = true
    }

    function toggleMentions() {
        if (mentionsOpen) {
            mentionsOpen = false
            inputBar.focusInput()
            return
        }
        searchOpen = false
        transfersOpen = false
        linksOpen = false
        mentionsOpen = true
        Client.mentions.load()
        mentionsPanel.focusList()
    }

    function toggleLinks() {
        if (linksOpen) {
            linksOpen = false
            inputBar.focusInput()
            return
        }
        searchOpen = false
        transfersOpen = false
        mentionsOpen = false
        linksOpen = true
        linksPanel.focusFilter()
    }

    function toggleTransfers() {
        if (transfersOpen) {
            transfersOpen = false
            inputBar.focusInput()
        } else {
            openTransfers()
        }
    }

    // A file chosen to be offered to someone
    function sendFileTo(session, nick) {
        sendFileDialog.session = session
        sendFileDialog.nick = nick
        sendFileDialog.open()
    }

    function closeSearch() {
        searchOpen = false
        inputBar.focusInput()
    }

    function joinChannel() {
        inputBar.prefill("/join #")
    }

    // A network of a bouncer: changed or removed there
    function editNetwork(network) {
        const bouncer = Client.bouncerOf(network)
        if (bouncer && bouncer.bouncer)
            bouncerNetworkDialog.openFor(bouncer, network.bouncerNetwork)
    }

    function confirmRemoveNetwork(network) {
        const bouncer = Client.bouncerOf(network)
        if (!bouncer || !bouncer.bouncer)
            return
        const id = network.bouncerNetwork
        confirmDialog.ask(qsTr("Remove %1 from the bouncer?").arg(network.name),
                          qsTr("%1 will leave this network and forget it, for all its clients. Its logs are kept.")
                              .arg(bouncer.name),
                          qsTr("Remove"),
                          () => bouncer.removeBouncerNetwork(id))
    }

    // A message deleted once the user said so: for those whose client can
    // The conversations in windows of their own, by buffer: one each
    property var apart: []
    function detach(buffer) {
        const open = apart.find(w => w.buffer === buffer)
        if (open) {
            open.raise()
            open.requestActivate()
            return
        }
        const w = conversationWindowComponent.createObject(null, {
            buffer: buffer, events: window.events, nickColumn: viewSettings.nickColumnWidth })
        w.redactRequested.connect(window.confirmRedact)
        w.closing.connect(() => window.apart = window.apart.filter(x => x !== w))
        apart = apart.concat([w])
    }
    Component {
        id: conversationWindowComponent
        ConversationWindow {}
    }

    function confirmRedact(buffer, msgid, sender, own) {
        if (!buffer || !buffer.session)
            return
        const session = buffer.session
        confirmDialog.ask(own ? qsTr("Delete this message?") : qsTr("Delete the message of %1?").arg(sender),
                          qsTr("It disappears for those who see it, if their client can delete messages; the server or others may have kept a copy."),
                          qsTr("Delete"),
                          () => session.redact(buffer, msgid))
    }

    function confirmRemove(session) {
        if (!session)
            return
        if (session.bouncerNetwork.length > 0) {
            window.confirmRemoveNetwork(session)
            return
        }
        confirmDialog.ask(qsTr("Remove %1?").arg(session.name),
                          qsTr("You will be disconnected from %1 and its settings will be deleted. Its logs are kept.")
                              .arg(session.name),
                          qsTr("Remove"),
                          () => Client.removeServer(session))
    }

    // The theme where C++ makes the colors: the HTML of the messages (links,
    // code...), the title bar
    function applyTheme() {
        Client.setTheme(viewSettings.theme, {
            link: Theme.link, code: Theme.code, codeBackground: Theme.codeBackground, text: Theme.text,
            background: Theme.bg, match: Theme.matchText, matchBackground: Theme.match
        })
    }

    function popupOpen() {
        return connectDialog.visible || serverDialog.visible || switcher.visible || confirmDialog.visible
               || bouncerNetworkDialog.visible
               || aboutDialog.visible || bufferMenu.visible || channelListDialog.visible || preferencesDialog.visible
               || sendFileDialog.visible || certificateDialog.visible || friendsDialog.visible
               || whoisDialog.visible || importDialog.visible || channelDialog.visible || exportDialog.visible
    }

    // The parts of the window F6 goes through, in order: the conversations,
    // the messages, the field, the members or the panel shown
    function panes() {
        return [window.tabsLayout ? bufferTabs : sidebar, messageView, inputBar, nickList, searchPanel,
                mentionsPanel, linksPanel, transfersPanel].filter(pane => pane.visible)
    }

    // The part of the window that has `item`
    function paneOf(item) {
        const all = panes()
        for (; item; item = item.parent) {
            if (all.indexOf(item) >= 0)
                return item
        }
        return null
    }

    function focusPane(pane) {
        if (pane === messageView)
            messageView.focusMessages()
        else if (pane === inputBar)
            inputBar.focusInput()
        else if (pane === searchPanel)
            searchPanel.focusSearch()
        else if (pane === linksPanel)
            linksPanel.focusFilter()
        else
            pane.focusList()
    }

    // F6, Shift+F6: the next part of the window, or the one before
    function cyclePanes(step) {
        const all = panes()
        if (all.length === 0)
            return
        const at = all.indexOf(paneOf(window.activeFocusItem))
        focusPane(all[at < 0 ? (step > 0 ? 0 : all.length - 1) : (at + step + all.length) % all.length])
    }

    menuBar: AppMenuBar {
        AppMenu {
            title: qsTr("adIRC")
            AppAction {
                text: qsTr("Add a server…")
                hint: "Ctrl+N"
                onTriggered: connectDialog.open()
            }
            AppAction {
                text: qsTr("Servers and channels…")
                hint: "Ctrl+,"
                onTriggered: serverDialog.openFor(window.currentSession)
            }
            AppAction {
                text: qsTr("Import from another client…")
                onTriggered: importDialog.openFor("")
            }
            AppMenuItem {
                visible: Client.exporter.available
                text: qsTr("Export a conversation…")
                onTriggered: exportDialog.openFor(Client.currentBuffer)
            }
            AppAction {
                text: qsTr("Preferences…")
                hint: "Ctrl+P"
                onTriggered: preferencesDialog.open()
            }
            AppMenuSeparator {}
            AppMenu {
                title: qsTr("Notifications")
                SettingAction {
                    text: qsTr("On mentions of my nick")
                    target: Client.notifier
                    setting: "mentions"
                }
                SettingAction {
                    text: qsTr("On private messages")
                    target: Client.notifier
                    setting: "privateMessages"
                }
                SettingAction {
                    text: qsTr("When a friend comes online")
                    target: Client.notifier
                    setting: "friends"
                }
                AppMenuSeparator {}
                SettingAction {
                    text: qsTr("Show a notification")
                    target: Client.notifier
                    setting: "popups"
                }
                SettingAction {
                    text: qsTr("Play a sound")
                    target: Client.notifier
                    setting: "sound"
                }
                SettingAction {
                    text: Qt.platform.os === "osx" ? qsTr("Bounce the Dock icon") : qsTr("Flash the taskbar")
                    target: Client.notifier
                    setting: "flash"
                }
                SettingAction {
                    text: qsTr("Their number on adIRC's icon")
                    target: Client.notifier
                    setting: "badge"
                }
                AppMenuSeparator {}
                AppAction {
                    text: qsTr("Try them")
                    onTriggered: Client.notifier.preview()
                }
            }
            SettingAction {
                text: Qt.platform.os === "osx" ? qsTr("Keep running when the window is closed")
                                               : qsTr("Close to the notification area")
                enabled: window.trayAvailable
                target: windowSettings
                setting: "closeToTray"
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Quit")
                hint: "Ctrl+Q"
                onTriggered: Qt.quit()
            }
        }

        AppMenu {
            title: qsTr("Server")
            AppAction {
                enabled: window.currentSession !== null
                text: window.currentSession && window.currentSession.state !== 0 ? qsTr("Disconnect") : qsTr("Connect")
                onTriggered: window.currentSession.state !== 0 ? Client.disconnectServer(window.currentSession)
                                                               : Client.connectServer(window.currentSession)
            }
            AppAction {
                enabled: window.currentSession !== null
                text: qsTr("Reconnect")
                onTriggered: Client.reconnectServer(window.currentSession)
            }
            AppMenuSeparator {}
            AppAction {
                enabled: window.currentSession !== null && window.currentSession.connected
                         && !window.currentSession.bouncer
                text: qsTr("Join a channel…")
                hint: "Ctrl+J"
                onTriggered: window.joinChannel()
            }
            AppAction {
                enabled: window.currentSession !== null && !window.currentSession.bouncer
                text: qsTr("Channel list…")
                hint: "Ctrl+L"
                onTriggered: channelListDialog.openFor(window.currentSession)
            }
            AppAction {
                enabled: window.current !== null && window.current.type === Buffer.Channel
                text: qsTr("Channel settings…")
                onTriggered: channelDialog.openFor(window.current, 0)
            }
            // A network of a bouncer is set there
            AppAction {
                readonly property bool network: window.currentSession !== null
                                                && window.currentSession.bouncerNetwork.length > 0
                enabled: window.currentSession !== null
                         && (!network || (Client.bouncerOf(window.currentSession) !== null
                                          && Client.bouncerOf(window.currentSession).bouncer))
                text: network ? qsTr("Edit this network…") : qsTr("Edit this server…")
                onTriggered: network ? window.editNetwork(window.currentSession)
                                     : serverDialog.openFor(window.currentSession)
            }
            AppAction {
                enabled: window.currentSession !== null && window.currentSession.bouncer
                text: qsTr("Add a network to the bouncer…")
                onTriggered: bouncerNetworkDialog.openToAdd(window.currentSession)
            }
            AppMenuSeparator {}
            AppAction {
                readonly property bool network: window.currentSession !== null
                                                && window.currentSession.bouncerNetwork.length > 0
                enabled: window.currentSession !== null
                         && (!network || (Client.bouncerOf(window.currentSession) !== null
                                          && Client.bouncerOf(window.currentSession).bouncer))
                danger: true
                text: network ? qsTr("Remove this network…") : qsTr("Remove this server…")
                onTriggered: window.confirmRemove(window.currentSession)
            }
        }

        AppMenu {
            title: qsTr("View")
            AppAction {
                text: qsTr("Channel list on the left")
                checkable: true
                checked: !window.tabsLayout
                onTriggered: {
                    viewSettings.bufferList = "sidebar"
                    checked = Qt.binding(() => !window.tabsLayout)
                }
            }
            AppAction {
                text: qsTr("Tabs at the bottom")
                checkable: true
                checked: window.tabsLayout
                onTriggered: {
                    viewSettings.bufferList = "tabs"
                    checked = Qt.binding(() => window.tabsLayout)
                }
            }
            AppMenuSeparator {}
            AppAction {
                enabled: !window.tabsLayout
                text: qsTr("Expand all servers")
                onTriggered: Client.setAllCollapsed(false)
            }
            AppAction {
                enabled: !window.tabsLayout
                text: qsTr("Collapse all servers")
                onTriggered: Client.setAllCollapsed(true)
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Channel members")
                checkable: true
                checked: viewSettings.showNickList
                onTriggered: {
                    viewSettings.showNickList = checked
                    checked = Qt.binding(() => viewSettings.showNickList)
                }
            }
            AppMenu {
                title: qsTr("Sort the members")
                SettingAction {
                    text: qsTr("By status")
                    target: viewSettings
                    setting: "memberSort"
                    value: "status"
                }
                SettingAction {
                    text: qsTr("By status, in sections")
                    target: viewSettings
                    setting: "memberSort"
                    value: "sections"
                }
                SettingAction {
                    text: qsTr("By name")
                    target: viewSettings
                    setting: "memberSort"
                    value: "name"
                }
                SettingAction {
                    text: qsTr("Present first")
                    target: viewSettings
                    setting: "memberSort"
                    value: "present"
                }
            }
            AppMenu {
                title: qsTr("Joins and departures")
                SettingAction {
                    text: qsTr("All of them")
                    target: viewSettings
                    setting: "events"
                    value: "all"
                }
                SettingAction {
                    text: qsTr("Of people who spoke in the last 10 minutes")
                    target: viewSettings
                    setting: "events"
                    value: "active"
                }
                SettingAction {
                    text: qsTr("None")
                    target: viewSettings
                    setting: "events"
                    value: "none"
                }
            }
            AppMenu {
                title: qsTr("Theme")
                SettingAction {
                    text: qsTr("Dark")
                    target: viewSettings
                    setting: "theme"
                    value: "dark"
                }
                SettingAction {
                    text: qsTr("Light")
                    target: viewSettings
                    setting: "theme"
                    value: "light"
                }
                SettingAction {
                    text: qsTr("Match the system")
                    target: viewSettings
                    setting: "theme"
                    value: "system"
                }
            }
            AppAction {
                text: qsTr("Transfers")
                hint: "Ctrl+T"
                checkable: true
                checked: window.transfersOpen
                onTriggered: {
                    window.toggleTransfers()
                    checked = Qt.binding(() => window.transfersOpen)
                }
            }
            AppAction {
                text: qsTr("Mentions")
                hint: "Ctrl+Shift+M"
                checkable: true
                checked: window.mentionsOpen
                onTriggered: {
                    window.toggleMentions()
                    checked = Qt.binding(() => window.mentionsOpen)
                }
            }
            AppAction {
                text: qsTr("Links")
                hint: "Ctrl+Shift+L"
                checkable: true
                enabled: window.current !== null
                checked: window.linksOpen
                onTriggered: {
                    window.toggleLinks()
                    checked = Qt.binding(() => window.linksOpen)
                }
            }
            AppAction {
                text: qsTr("Friends")
                onTriggered: friendsDialog.open()
            }
            AppMenuSeparator {}
            AppAction {
                text: qsTr("Search this buffer")
                hint: "Ctrl+F"
                onTriggered: window.openSearch(LogSearch.ThisBuffer)
            }
            AppAction {
                text: qsTr("Search all the logs")
                hint: "Ctrl+Shift+F"
                onTriggered: window.openSearch(LogSearch.AllNetworks)
            }
            AppAction {
                text: qsTr("Jump to…")
                hint: "Ctrl+K"
                onTriggered: switcher.open()
            }
        }

        AppMenu {
            title: qsTr("Help")
            // The manual installed with adIRC, in the browser
            AppMenuItem {
                visible: Client.hasManual
                text: qsTr("Documentation")
                hint: "F1"
                onTriggered: Client.openManual()
            }
            AppAction {
                enabled: window.current !== null
                text: qsTr("Commands and shortcuts")
                onTriggered: Client.sendInput("/help")
            }
            AppAction {
                text: qsTr("About adIRC")
                onTriggered: aboutDialog.open()
            }
        }
    }

    // A mention shown in its conversation (the mentions panel)
    Connections {
        target: Client.mentions
        function onLineRequested(buffer, time, sender, text) {
            Client.currentBuffer = buffer
            messageView.showLine(time, sender, text)
        }
    }
    // An irc:// link to a network adIRC does not know: proposed, never
    // connected by itself
    Connections {
        target: Client
        function onIrcLinkUnknown(link) {
            connectDialog.openWith(link)
        }
    }
    // A link shown where it was said (the links panel)
    Connections {
        target: Client.links
        function onLineRequested(buffer, time, sender, text) {
            Client.currentBuffer = buffer
            messageView.showLine(time, sender, text)
        }
    }

    Shortcut { sequence: "Ctrl+K"; onActivated: switcher.open() }
    // From one part of the window to the next: the conversations, the
    // messages, the field, the members
    Shortcut { sequence: "F6"; onActivated: window.cyclePanes(1) }
    Shortcut { sequence: "Shift+F6"; onActivated: window.cyclePanes(-1) }
    Shortcut { sequences: ["Alt+Down", "Ctrl+Tab"]; onActivated: Client.selectRelative(1, !window.tabsLayout) }
    Shortcut { sequences: ["Alt+Up", "Ctrl+Shift+Tab"]; onActivated: Client.selectRelative(-1, !window.tabsLayout) }
    Shortcut { sequence: "Alt+A"; onActivated: Client.selectNextUnread() }
    Shortcut { sequence: "Ctrl+N"; onActivated: connectDialog.open() }
    Shortcut { sequence: "Ctrl+,"; onActivated: serverDialog.openFor(window.currentSession) }
    Shortcut { sequence: "Ctrl+P"; onActivated: preferencesDialog.open() }
    // A bouncer has no channels: its networks have
    Shortcut {
        sequence: "Ctrl+J"
        enabled: window.currentSession !== null && !window.currentSession.bouncer
        onActivated: window.joinChannel()
    }
    Shortcut {
        sequence: "Ctrl+L"
        enabled: window.currentSession !== null && !window.currentSession.bouncer
        onActivated: channelListDialog.openFor(window.currentSession)
    }
    Shortcut { sequence: "Ctrl+F"; onActivated: window.openSearch(LogSearch.ThisBuffer) }
    Shortcut { sequence: "Ctrl+Shift+F"; onActivated: window.openSearch(LogSearch.AllNetworks) }
    Shortcut { sequence: "Ctrl+T"; onActivated: window.toggleTransfers() }
    Shortcut { sequence: "Ctrl+Shift+M"; onActivated: window.toggleMentions() }
    Shortcut { sequence: "Ctrl+Shift+L"; enabled: window.current !== null; onActivated: window.toggleLinks() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "F1"; enabled: Client.hasManual; onActivated: Client.openManual() }
    Shortcut {
        sequence: "Ctrl+W"
        onActivated: if (Client.currentBuffer && Client.currentBuffer.type !== Buffer.Server)
                         Client.closeBuffer(Client.currentBuffer)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            handle: Item {
                implicitWidth: 5
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 1
                    height: parent.height
                    color: Theme.border
                }
            }

            Sidebar {
                id: sidebar
                visible: !window.tabsLayout
                SplitView.preferredWidth: 240
                SplitView.minimumWidth: 170
                SplitView.maximumWidth: 420
                onAddServerRequested: connectDialog.open()
                onContextMenuRequested: (buffer, at) => bufferMenu.show(buffer, at)
                onInputRequested: inputBar.focusInput()
            }

            ColumnLayout {
                SplitView.fillWidth: true
                SplitView.minimumWidth: 320
                spacing: 0

                TopicBar {
                    Layout.fillWidth: true
                    buffer: Client.currentBuffer
                    nickListShown: viewSettings.showNickList && !window.panelOpen
                    searchShown: window.searchOpen
                    transfersShown: window.transfersOpen
                    mentionsShown: window.mentionsOpen
                    linksShown: window.linksOpen
                    onToggleNickList: {
                        if (window.panelOpen) {
                            if (window.searchOpen)
                                window.closeSearch()
                            window.transfersOpen = false
                            window.mentionsOpen = false
                            window.linksOpen = false
                            viewSettings.showNickList = true
                        } else {
                            viewSettings.showNickList = !viewSettings.showNickList
                        }
                    }
                    onTransfersRequested: window.toggleTransfers()
                    onMentionsRequested: window.toggleMentions()
                    onLinksRequested: window.toggleLinks()
                    onChannelSettingsRequested: channelDialog.openFor(Client.currentBuffer, 0)
                    onSearchRequested: window.searchOpen ? window.closeSearch()
                                                         : window.openSearch(LogSearch.ThisBuffer)
                }

                MessageView {
                    id: messageView
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    buffer: Client.currentBuffer
                    nickColumn: viewSettings.nickColumnWidth
                    events: window.events
                    onAddServerRequested: connectDialog.open()
                    onNickColumnResized: columnWidth => viewSettings.nickColumnWidth = columnWidth
                    onReplyRequested: inputBar.focusInput()
                    onInputRequested: inputBar.focusInput()
                    onRedactRequested: (buffer, msgid, sender, own) => window.confirmRedact(buffer, msgid, sender, own)
                }

                InputBar {
                    id: inputBar
                    Layout.fillWidth: true
                    buffer: Client.currentBuffer
                }
            }

            NickList {
                id: nickList
                visible: window.current !== null && window.current.type === Buffer.Channel
                         && viewSettings.showNickList && !window.panelOpen
                SplitView.preferredWidth: 200
                SplitView.minimumWidth: 130
                SplitView.maximumWidth: 360
                buffer: Client.currentBuffer
                onQueryRequested: nick => Client.openQuery(nick)
                onInputRequested: inputBar.focusInput()
            }

            SearchPanel {
                id: searchPanel
                visible: window.searchOpen
                SplitView.preferredWidth: 380
                SplitView.minimumWidth: 280
                SplitView.maximumWidth: 680
                onCloseRequested: window.closeSearch()
            }

            MentionsPanel {
                id: mentionsPanel
                visible: window.mentionsOpen
                SplitView.preferredWidth: 380
                SplitView.minimumWidth: 280
                SplitView.maximumWidth: 680
                onCloseRequested: window.toggleMentions()
            }

            LinksPanel {
                id: linksPanel
                visible: window.linksOpen
                SplitView.preferredWidth: 380
                SplitView.minimumWidth: 280
                SplitView.maximumWidth: 680
                onCloseRequested: window.toggleLinks()
            }

            TransfersPanel {
                id: transfersPanel
                visible: window.transfersOpen
                SplitView.preferredWidth: 340
                SplitView.minimumWidth: 280
                SplitView.maximumWidth: 560
                onCloseRequested: window.toggleTransfers()
            }
        }

        BufferTabs {
            id: bufferTabs
            visible: window.tabsLayout
            Layout.fillWidth: true
            onContextMenuRequested: (buffer, at) => bufferMenu.show(buffer, at)
            onInputRequested: inputBar.focusInput()
        }
    }

    // What came while the user was away, over the conversation
    AwayRecap {
        id: awayRecap
        parent: messageView
        x: parent ? parent.width - width - 16 : 0
        y: 12
        onMentionsRequested: {
            if (!window.mentionsOpen)
                window.toggleMentions()
        }
    }
    Connections {
        target: Client.away
        function onRecapReady() { awayRecap.open() }
    }

    BufferMenu {
        id: bufferMenu
        foldable: !window.tabsLayout
        onAccountRequested: session => accountDialog.openFor(session)
        onDetachRequested: buffer => window.detach(buffer)
        onEditServerRequested: session => serverDialog.openFor(session)
        onRemoveServerRequested: session => window.confirmRemove(session)
        onAddNetworkRequested: bouncer => bouncerNetworkDialog.openToAdd(bouncer)
        onEditNetworkRequested: network => window.editNetwork(network)
        onRemoveNetworkRequested: network => window.confirmRemoveNetwork(network)
        onJoinRequested: buffer => {
            Client.currentBuffer = buffer
            window.joinChannel()
        }
        onSearchRequested: buffer => {
            Client.currentBuffer = buffer
            window.openSearch(LogSearch.ThisBuffer)
        }
        onChannelListRequested: session => channelListDialog.openFor(session)
        onChannelSettingsRequested: buffer => channelDialog.openFor(buffer, 0)
        onExportRequested: buffer => exportDialog.openFor(buffer)
    }

    // adIRC › Export a conversation…, in the menu of a conversation
    ExportDialog { id: exportDialog }

    ConnectDialog {
        id: connectDialog
        onServerAdded: session => {
            if (serverDialog.visible)
                serverDialog.select(session)
        }
        onImportRequested: importDialog.openFor("")
    }

    // adIRC › Import from another client…
    ImportDialog {
        id: importDialog
        onServersRequested: session => serverDialog.openFor(session)
    }

    ServerDialog {
        id: serverDialog
        onAddServerRequested: connectDialog.open()
        onRemoveServerRequested: session => window.confirmRemove(session)
        onAddNetworkRequested: bouncer => bouncerNetworkDialog.openToAdd(bouncer)
    }

    // A network of a soju bouncer: Add a network… in the menu of the
    // bouncer, Edit the network… in the menu of one
    // Server › Create an account…
    AccountDialog { id: accountDialog }

    BouncerNetworkDialog {
        id: bouncerNetworkDialog
        presets: connectDialog.networks
    }

    ChannelListDialog { id: channelListDialog }

    CertificateDialog { id: certificateDialog }

    // /friends, View › Friends
    FriendsDialog { id: friendsDialog }

    // /whois, Who is it? in the menu of a nick
    WhoisDialog { id: whoisDialog }

    // /channel, Channel settings… in the menus, a click on the topic
    ChannelDialog { id: channelDialog }

    // /dcc send nick, Send a file… in the menus
    FileDialog {
        id: sendFileDialog

        property IrcSession session: null
        property string nick: ""

        title: qsTr("Send a file to %1").arg(nick)
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            for (const file of selectedFiles)
                Client.dcc.sendFile(session, nick, file)
        }
    }

    // Files dropped on a private conversation are offered to the other side
    DropArea {
        id: fileDrop

        readonly property bool usable: window.current !== null && window.current.type === Buffer.Query
                                       && window.currentSession.connected
        readonly property string nick: !usable ? "" : window.current.directChat ? window.current.name.substring(1)
                                                                                : window.current.name

        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: drag => {
            drag.accepted = usable && drag.hasUrls
        }
        onDropped: drop => {
            if (!usable || !drop.hasUrls)
                return
            for (const url of drop.urls)
                Client.dcc.sendFile(window.currentSession, nick, url)
            drop.acceptProposedAction()
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 12
            visible: fileDrop.containsDrag
            radius: 14
            color: Qt.rgba(Theme.sidebar.r, Theme.sidebar.g, Theme.sidebar.b, 0.82)
            border.width: 2
            border.color: Theme.accent

            Label {
                anchors.centerIn: parent
                textFormat: Text.PlainText
                text: qsTr("Send to %1").arg(fileDrop.nick)
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
        }
    }
    PreferencesDialog {
        id: preferencesDialog
        trayAvailable: window.trayAvailable
        onServersRequested: serverDialog.openFor(window.currentSession)
        onExportRequested: exportDialog.openFor(Client.currentBuffer)
    }
    QuickSwitcher { id: switcher }
    ConfirmDialog { id: confirmDialog }
    AboutDialog { id: aboutDialog }

    // The icon in the notification area, where adIRC goes when its window
    // is closed, and which shows the desktop notifications (mentions,
    // private messages: Client.notifier)
    Platform.SystemTrayIcon {
        id: tray
        visible: Client.notifier.popups || windowSettings.closeToTray
        // With the number of mentions (ClientController::mentionCount);
        // on macOS it is on the Dock icon
        icon.source: Client.notifier.badge && Client.mentionCount > 0 && Qt.platform.os !== "osx"
                     ? "image://adirc/tray/" + Client.mentionCount : "qrc:/icons/adirc-32.png"
        tooltip: !Client.notifier.badge || Client.mentionCount === 0 ? "adIRC"
                 : Client.mentionCount === 1 ? qsTr("adIRC: 1 mention or private message")
                 : qsTr("adIRC: %1 mentions or private messages").arg(Client.mentionCount)
        menu: Platform.Menu {
            Platform.MenuItem {
                text: qsTr("Show adIRC")
                onTriggered: window.bringToFront()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: qsTr("Quit")
                onTriggered: Qt.quit()
            }
        }
        onActivated: reason => {
            if (reason !== Platform.SystemTrayIcon.Context)
                window.bringToFront()
        }
        onMessageClicked: {
            window.bringToFront()
            if (window.notifiedBuffer)
                Client.currentBuffer = window.notifiedBuffer
        }
    }

    Connections {
        target: Client.notifier
        function onPopupRequested(buffer, title, text) {
            window.notifiedBuffer = buffer
            tray.showMessage(title, text, Platform.SystemTrayIcon.NoIcon, 8000)
        }
        function onFlashRequested() {
            window.alert(0)
        }
    }

    // macOS: a click on the Dock icon brings the closed window back
    Connections {
        target: Qt.application
        enabled: Qt.platform.os === "osx"
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive && !window.visible)
                window.bringToFront()
        }
    }

    Connections {
        target: Client.dcc
        // Offers wait for an answer: they are shown
        function onOfferReceived(transfer, buffer) {
            window.openTransfers()
        }
        function onFileRequested(session, nick) {
            window.sendFileTo(session, nick)
        }
        function onTransfersRequested() {
            window.openTransfers()
        }
    }

    Connections {
        target: Client
        // /list
        function onChannelListRequested(session) {
            channelListDialog.openFor(session)
        }
        function onCertificateRejected(session) {
            certificateDialog.review(session)
        }
        function onFriendsRequested() {
            friendsDialog.open()
        }
        function onWhoisReceived(session, whois) {
            whoisDialog.show(session, whois)
        }
        function onChannelSettingsRequested(channel) {
            channelDialog.openFor(channel, 0)
        }
        function onCurrentBufferChanged() {
            // Not while the keyboard is in the conversations: their arrows
            // change the conversation
            const pane = window.paneOf(window.activeFocusItem)
            if (pane === sidebar || pane === bufferTabs)
                return
            if (!window.popupOpen() && !searchPanel.searchFocused)
                inputBar.focusInput()
        }
    }

    Connections {
        target: Theme
        function onDarkChanged() { window.applyTheme() }
    }
    Connections {
        target: window.viewSettings
        function onThemeChanged() { window.applyTheme() }
        function onLanguageChanged() { Client.setLanguage(window.viewSettings.language) }
    }

    Component.onCompleted: {
        applyTheme()
        // Away from the computer: measured from now on
        Client.away.start()
        if (Client.sessionCount === 0)
            connectDialog.open()
        else
            inputBar.focusInput()
        // Refused before the window was there
        const sessions = Client.sessions
        for (let i = 0; i < sessions.length; ++i)
            certificateDialog.review(sessions[i])
    }
}
