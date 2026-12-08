import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// User-arranged status bar: items, order and visibility come from Prefs
// (Settings → Status bar). Only real data: anything not known shows "–" with a
// tooltip that says why (subscription limits arrive with Agent accounts, phase 5).
Rectangle {
    id: root
    implicitHeight: Theme.sizeStatusBar
    color: Theme.bgSidebar
    property bool preview: false   // rendered inside Settings as a live preview
    // Width that shows every enabled item (the preview scales down to it when space is short).
    readonly property real contentWidth: bar.implicitWidth + bar.anchors.leftMargin + bar.anchors.rightMargin
    property var items: Prefs.statusItems
    // The plan whose limits show: the one the current model runs on; with a model from an
    // API key, the plan used last.
    readonly property string modelService: {
        const m = Sessions.model || ""
        for (const s of ["claude", "codex", "gemini", "opencode", "antigravity"])
            if (m.startsWith("sub:" + s + ":")) return s
        return ""
    }
    property string planService: LayoutState.globalValue("statusBar.plan", "claude")
    onModelServiceChanged: if (modelService.length > 0 && modelService !== planService) {
        planService = modelService
        LayoutState.setGlobalValue("statusBar.plan", modelService)
    }
    Component.onCompleted: if (modelService.length > 0) planService = modelService
    function planName(service) {
        return service === "codex" ? "ChatGPT" : service === "gemini" ? "Gemini"
             : service === "opencode" ? "OpenCode" : service === "antigravity" ? "Antigravity" : "Claude"
    }
    signal paletteRequested()
    signal customizeRequested()
    signal notificationsRequested()
    property int unread: 0          // notifications since the centre was last open
    property bool notificationsOpen: false
    signal moveRequested(int from, int to) // preview drag, indexes into `items`

    property int dropIndex: -1
    // Dev hook (--open statusbar:drag): a frozen drag for screenshots.
    property int devDragIndex: -1
    property real devDragDx: 0
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what !== "drag" || !root.preview) return
            let from = -1, to = -1
            for (let i = 0; i < root.items.length; ++i) {
                if (root.items[i].id === "plan") from = i
                if (root.items[i].id === "spend") to = i
            }
            root.devDragIndex = from
            root.devDragDx = 60
            root.dropIndex = to
        }
    }
    // Index of the shown item under x (bar coordinates), nearest one at the ends.
    function slotAt(x, self) {
        let best = self, bestDist = Infinity
        for (let i = 0; i < rep.count; ++i) {
            const it = rep.itemAt(i)
            if (!it || !it.visible) continue
            const d = x < it.x ? it.x - x : x > it.x + it.width ? x - it.x - it.width : 0
            if (d < bestDist) { bestDist = d; best = i }
        }
        return best
    }

    // Where a dragged item will land: a signal line beside the target.
    Rectangle {
        readonly property var target: root.dropIndex >= 0 ? rep.itemAt(root.dropIndex) : null
        visible: target !== null && root.preview
        z: 2
        width: 2
        height: parent.height - 8
        y: 4
        radius: 1
        x: target ? bar.x + (root.draggingFrom() < root.dropIndex ? target.x + target.width + bar.spacing / 2 : target.x - bar.spacing / 2) - 1 : 0
        gradient: Gradient {
            GradientStop { position: 0; color: Theme.signalStart }
            GradientStop { position: 1; color: Theme.signalEnd }
        }
    }
    function draggingFrom() {
        for (let i = 0; i < rep.count; ++i) {
            const it = rep.itemAt(i)
            if (it && it.z > 0) return i
        }
        return -1
    }

    Rectangle { width: parent.width; height: 1; color: Theme.border; visible: !root.preview }

    // Whether item `index` still fits next to the ones before it and the buttons on the right.
    function fits(index, width, count) {
        const buttons = 2 * (Theme.sizeControlSm - 2) + 2 * bar.spacing
        let used = 0
        for (let i = 0; i <= index && i < count; ++i) {
            const it = rep.itemAt(i)
            if (it && it.active) used += it.implicitWidth + bar.spacing
        }
        return used <= width - buttons
    }

    RowLayout {
        id: bar
        anchors.fill: parent
        anchors.topMargin: root.preview ? 0 : 1
        anchors.leftMargin: Theme.spaceMd
        anchors.rightMargin: Theme.spaceSm
        spacing: root.preview ? Theme.spaceMd : Theme.spaceLg

        Repeater {
            id: rep
            model: root.items
            delegate: Loader {
                id: slot
                required property var modelData
                required property int index
                active: modelData.visible
                // Too narrow for all: the last items (by the user's order) step aside.
                visible: active && (root.preview || root.fits(index, bar.width, rep.count))
                Layout.alignment: Qt.AlignVCenter
                readonly property bool dragged: drag.pressed || root.devDragIndex === index
                z: dragged ? 1 : 0
                transform: Translate { x: drag.pressed ? drag.dx : slot.dragged ? root.devDragDx : 0 }
                sourceComponent: {
                    switch (modelData.id) {
                    case "branch": return branchItem
                    case "agent": return agentItem
                    case "context": return contextItem
                    case "plan": return planItem
                    case "claude": return claudeItem
                    case "codex": return codexItem
                    case "gemini": return geminiItem
                    case "opencode": return opencodeItem
                    case "antigravity": return antigravityItem
                    case "spend": return spendItem
                    case "palette": return paletteItem
                    }
                    return null
                }
                // Lifted look while dragged: covers the items it passes over.
                Rectangle {
                    visible: slot.dragged
                    z: -1
                    anchors.fill: parent
                    anchors.leftMargin: -Theme.spaceSm
                    anchors.rightMargin: -Theme.spaceSm
                    anchors.topMargin: -3
                    anchors.bottomMargin: -3
                    radius: Theme.radiusSm
                    color: Theme.bgElevated
                    border.width: 1
                    border.color: Theme.borderStrong
                }
                // Preview in Settings: drag an item sideways to move it.
                MouseArea {
                    id: drag
                    enabled: root.preview
                    visible: root.preview
                    anchors.fill: parent
                    anchors.margins: -Theme.spaceXs
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    preventStealing: true
                    property real startX: 0
                    property real dx: 0
                    onPressed: (mouse) => { startX = mapToItem(bar, mouse.x, 0).x; dx = 0 }
                    onPositionChanged: (mouse) => {
                        if (!pressed) return
                        const x = mapToItem(bar, mouse.x, 0).x
                        dx = x - startX
                        root.dropIndex = root.slotAt(x, slot.index)
                    }
                    onReleased: {
                        const to = root.dropIndex
                        root.dropIndex = -1
                        dx = 0
                        if (to >= 0 && to !== slot.index) root.moveRequested(slot.index, to)
                    }
                    onCanceled: { root.dropIndex = -1; dx = 0 }
                }
            }
        }

        Item { Layout.fillWidth: true }

        SxIconButton {
            visible: !root.preview
            iconName: "panel-bottom"
            size: Theme.sizeControlSm - 2
            iconSize: 13
            tooltip: qsTr("Customize status bar")
            onClicked: root.customizeRequested()
        }
        SxIconButton {
            visible: !root.preview
            id: bell
            iconName: "bell"
            size: Theme.sizeControlSm - 2
            iconSize: 13
            active: root.notificationsOpen
            tooltip: root.unread > 0 ? qsTr("Notifications (%1 new)").arg(root.unread) : qsTr("Notifications")
            onClicked: root.notificationsRequested()
            // New since last opened.
            Rectangle {
                visible: root.unread > 0
                width: 6; height: 6; radius: 3
                color: Theme.accent
                border.width: 1
                border.color: Theme.bgSidebar
                x: parent.width / 2 + 2
                y: parent.height / 2 - 6
            }
        }
    }

    component Seg: SxLabel {
        secondary: true
        font.pixelSize: Theme.fontSizeSm
        font.features: { "tnum": 1 }
    }
    // Limits of the service's active account (Settings → Subscriptions): the
    // 5-hour and/or weekly window, as the user chose for this item.
    component PlanUsage: Row {
        id: plan
        property string service
        property string name
        property var options: null
        readonly property var account: Accounts.active[service] || null
        readonly property bool showFive: !options || options.fiveHour !== false
        readonly property bool showWeek: !options || options.weekly !== false
        readonly property string who: account ? (account.label || account.email || name) : ""
        function hint(value, resets) {
            if (!account) return qsTr("No %1 account. Add one in Settings → Subscriptions.").arg(name)
            if (value < 0 && (service === "gemini" || service === "opencode" || service === "antigravity"))
                return qsTr("%1: %2 does not report plan limits").arg(who).arg(name)
            if (value < 0) return qsTr("%1: not reported yet").arg(who)
            return resets ? qsTr("%1 · resets %2").arg(who).arg(new Date(resets).toLocaleString(Qt.locale(), Locale.ShortFormat)) : who
        }
        spacing: Theme.spaceMd
        Usage {
            visible: plan.showFive
            label: plan.name + " " + qsTr("5h")
            value: plan.account ? plan.account.fiveHour : -1
            hint: plan.hint(value, plan.account ? plan.account.fiveHourResets : "")
        }
        Usage {
            visible: plan.showWeek
            label: plan.showFive ? qsTr("week") : plan.name + " " + qsTr("week")
            value: plan.account ? plan.account.weekly : -1
            hint: plan.hint(value, plan.account ? plan.account.weeklyResets : "")
        }
    }
    component Usage: Row {
        id: usage
        property string label
        property real value: -1 // < 0: unknown
        property string hint
        spacing: Theme.spaceXs + 1
        SxProgressRing { value: Math.max(0, usage.value); size: 12; thickness: 2; anchors.verticalCenter: parent.verticalCenter }
        Seg { text: usage.label + " " + (usage.value >= 0 ? Math.round(usage.value * 100) + "%" : "–") }
        HoverHandler { id: usageHover }
        SxToolTip { visible: usageHover.hovered && usage.hint.length > 0; text: usage.hint }
    }

    Component {
        id: branchItem
        Row {
            spacing: Theme.spaceXs
            SxIcon { name: "git-branch"; size: 13; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            Seg { text: Workspace.currentProject && Workspace.currentProject.branch ? Workspace.currentProject.branch : "–"; mono: true }
        }
    }
    Component {
        id: agentItem
        Row {
            spacing: Theme.spaceXs + 1
            SxIcon { name: "cpu"; size: 13; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            Seg {
                text: Workspace.modelInfo ? Workspace.modelInfo.label : Workspace.model || qsTr("No model")
                mono: Workspace.modelInfo ? Workspace.modelInfo.mono : true
            }
        }
    }
    Component {
        id: contextItem
        Row {
            id: ctx
            // The agent's own count when it gave one, as the composer's meter and Info show.
            readonly property var info: Sessions.contextInfo
            readonly property var detail: info.detail || ({})
            readonly property bool hasDetail: detail.categories !== undefined
            readonly property real tokens: hasDetail ? detail.total : info.tokens !== undefined ? info.tokens : -1
            readonly property real window: hasDetail && detail.window > 0 ? detail.window : info.window || 0
            readonly property bool known: tokens >= 0 && window > 0
            readonly property real fraction: known ? Math.min(1, tokens / window) : 0
            function compact(n) { return n >= 1e6 ? (n / 1e6).toFixed(1) + "M" : n >= 1e3 ? Math.round(n / 1e3) + "k" : String(n) }
            spacing: Theme.spaceXs + 1
            Rectangle {
                width: 32; height: 4; radius: 2
                color: Theme.bgActive
                anchors.verticalCenter: parent.verticalCenter
                Rectangle {
                    width: parent.width * ctx.fraction; height: parent.height; radius: 2
                    color: ctx.fraction > 0.9 ? Theme.danger : ctx.fraction > 0.75 ? Theme.warning : Theme.textSecondary
                }
            }
            Seg { text: ctx.known ? qsTr("Context %1%").arg(Math.round(ctx.fraction * 100)) : qsTr("Context –") }
            HoverHandler { id: ctxHover }
            SxToolTip {
                visible: ctxHover.hovered
                text: ctx.known ? qsTr("%1 of %2 tokens used by the last request").arg(ctx.compact(ctx.tokens)).arg(ctx.compact(ctx.window))
                    : ctx.tokens < 0 ? qsTr("No request in this session yet")
                    : qsTr("The provider does not report this model's context window")
            }
        }
    }
    Component { id: planItem; PlanUsage { service: root.planService; name: root.planName(root.planService); options: parent ? parent.modelData : null } }
    Component { id: claudeItem; PlanUsage { service: "claude"; name: "Claude"; options: parent ? parent.modelData : null } }
    Component { id: codexItem; PlanUsage { service: "codex"; name: "ChatGPT"; options: parent ? parent.modelData : null } }
    Component { id: geminiItem; PlanUsage { service: "gemini"; name: "Gemini"; options: parent ? parent.modelData : null } }
    Component { id: opencodeItem; PlanUsage { service: "opencode"; name: "OpenCode"; options: parent ? parent.modelData : null } }
    Component { id: antigravityItem; PlanUsage { service: "antigravity"; name: "Antigravity"; options: parent ? parent.modelData : null } }
    Component {
        id: spendItem
        Seg {
            readonly property real n: Stats.tokensToday
            text: qsTr("%1 tokens today").arg(n >= 1e6 ? (n / 1e6).toFixed(1) + "M" : n >= 1e3 ? Math.round(n / 1e3) + "k" : n)
        }
    }
    Component {
        id: paletteItem
        T.AbstractButton {
            implicitHeight: Theme.sizeStatusBar - 6
            implicitWidth: keys.implicitWidth + 2 * Theme.spaceXs
            hoverEnabled: true
            onClicked: root.paletteRequested()
            contentItem: Item { SxKeycap { id: keys; anchors.centerIn: parent; sequence: Commands.shortcuts["app.palette"] || "" } }
            background: Rectangle { radius: Theme.radiusXs; color: parent.hovered ? Theme.bgHover : "transparent" }
            SxToolTip { visible: parent.hovered; text: qsTr("Command palette") }
        }
    }
}
