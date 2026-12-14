import QtQuick
import Skyrix

// One session's browser in the side panel: its tabs and pages, and a clean profile of its
// own (cookies, storage and cache in memory only), so sessions never see each other's pages
// or logins. Every session that used the browser keeps one alive; the panel shows the
// current session's, the others keep working behind it (their agents run at the same time).
Item {
    id: session
    // The BrowserPanel: availability, the dev server probe.
    required property Item panel
    // The session this browser belongs to ("" = the draft).
    property string key: ""
    // Shown in the panel; the others stay rendered beneath it (a hidden page would stop
    // drawing, and the agent's screenshots need it), but take no input.
    property bool shown: false
    enabled: shown

    readonly property alias tabs: tabs
    property int current: 0
    property int serial: 0
    readonly property Item page: pages.count > current ? pages.itemAt(current) : null
    readonly property var view: page ? page.view : null
    function pageAt(i) { return pages.count > i ? pages.itemAt(i) : null }

    ListModel { id: tabs }
    Component.onCompleted: if (tabs.count === 0) newTab("")

    // This session's profile, made with its first page (WebEngine is only loaded then).
    property var profile: null
    function ensureProfile() {
        if (!profile) profile = Qt.createComponent("BrowserProfile.qml").createObject(session)
        return profile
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
        else if (action === "click") pg.view.agentClick({ ref: args.ref, target: args.target, x: args.x, y: args.y }, reply)
        else if (action === "type") pg.view.agentType(args, reply)
        else if (action === "eval") pg.view.agentEval(args.script, reply)
        else if (action === "console") pg.view.agentConsole(args.errorsOnly === true, reply)
        else if (action === "network") { if (args.url) pg.view.agentResponses(args.url, reply); else pg.view.agentNetwork(reply) }
        else if (action === "storage") pg.view.agentStorage(args.area || "all", args.key || "", reply)
        else if (action === "storage_set") pg.view.agentStorageSet(args.area, args.op, args.key || "", args.value, reply)
        else if (action === "viewport") pg.emulate(args.width || 0, args.height || 0, reply)
        else if (action === "screenshot") { reply.id = id; pg.view.agentScreenshot(reply) }
        else if (action === "scroll") pg.view.agentScroll(args.ref || 0, args.pixels || 0, args.to || "", reply)
        else if (action === "press") pg.view.agentPress(args.keys, reply)
        else if (action === "hover") pg.view.agentHover({ ref: args.ref, target: args.target, x: args.x, y: args.y }, reply)
        else if (action === "select") pg.view.agentSelect(args.ref, args.option, reply)
        else if (action === "wait") pg.view.agentWait(args.text || "", args.gone === true, args.seconds || 10, reply)
        else if (action === "navigate") pg.view.agentNavigate(args.action, reply)
        else reply(false, "Unknown browser action: " + action)
    }

    // The pages: all alive, one shown. Opaque, so a session beneath never shows through.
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
            visible: index === session.current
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
                // Answered with the page itself: the agent needs no snapshot to start.
                function onLoadFinished(ok, error) {
                    const ids = tab.pendingOpens
                    tab.pendingOpens = []
                    if (ids.length === 0) return
                    if (!ok) {
                        for (const id of ids) Sessions.browser.reply(id, false, "Could not open " + tab.view.url + ": " + error)
                        return
                    }
                    tab.view.agentSnapshot((read, text) => {
                        const lead = "Opened “" + (tab.view.title || tab.view.url) + "” (" + tab.view.url + ")."
                        for (const id of ids) Sessions.browser.reply(id, true, read ? lead + "\n\n" + text : lead + " Take a browser_snapshot to read it.")
                    })
                }
                // A picked element goes to this session's message, wherever the user is now.
                function onPicked(pick, ticket) { session.panel.takePick(session.key, pick, ticket) }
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
                // Emulated sizes hang from the top, like a browser's device mode.
                y: tab.emulating ? stage.y + Theme.spaceXs : stage.y
                transformOrigin: Item.Top
                width: tab.emulating ? tab.emuW : stage.width
                height: tab.emulating ? tab.emuH : stage.height
                scale: tab.emulating ? Math.min(1, (stage.width - 2 * Theme.spaceXs) / tab.emuW,
                                                (stage.height - 2 * Theme.spaceXs) / tab.emuH) : 1
                active: tab.url.length > 0 && session.panel.available
                // The page gets the session's own profile before it loads anything.
                function load() {
                    if (active && !item && status !== Loader.Loading)
                        setSource("WebView.qml", { profile: session.ensureProfile() })
                }
                onActiveChanged: load()
                Component.onCompleted: load()
                onLoaded: item.url = tab.url
            }
            // The emulated window's edge (a white page on a light panel has none).
            Rectangle {
                visible: tab.emulating && loader.active
                width: loader.width * loader.scale + 2
                height: loader.height * loader.scale + 2
                x: loader.x + (loader.width - width) / 2
                y: loader.y - 1
                color: "transparent"
                border.width: 1
                border.color: Theme.border
            }
            EmptyState {
                anchors.fill: parent
                visible: !loader.active
                lookedFor: tab.lookedFor
            }
            // A page that could not load: our own page (Chromium's is a bare white sheet in
            // a dark app), with the reason and a retry; a local server offers the search.
            LoadError {
                anchors.fill: parent
                visible: loader.active && tab.view !== null && tab.view.loadError.length > 0
                view: tab.view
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

    component LoadError: Rectangle {
        id: failed
        property var view: null
        readonly property string address: view ? view.failedUrl : ""
        readonly property bool local: /^https?:\/\/(localhost|127\.|\[::1\]|0\.0\.0\.0)/i.test(address)
        color: Theme.bgApp
        // Takes the clicks: the failed page beneath gets none.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 2 * Theme.spaceXl, 320)
            spacing: Theme.spaceSm
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 44; height: 44; radius: 22
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                SxIcon { anchors.centerIn: parent; name: "alert"; size: Theme.sizeIconLg; color: Theme.textSecondary }
            }
            SxLabel {
                width: parent.width
                topPadding: Theme.spaceSm
                horizontalAlignment: Text.AlignHCenter
                text: failed.local ? qsTr("Nothing is running at this address") : qsTr("This page can't be reached")
                font.pixelSize: Theme.fontSizeLg
                font.weight: Theme.fontWeightMedium
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            SxLabel {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: failed.address.replace(/^[a-z]+:\/\//i, "").replace(/\/$/, "")
                textFormat: Text.PlainText
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeSm
                secondary: true
                elide: Text.ElideMiddle
            }
            SxLabel {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: failed.local ? qsTr("Start the dev server, then try again.") : (failed.view ? failed.view.loadError : "")
                textFormat: Text.PlainText
                muted: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            Item { width: 1; height: Theme.spaceXs }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.spaceSm
                SxButton {
                    text: qsTr("Try again")
                    iconName: "refresh"
                    variant: "primary"
                    onClicked: failed.view.retry()
                }
                SxButton {
                    visible: failed.local
                    text: session.panel.probing ? qsTr("Looking…") : qsTr("Detect dev server")
                    iconName: "search"
                    enabled: !session.panel.probing
                    onClicked: session.panel.detectDevServer()
                }
            }
        }
    }

    // An empty tab: what the browser is for, and the way to the dev server.
    component EmptyState: Item {
        id: empty
        property bool lookedFor: false
        readonly property bool available: session.panel.available
        readonly property bool busy: session.panel.probing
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
                text: empty.available ? qsTr("Browse with Skyrix") : qsTr("This build has no browser")
                font.pixelSize: Theme.fontSizeLg
                font.weight: Theme.fontWeightMedium
            }
            SxLabel {
                width: parent.width
                visible: empty.available
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("This session's own browser. Open your app here: the agent can read and use the page while you watch.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            Item { width: 1; height: Theme.spaceXs }
            SxButton {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: empty.available
                text: empty.busy ? qsTr("Looking…") : qsTr("Detect dev server")
                iconName: "search"
                enabled: !empty.busy
                onClicked: session.panel.detectDevServer()
            }
            SxLabel {
                width: parent.width
                // Room kept even while hidden: the content must not jump when it appears.
                visible: empty.available
                opacity: empty.lookedFor && !empty.busy ? 1 : 0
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
