import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Browser: pages in tabs (header), back, forward, reload and an address
// field. An empty tab offers to find the project's running dev server. Typing
// "localhost:5173" opens a dev server; words with spaces search the web.
Item {
    id: root
    property bool active: false
    readonly property bool available: typeof skyrixHasWebEngine !== "undefined" && skyrixHasWebEngine
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
    property int current: 0
    property int serial: 0
    readonly property Item page: pages.count > current ? pages.itemAt(current) : null
    readonly property var view: page ? page.view : null

    ListModel { id: tabs }

    // Tabs and "+" for the panel's header (the frame takes this item).
    readonly property Item header: SxPanelTabs {
        emptyTitle: qsTr("Browser")
        emptyIcon: "globe"
        addTip: qsTr("New tab")
        onAddRequested: root.newTab("")
        model: tabs
        delegate: SxPanelTab {
            required property int index
            required property bool agent
            readonly property var pg: pages.count > index ? pages.itemAt(index) : null
            iconName: agent ? "bot" : "globe" // the agent works in its own tab
            current: index === root.current
            // A page without a <title> reports its address: show the host instead.
            text: {
                if (!pg || !pg.view) return qsTr("New tab")
                const t = pg.title
                const u = pg.view.url.toString()
                if (t.length > 0 && t !== u && !/^data:/.test(t)) return t
                const host = u.replace(/^[a-z]+:\/\/([^\/?#]+).*$/i, "$1")
                return host !== u ? host : qsTr("Page")
            }
            onClicked: root.current = index
            onCloseRequested: root.closeTab(index)
        }
    }

    function newTab(url) {
        serial += 1
        tabs.append({ number: serial, startUrl: url, agent: false })
        current = tabs.count - 1
    }
    function closeTab(i) {
        tabs.remove(i)
        if (current >= tabs.count) current = Math.max(0, tabs.count - 1)
    }
    Component.onCompleted: {
        if (tabs.count === 0) newTab("")
        if (available) Sessions.browser.attached = true // the agent's browser tools work now
    }
    Component.onDestruction: { Sessions.browser.attached = false; Panels.setBusy("browser", false) }
    // The top bar marks the browser while the agent uses it (PanelCluster draws it).
    Connections {
        target: Sessions.browser
        function onActiveChanged() { Panels.setBusy("browser", Sessions.browser.active) }
    }

    // --- The agent (browser_* tools through Sessions.browser) -----------------------
    // It opens pages in a tab of its own, so the user's page stays where it was; reading
    // and acting use that tab, or the user's page while the agent has none.
    function agentTab() {
        for (let i = 0; i < tabs.count; ++i)
            if (tabs.get(i).agent) return i
        return -1
    }
    // browser_tabs: the list, a new tab (the agent's from then on), switching, closing.
    function agentTabs(args, reply) {
        const list = () => {
            let out = []
            for (let i = 0; i < tabs.count; ++i) {
                const pg = pages.itemAt(i)
                out.push((i + 1) + ". " + (pg && pg.title ? pg.title : "(empty)") + " – " + (pg && pg.view ? pg.view.url : tabs.get(i).startUrl || "about:blank")
                         + (tabs.get(i).agent ? "  [agent]" : "") + (i === current ? "  [shown]" : ""))
            }
            return out.join("\n")
        }
        const i = (args.index || 0) - 1
        if (args.action === "list") { reply(true, tabs.count > 0 ? list() : "No tabs open."); return }
        if (args.action === "new") {
            for (let k = 0; k < tabs.count; ++k) tabs.setProperty(k, "agent", false)
            serial += 1
            tabs.append({ number: serial, startUrl: args.url || "", agent: true })
            current = tabs.count - 1
            reply(true, "Opened tab " + tabs.count + (args.url ? " with " + args.url : "") + ". It is the agent's tab now.")
            return
        }
        if (i < 0 || i >= tabs.count) { reply(false, "There is no tab " + args.index + ". Tabs:\n" + list()); return }
        if (args.action === "switch") {
            for (let k = 0; k < tabs.count; ++k) tabs.setProperty(k, "agent", k === i)
            current = i
            reply(true, "Switched to tab " + args.index + ". It is the agent's tab now.")
        } else {
            closeTab(i)
            reply(true, "Closed tab " + args.index + ".")
        }
    }
    function handleAgent(id, action, args) {
        const reply = (ok, text) => Sessions.browser.reply(id, ok, text)
        if (action === "open") {
            let i = agentTab()
            if (i < 0) {
                serial += 1
                tabs.append({ number: serial, startUrl: "", agent: true })
                i = tabs.count - 1
            }
            current = i // the user watches it work
            pages.itemAt(i).agentOpen(id, args.url)
            return
        }
        if (action === "tabs") { agentTabs(args, reply); return }
        const i = agentTab()
        const pg = pages.itemAt(i >= 0 ? i : current)
        if (!pg || !pg.view) { reply(false, "No page is open in the browser. Use browser_open first."); return }
        if (action === "snapshot") pg.view.agentSnapshot(reply)
        else if (action === "click") pg.view.agentClick(args.ref, reply)
        else if (action === "type") pg.view.agentType(args.ref, args.text, args.submit === true, reply)
        else if (action === "eval") pg.view.agentEval(args.script, reply)
        else if (action === "console") pg.view.agentConsole(args.errorsOnly === true, reply)
        else if (action === "network") { if (args.url) pg.view.agentResponses(args.url, reply); else pg.view.agentNetwork(reply) }
        else if (action === "storage") pg.view.agentStorage(args.area || "all", args.key || "", reply)
        else if (action === "storage_set") pg.view.agentStorageSet(args.area, args.op, args.key || "", args.value, reply)
        else if (action === "viewport") pg.emulate(args.width || 0, args.height || 0, reply)
        else if (action === "screenshot") { reply.id = id; pg.view.agentScreenshot(reply) }
        else if (action === "scroll") pg.view.agentScroll(args.ref || 0, args.pixels || 0, args.to || "", reply)
        else if (action === "press") pg.view.agentPress(args.keys, reply)
        else if (action === "hover") pg.view.agentHover(args.ref, reply)
        else if (action === "select") pg.view.agentSelect(args.ref, args.option, reply)
        else if (action === "wait") pg.view.agentWait(args.text, args.gone === true, args.seconds || 10, reply)
        else if (action === "navigate") pg.view.agentNavigate(args.action, reply)
        else reply(false, "Unknown browser action: " + action)
    }
    Connections {
        target: Sessions.browser
        function onRequested(id, action, args) { root.handleAgent(id, action, args) }
    }
    // Dev: the same calls the tools make, on a small page (ids < 0 are not the bridge's).
    Timer {
        id: agentDemo
        property int step: 0
        property bool pickOnly: false
        interval: 1200
        repeat: true
        onTriggered: {
            const pg = root.agentTab() >= 0 ? pages.itemAt(root.agentTab()) : null
            // Wait for the page and for the previous request, as the agent loop does.
            if (Sessions.browser.pendingCount() > 0) return
            if (step > 0 && (!pg || !pg.view || pg.view.loading)) return
            // Through Sessions.browser (C++ request → this panel → reply), like the tools.
            const ask = (action, args) => Sessions.browser.devRequest(action, args)
            const page = "data:text/html,<title>Signup</title><body style='font-family:sans-serif;padding:20px'><h2 id=h>Join the beta</h2><input placeholder='Email' id=e><button onclick=\"document.getElementById('h').textContent='Thanks, '+document.getElementById('e').value\">Sign up</button><script>console.error('demo error')</script></body>"
            switch (step++) {
            case 0: if (pickOnly) root.handleAgent(-1, "open", { url: page }); else ask("open", { url: page }); break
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
        if (u.length === 0 || !available) return
        if (!page) newTab("")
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
        // A picked element goes into the message being written.
        function onPicked(text) {
            Workspace.composerInsertRequested(text)
            Workspace.toastRequested(qsTr("Element added to your message"), "success")
        }
    }
    onPageChanged: if (view && view.picking) view.stopPicking()

    // Dev hooks: --open panel:browser (a local page), panel:browser:empty (the empty tab).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            // panel:browser:agent: the agent's actions on a local page, results in the log.
            if (what === "browser:agent" && root.available) { agentDemo.start(); return }
            // panel:browser:pick: a page in picking mode (then -Script moves and clicks).
            if (what === "browser:pick" && root.available) { agentDemo.pickOnly = true; agentDemo.start(); return }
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
            SxIconButton {
                objectName: "browserPick"
                iconName: "pointer"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: root.view && root.view.picking ? qsTr("Stop picking (Esc)") : qsTr("Pick an element for the chat")
                active: root.view !== null && root.view.picking
                enabled: root.view !== null && !root.view.loading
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
                readonly property bool agentAtWork: Sessions.browser.active && root.agentTab() === root.current && tabs.count > 0
                visible: agentAtWork || (root.view !== null && root.view.loading)
                running: agentAtWork
                width: agentAtWork ? parent.width
                                   : parent.width * (root.view ? Math.max(0.08, root.view.loadProgress / 100) : 0)
                height: 2
            }
        }

        // The pages: all alive, one shown.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Rectangle { anchors.fill: parent; color: Theme.bgApp }
            Repeater {
                id: pages
                model: tabs
                delegate: Item {
                    id: tab
                    required property int index
                    required property string startUrl
                    required property bool agent
                    property string url: startUrl
                    property bool lookedFor: false // a dev server search found nothing
                    readonly property var view: loader.item
                    readonly property string title: view ? view.title : ""
                    anchors.fill: parent
                    visible: index === root.current
                    function open(u) {
                        lookedFor = false
                        if (view) view.url = u
                        else url = u
                    }
                    // browser_open: answered when the page has loaded (or failed).
                    property var pendingOpens: []
                    function agentOpen(id, u) {
                        pendingOpens = pendingOpens.concat([id])
                        if (view && view.url.toString() === u) view.reload()
                        else open(u)
                    }
                    Connections {
                        target: tab.view
                        function onLoadFinished(ok, error) {
                            const ids = tab.pendingOpens
                            tab.pendingOpens = []
                            const text = ok ? "Opened “" + (tab.view.title || tab.view.url) + "” (" + tab.view.url + "). Take a browser_snapshot to read it."
                                            : "Could not open " + tab.view.url + ": " + error
                            for (const id of ids) Sessions.browser.reply(id, ok, text)
                        }
                    }
                    // Window size emulation (browser_viewport): the page lays out at this size;
                    // shrunk to fit the panel when it is larger. 0 = the panel's own size.
                    property int emuW: 0
                    property int emuH: 0
                    readonly property bool emulating: emuW > 0 && emuH > 0
                    function emulate(w, h, done) {
                        emuW = w > 0 && h > 0 ? w : 0
                        emuH = w > 0 && h > 0 ? h : 0
                        if (!emulating) { done(true, "The page uses the panel's own size again."); return }
                        const pct = Math.round(loader.scale * 100)
                        done(true, "The page now lays out at " + w + "×" + h + " CSS px" +
                             (pct < 100 ? " (shown at " + pct + " % to fit the panel)" : "") +
                             ". Take a browser_snapshot or browser_screenshot to see it.")
                    }
                    // Created on first use only: WebEngine is heavy and starts a process.
                    // While emulating, the size chip has its own strip above the page.
                    Item {
                        id: stage
                        anchors.fill: parent
                        anchors.topMargin: tab.emulating && loader.active ? Theme.sizeControlSm + 2 * Theme.spaceXs : 0
                    }
                    Loader {
                        id: loader
                        x: stage.x + (stage.width - width) / 2
                        y: stage.y + (stage.height - height) / 2
                        width: tab.emulating ? tab.emuW : stage.width
                        height: tab.emulating ? tab.emuH : stage.height
                        scale: tab.emulating ? Math.min(1, stage.width / tab.emuW, stage.height / tab.emuH) : 1
                        active: tab.url.length > 0 && root.available
                        source: "WebView.qml"
                        onLoaded: item.url = tab.url
                    }
                    // The emulated window's edge (a white page on a light panel has none).
                    Rectangle {
                        visible: tab.emulating && loader.active
                        width: loader.width * loader.scale + 2
                        height: loader.height * loader.scale + 2
                        x: loader.x + (loader.width - width) / 2
                        y: loader.y + (loader.height - height) / 2
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.border
                    }
                    EmptyState {
                        anchors.fill: parent
                        visible: !loader.active
                        lookedFor: tab.lookedFor
                    }
                    // The emulated size, and the way back to the panel's own.
                    Rectangle {
                        visible: tab.emulating && loader.active
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.topMargin: Theme.spaceXs
                        height: Theme.sizeControlSm
                        width: sizeRow.implicitWidth + Theme.spaceSm + Theme.spaceXxs
                        radius: height / 2
                        color: Theme.bgElevated
                        border.width: 1
                        border.color: Theme.border
                        Row {
                            id: sizeRow
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.spaceSm
                            spacing: Theme.spaceXxs
                            SxLabel {
                                anchors.verticalCenter: parent.verticalCenter
                                text: tab.emuW + " × " + tab.emuH + (loader.scale < 1 ? "  ·  " + Math.round(loader.scale * 100) + " %" : "")
                                font.pixelSize: Theme.fontSizeXs
                                color: Theme.textSecondary
                            }
                            SxIconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                iconName: "x"
                                size: Theme.sizeControlSm - 4; iconSize: Theme.sizeIconSm - 2
                                tooltip: qsTr("Back to the panel's size")
                                onClicked: { tab.emuW = 0; tab.emuH = 0 }
                            }
                        }
                    }
                }
            }
        }
    }

    SxMenu {
        id: moreMenu
        SxMenuItem { text: qsTr("Detect dev server"); iconName: "search"; enabled: root.available && !probe.busy; onTriggered: root.detectDevServer() }
        SxMenuItem { text: qsTr("Copy address"); iconName: "copy"; enabled: root.view !== null; onTriggered: Markdown.copy(root.view.url.toString()) }
        SxMenuItem { text: qsTr("Open in your browser"); iconName: "external"; enabled: root.view !== null; onTriggered: Qt.openUrlExternally(root.view.url) }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Close tab"); iconName: "x"; enabled: tabs.count > 0; onTriggered: root.closeTab(root.current) }
    }

    // An empty tab: what the browser is for, and the way to the dev server.
    component EmptyState: Item {
        id: empty
        property bool lookedFor: false
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 2 * Theme.spaceXl, 300)
            spacing: Theme.spaceSm
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 44; height: 44; radius: 22
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                SxIcon { anchors.centerIn: parent; name: "globe"; size: Theme.sizeIconLg; color: Theme.textSecondary }
            }
            SxLabel {
                width: parent.width
                topPadding: Theme.spaceSm
                horizontalAlignment: Text.AlignHCenter
                text: root.available ? qsTr("Browse with Skyrix") : qsTr("This build has no browser")
                font.pixelSize: Theme.fontSizeLg
                font.weight: Theme.fontWeightMedium
            }
            SxLabel {
                width: parent.width
                visible: root.available
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Open your app here. The agent can read and use the page while you watch.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            Item { width: 1; height: Theme.spaceXs }
            SxButton {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.available
                text: probe.busy ? qsTr("Looking…") : qsTr("Detect dev server")
                iconName: "search"
                enabled: !probe.busy
                onClicked: root.detectDevServer()
            }
            SxLabel {
                width: parent.width
                // Room kept even while hidden: the content must not jump when it appears.
                visible: root.available
                opacity: empty.lookedFor && !probe.busy ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                topPadding: Theme.spaceXs
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No dev server is running. Start one, or type its address above.")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }
    }
}
