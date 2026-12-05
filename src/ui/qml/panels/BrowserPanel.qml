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
            readonly property var pg: pages.count > index ? pages.itemAt(index) : null
            iconName: "globe"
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
        tabs.append({ number: serial, startUrl: url })
        current = tabs.count - 1
    }
    function closeTab(i) {
        tabs.remove(i)
        if (current >= tabs.count) current = Math.max(0, tabs.count - 1)
    }
    Component.onCompleted: if (tabs.count === 0) newTab("")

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
    }

    // Dev hooks: --open panel:browser (a local page), panel:browser:empty (the empty tab).
    Connections {
        target: Workspace
        function onDevOpen(what) {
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
                id: moreBtn
                iconName: "more"
                size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                tooltip: moreMenu.visible ? "" : qsTr("More") // never over its own menu
                onClicked: moreMenu.popup(moreBtn, 0, moreBtn.height + Theme.spaceXxs)
            }
        }
        // Page load progress: the signal line on the hairline.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Rectangle { anchors.fill: parent; color: Theme.border }
            SxSignalLine {
                visible: root.view !== null && root.view.loading
                width: parent.width * (root.view ? Math.max(0.08, root.view.loadProgress / 100) : 0)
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
                    // Created on first use only: WebEngine is heavy and starts a process.
                    Loader {
                        id: loader
                        anchors.fill: parent
                        active: tab.url.length > 0 && root.available
                        source: "WebView.qml"
                        onLoaded: item.url = tab.url
                    }
                    EmptyState {
                        anchors.fill: parent
                        visible: !loader.active
                        lookedFor: tab.lookedFor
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
