import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix
import "BrowserAgent.js" as Agent

// Side panel → Browser: every session has a browser of its own (BrowserSession: tabs,
// pages, a profile of its own, kept over a restart), the panel shows the current session's. Agents of several
// sessions use their browsers at the same time; a session never sees another's pages.
// Back, forward, reload and the address field work on the shown one. An empty tab offers
// to find the project's running dev server. Typing "localhost:5173" opens a dev server;
// words with spaces search the web.
Item {
    id: root
    property bool active: false
    readonly property bool available: typeof skyrixHasWebEngine !== "undefined" && skyrixHasWebEngine
    // The open session's folder: its sandbox (git worktree), else the project.
    readonly property string projectPath: Sessions.currentRoot
    readonly property bool probing: probe.busy
    // The session whose browser shows ("" = the draft).
    readonly property string sessionKey: Sessions.currentSessionId
    readonly property Item shown: browserFor(sessionKey, false)
    readonly property Item page: shown ? shown.page : null
    readonly property var view: page ? page.view : null

    // The sessions' browsers, made the first time a session shows or its agent asks.
    ListModel { id: sessionKeys }
    function browserFor(key, make) {
        for (let i = 0; i < browsers.count; ++i) {
            const b = browsers.itemAt(i)
            if (b && b.key === key) return b
        }
        if (!make) return null
        sessionKeys.append({ key: key })
        return browsers.itemAt(browsers.count - 1)
    }
    function indexOfKey(key) {
        for (let i = 0; i < sessionKeys.count; ++i)
            if (sessionKeys.get(i).key === key) return i
        return -1
    }
    onSessionKeyChanged: browserFor(sessionKey, true)
    Component.onCompleted: {
        browserFor(sessionKey, true)
        if (available) Sessions.browser.attached = true // the agent's browser tools work now
    }
    Component.onDestruction: {
        Sessions.browser.attached = false
        Panels.setBusy("browser", false)
        if (devtools) devtools.destroy()
    }
    // The top bar marks the browser while the shown session's agent uses it (PanelCluster).
    readonly property bool agentBusy: Sessions.browser.activeSessions.indexOf(sessionKey) >= 0
    onAgentBusyChanged: Panels.setBusy("browser", agentBusy)

    // Tabs and "+" for the panel's header (the frame takes this item): the shown session's.
    readonly property Item header: SxPanelTabs {
        emptyTitle: qsTr("Browser")
        emptyIcon: "globe"
        addTip: qsTr("New tab")
        onAddRequested: if (root.shown) root.shown.newTab("")
        model: root.shown ? root.shown.tabs : null
        delegate: SxPanelTab {
            required property int index
            required property bool agent
            readonly property var pg: root.shown ? root.shown.pageAt(index) : null
            iconName: agent ? "bot" : "globe" // the agent works in its own tab
            iconSource: !agent && pg && pg.view ? pg.view.icon : ""
            current: root.shown !== null && index === root.shown.current
            // A page without a <title> reports its address: show the host instead.
            text: {
                const u = pg ? (pg.view ? pg.view.url.toString() : pg.url) : ""
                if (u.length === 0) return qsTr("New tab")
                const t = pg.title
                if (t.length > 0 && t !== u && !/^data:/.test(t)) return t
                const host = u.replace(/^[a-z]+:\/\/([^\/?#]+).*$/i, "$1")
                return host !== u ? host : qsTr("Page")
            }
            onClicked: root.shown.current = index
            onCloseRequested: root.shown.closeTab(index)
        }
    }

    // --- The agents (browser_* tools through Sessions.browser): each in its session's own
    // browser, made for it when it has none yet.
    Connections {
        target: Sessions.browser
        function onRequested(id, session, action, args) { root.browserFor(session, true).handleAgent(id, action, args) }
        // The draft became a session: its browser is that session's now.
        function onSessionRenamed(from, to) {
            const i = root.indexOfKey(from)
            if (i >= 0 && root.indexOfKey(to) < 0) sessionKeys.setProperty(i, "key", to)
        }
        // A deleted session's browser closes (its pages and profile go).
        function onSessionClosed(session) {
            const i = root.indexOfKey(session)
            if (i >= 0) sessionKeys.remove(i)
        }
    }
    // Dev: the same calls the tools make, on a small page (ids < 0 are not the bridge's).
    Timer {
        id: agentDemo
        property int step: 0
        property bool pickOnly: false
        interval: 1200
        repeat: true
        onTriggered: {
            const b = root.shown
            const pg = b && b.agentTab() >= 0 ? b.pageAt(b.agentTab()) : null
            // Wait for the page and for the previous request, as the agent loop does.
            if (Sessions.browser.pendingCount() > 0) return
            if (step > 0 && (!pg || !pg.view || pg.view.loading)) return
            // Through Sessions.browser (C++ request → this panel → reply), like the tools.
            const ask = (action, args) => Sessions.browser.devRequest(root.sessionKey, action, args)
            const page = "data:text/html,<title>Signup</title><body style='font-family:sans-serif;padding:20px'><h2 id=h>Join the beta</h2><input placeholder='Email' id=e><button onclick=\"document.getElementById('h').textContent='Thanks, '+document.getElementById('e').value\">Sign up</button><script>console.error('demo error')</script></body>"
            switch (step++) {
            case 0: if (pickOnly) b.handleAgent(-1, "open", { url: page }); else ask("open", { url: page }); break
            case 1: if (pickOnly) { pg.view.startPicking(); stop() } else ask("snapshot", {}); break
            case 2: ask("type", { ref: 1, text: "ada@example.com", submit: false }); break
            case 3: ask("click", { ref: 2 }); break
            case 4: ask("eval", { script: "document.getElementById('h').textContent" }); break
            case 5: ask("console", { errorsOnly: false }); break
            case 6: ask("network", {}); break
            case 7: ask("screenshot", {}); break
            case 8: ask("scroll", { to: "bottom" }); break
            case 9: ask("press", { keys: "Shift+Tab" }); break
            case 10: ask("hover", { ref: 2 }); break
            case 11: ask("wait", { text: "Thanks", seconds: 2 }); break
            case 12: ask("tabs", { action: "list" }); break
            case 13: ask("storage_set", { area: "local", op: "set", key: "theme", value: "dark" }); break
            case 14: ask("storage", { area: "all" }); break
            case 15: ask("eval", { script: "fetch('data:application/json,%7B%22ok%22%3A1%7D'); 1" }); break
            case 16: ask("network", { url: "data:" }); break
            case 17: ask("viewport", { width: 390, height: 844 }); break
            case 18: ask("navigate", { action: "reload" }); break
            case 19: ask("click", { ref: 9 }); break
            default: stop()
            }
        }
    }

    // Dev (--open panel:browser:sessions, a page served at 127.0.0.1:8765): two sessions'
    // agents at once, each in its own browser behind the shown one; one's storage is not
    // the other's, and a session in the background still takes screenshots.
    Timer {
        id: sessionsDemo
        property int step: 0
        interval: 400
        repeat: true
        onTriggered: {
            if (Sessions.browser.pendingCount() > 0) return
            const ask = (s, action, args) => Sessions.browser.devRequest(s, action, args)
            const url = "http://127.0.0.1:8765/"
            switch (step++) {
            case 0: ask("dev-a", "open", { url: url }); ask("dev-b", "open", { url: url }); break
            case 1: ask("dev-a", "storage_set", { area: "local", op: "set", key: "who", value: "session-a" }); break
            case 2: ask("dev-b", "storage", { area: "local" }); ask("dev-a", "storage", { area: "local" }); break
            case 3: ask("dev-b", "screenshot", {}); break
            case 4: console.info("browser sessions:", sessionKeys.count, "shown:", JSON.stringify(root.sessionKey)); stop(); break
            }
        }
    }

    function urlFor(text) {
        const t = text.trim()
        if (t.length === 0) return ""
        if (/^[a-z][a-z0-9+.-]*:/i.test(t) && !/^localhost:\d/i.test(t)) return t
        if (/\s/.test(t) || (!/[.:]/.test(t) && t !== "localhost"))
            return "https://duckduckgo.com/?q=" + encodeURIComponent(t)
        return (/^(localhost|127\.|\[::1\])/i.test(t) ? "http://" : "https://") + t
    }
    function navigate(text) {
        const u = urlFor(text)
        if (u.length === 0 || !available || !shown) return
        if (!page) shown.newTab("")
        page.open(u)
    }
    function detectDevServer() {
        if (root.page) root.page.lookedFor = false
        probe.detect(root.projectPath)
    }

    DevServerProbe {
        id: probe
        onFound: (url) => { if (root.page) root.page.open(url) }
        onNotFound: if (root.page) root.page.lookedFor = true
    }

    // The address follows the page unless the user is typing in it.
    function syncAddress() {
        if (address.activeFocus) return
        address.text = root.view ? root.view.url.toString() : ""
        address.cursorPosition = 0 // the start of an address says more than its end
    }
    onViewChanged: syncAddress()
    Connections {
        target: root.view
        function onUrlChanged() { root.syncAddress() }
    }

    // --- A picked element (WebView.picked through its BrowserSession): the picture of the
    // page with the element outlined becomes a picture attachment, its details the text,
    // both in the message of the session it was picked in (the draft: its project's new
    // session), even when the user has gone to another session meanwhile.
    property var pickTickets: ({}) // Attachments ticket → {target, pick}
    function takePick(key, pick, ticket) {
        const target = key.length > 0 ? key : "draft:" + (pick.project || Sessions.currentProjectId)
        if (ticket < 0) { deliverPick(target, pick, []); return }
        const all = Object.assign({}, pickTickets)
        all[ticket] = { target: target, pick: pick }
        pickTickets = all
    }
    function takeTicket(ticket) {
        const e = pickTickets[ticket]
        if (!e) return null
        const all = Object.assign({}, pickTickets)
        delete all[ticket]
        pickTickets = all
        return e
    }
    function deliverPick(target, pick, pictures) {
        const shot = pictures.length > 0
        const here = Workspace.addToComposer(target, Agent.pickedText(pick, shot), pictures)
        if (shot && here)
            Workspace.toastRequested(qsTr("Element and screenshot added to your message"), "success")
        else if (shot)
            Workspace.toastRequested(qsTr("Element and screenshot added to the message of the session it was picked in"), "success")
        else if (here)
            Workspace.toastRequested(qsTr("The screenshot could not be taken: only the element's details were added"), "warning")
        else
            Workspace.toastRequested(qsTr("The screenshot could not be taken: the element's details were added to the message of the session it was picked in"), "warning")
    }
    Connections {
        target: Attachments
        function onPrepared(ticket, items) {
            const e = root.takeTicket(ticket)
            if (e) root.deliverPick(e.target, e.pick, items)
        }
        function onFailed(ticket, errors) {
            const e = root.takeTicket(ticket)
            if (e) root.deliverPick(e.target, e.pick, [])
        }
    }
    // Esc ends picking wherever the keys are (the page has them only after a click in it).
    Shortcut {
        sequence: "Escape"
        enabled: root.view !== null && root.view.picking
        onActivated: root.view.stopPicking()
    }

    // Dev hooks: --open panel:browser (a local page), panel:browser:empty (the empty tab).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            // panel:browser:agent: the agent's actions on a local page, results in the log.
            if (what === "browser:agent" && root.available) { agentDemo.start(); return }
            // panel:browser:pick: a page in picking mode (then -Script moves and clicks).
            if (what === "browser:pick" && root.available) { agentDemo.pickOnly = true; agentDemo.start(); return }
            if (what === "browser:sessions" && root.available) { sessionsDemo.start(); return }
            if (what !== "browser" || !root.available || !root.page) return
            root.page.open("data:text/html,<body style='font-family:sans-serif;background:%23fafafa'><h1>Dev server</h1><p>Hello from localhost.</p></body>")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + Theme.spaceSm
            Layout.leftMargin: Theme.spaceXs
            Layout.rightMargin: Theme.spaceXs
            spacing: 2
            enabled: root.available
            SxIconButton {
                iconName: "chevron-right"; rotation: 180
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Back")
                enabled: root.view !== null && root.view.canGoBack
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.goBack()
            }
            SxIconButton {
                iconName: "chevron-right"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: qsTr("Forward")
                enabled: root.view !== null && root.view.canGoForward
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.goForward()
            }
            SxIconButton {
                iconName: root.view && root.view.loading ? "x" : "refresh"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: root.view && root.view.loading ? qsTr("Stop") : qsTr("Reload")
                enabled: root.view !== null
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.loading ? root.view.stop() : root.view.reload()
            }
            SxTextField {
                id: address
                objectName: "browserAddress"
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spaceXxs
                implicitHeight: Theme.sizeControlSm + 2
                placeholderText: qsTr("Type a URL")
                font.pixelSize: Theme.fontSizeSm
                selectByMouse: true
                onAccepted: { root.navigate(text); focus = false }
                onActiveFocusChanged: if (activeFocus) selectAll(); else root.syncAddress()
                Keys.onEscapePressed: { focus = false; root.syncAddress() }
            }
            // The page at a phone's, a tablet's or a laptop's size (or the panel's own).
            SxIconButton {
                id: sizeBtn
                objectName: "browserSize"
                iconName: "devices"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: sizeMenu.visible ? "" : qsTr("Page size")
                active: root.page !== null && root.page.emulating
                enabled: root.view !== null
                opacity: enabled ? 1 : 0.4
                onClicked: sizeMenu.popup(sizeBtn, 0, sizeBtn.height + Theme.spaceXxs)
            }
            SxIconButton {
                objectName: "browserPick"
                iconName: "pointer"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: root.view && root.view.picking ? qsTr("Stop picking (Esc)") : qsTr("Pick an element for the chat")
                active: root.view !== null && root.view.picking
                enabled: root.view !== null && !root.view.loading && !root.view.capturing
                opacity: enabled ? 1 : 0.4
                onClicked: root.view.picking ? root.view.stopPicking() : root.view.startPicking()
            }
            SxIconButton {
                id: moreBtn
                iconName: "more"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: moreMenu.visible ? "" : qsTr("More") // never over its own menu
                onClicked: moreMenu.popup(moreBtn, 0, moreBtn.height + Theme.spaceXxs)
            }
        }
        // Page load progress, and the agent at work in its tab: the signal on the hairline.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Rectangle { anchors.fill: parent; color: Theme.border }
            SxSignalLine {
                readonly property bool agentAtWork: root.agentBusy && root.shown !== null && root.shown.tabs.count > 0
                                                    && root.shown.agentTab() === root.shown.current
                visible: agentAtWork || (root.view !== null && root.view.loading)
                running: agentAtWork
                width: agentAtWork ? parent.width
                                   : parent.width * (root.view ? Math.max(0.08, root.view.loadProgress / 100) : 0)
                height: 2
            }
        }

        // The sessions' browsers, stacked: the current session's on top, the others keep
        // drawing beneath it so their agents can still take screenshots.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            Rectangle { anchors.fill: parent; color: Theme.bgApp }
            Repeater {
                id: browsers
                model: sessionKeys
                delegate: BrowserSession {
                    required key // the model's, into the session's own property (not a second one)
                    panel: root
                    anchors.fill: parent
                    shown: key === root.sessionKey
                    z: shown ? 1 : 0
                }
            }
        }
    }

    // Common viewport sizes in CSS px; the page is scaled down when the panel is smaller.
    readonly property var sizes: [
        { label: qsTr("Mobile"), w: 390, h: 844 },
        { label: qsTr("Tablet"), w: 768, h: 1024 },
        { label: qsTr("Laptop"), w: 1280, h: 800 },
        { label: qsTr("Desktop"), w: 1920, h: 1080 }
    ]
    function setSize(w, h) { if (root.page) root.page.emulate(w, h, () => {}) }
    component SizeItem: SxMenuItem {
        property var size
        text: size.label + "  ·  " + size.w + " × " + size.h
        choice: true
        selected: root.page !== null && root.page.emuW === size.w && root.page.emuH === size.h
        onTriggered: root.setSize(size.w, size.h)
    }
    SxMenu {
        id: sizeMenu
        SxMenuItem {
            text: qsTr("Fit to panel")
            iconName: "fit"
            choice: true
            selected: root.page !== null && !root.page.emulating
            onTriggered: root.setSize(0, 0)
        }
        SxMenuSeparator {}
        SizeItem { size: root.sizes[0] }
        SizeItem { size: root.sizes[1] }
        SizeItem { size: root.sizes[2] }
        SizeItem { size: root.sizes[3] }
    }

    // --- Developer tools: Chromium's, in their own window, for the shown page.
    property var devtools: null
    function toggleDevTools() {
        if (!root.view) return
        if (devtools && devtools.visible && devtools.inspected === root.view) { devtools.close(); return }
        if (!devtools) devtools = Qt.createComponent("DevToolsWindow.qml").createObject(null)
        if (!devtools) return
        devtools.inspected = root.view
        devtools.show()
        devtools.raise()
        devtools.requestActivate()
    }

    // --- Keys while the browser has focus (its page or its address field).
    readonly property bool hasFocus: {
        let it = Window.activeFocusItem
        while (it) { if (it === root) return true; it = it.parent }
        return false
    }
    readonly property bool keysOn: root.active && root.available && root.hasFocus
    Shortcut { sequence: "Ctrl+L"; enabled: root.keysOn; onActivated: { address.forceActiveFocus(); address.selectAll() } }
    Shortcut { sequences: ["F5", "Ctrl+R"]; enabled: root.keysOn && root.view !== null; onActivated: root.view.reload() }
    Shortcut { sequences: ["Ctrl+Shift+R", "Shift+F5"]; enabled: root.keysOn && root.view !== null; onActivated: root.view.hardReload() }
    Shortcut { sequence: "Alt+Left"; enabled: root.keysOn && root.view !== null && root.view.canGoBack; onActivated: root.view.goBack() }
    Shortcut { sequence: "Alt+Right"; enabled: root.keysOn && root.view !== null && root.view.canGoForward; onActivated: root.view.goForward() }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++"]; enabled: root.keysOn && root.view !== null; onActivated: root.view.zoomBy(1) }
    Shortcut { sequence: "Ctrl+-"; enabled: root.keysOn && root.view !== null; onActivated: root.view.zoomBy(-1) }
    Shortcut { sequence: "Ctrl+0"; enabled: root.keysOn && root.view !== null; onActivated: root.view.resetZoom() }
    Shortcut { sequences: ["F12", "Ctrl+Shift+I"]; enabled: root.keysOn && root.view !== null; onActivated: root.toggleDevTools() }
    Shortcut { sequence: "Ctrl+T"; enabled: root.keysOn && root.shown !== null; onActivated: { root.shown.newTab(""); address.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+W"; enabled: root.keysOn && root.shown !== null && root.shown.tabs.count > 0; onActivated: root.shown.closeTab(root.shown.current) }

    SxMenu {
        id: moreMenu
        SxMenuItem { text: qsTr("Hard reload"); iconName: "refresh"; shortcutText: "Ctrl+Shift+R"; enabled: root.view !== null; onTriggered: root.view.hardReload() }
        SxMenuItem { text: qsTr("Developer tools"); iconName: "file-code"; shortcutText: "F12"; enabled: root.view !== null; onTriggered: root.toggleDevTools() }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Zoom in"); iconName: "zoom-in"; shortcutText: "Ctrl+="; enabled: root.view !== null; onTriggered: root.view.zoomBy(1) }
        SxMenuItem { text: qsTr("Zoom out"); iconName: "zoom-out"; shortcutText: "Ctrl+-"; enabled: root.view !== null; onTriggered: root.view.zoomBy(-1) }
        SxMenuItem {
            text: root.view && Math.abs(root.view.zoomFactor - 1) > 0.001
                  ? qsTr("Actual size (%1 %)").arg(Math.round(root.view.zoomFactor * 100)) : qsTr("Actual size")
            iconName: "fit"; shortcutText: "Ctrl+0"
            enabled: root.view !== null && Math.abs(root.view.zoomFactor - 1) > 0.001
            onTriggered: root.view.resetZoom()
        }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Detect dev server"); iconName: "search"; enabled: root.available && !probe.busy; onTriggered: root.detectDevServer() }
        SxMenuItem { text: qsTr("Copy address"); iconName: "copy"; enabled: root.view !== null; onTriggered: Markdown.copy(root.view.url.toString()) }
        SxMenuItem { text: qsTr("Open in your browser"); iconName: "external"; enabled: root.view !== null; onTriggered: Qt.openUrlExternally(root.view.url) }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Close tab"); iconName: "x"; enabled: root.shown !== null && root.shown.tabs.count > 0; onTriggered: root.shown.closeTab(root.shown.current) }
    }
}
