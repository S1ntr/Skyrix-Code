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
        color: Theme.signalStart
    }
    function draggingFrom() {
        for (let i = 0; i < rep.count; ++i) {
            const it = rep.itemAt(i)
            if (it && it.z > 0) return i
        }
        return -1
    }

    Rectangle { width: parent.width; height: 1; color: Theme.border; visible: !root.preview }

    // Index of the first item on screen (no divider before it).
    readonly property int firstShown: {
        rep.count // re-evaluate when the items change
        for (let i = 0; i < root.items.length; ++i) if (root.items[i].visible) return i
        return -1
    }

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
                // A hairline between neighbouring items keeps the groups apart.
                Rectangle {
                    visible: !slot.dragged && slot.index > root.firstShown
                    x: -Math.round(bar.spacing / 2) - 1
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: Theme.fontSizeSm
                    color: Theme.border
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
    // Width of the widest percentage, so values never shift their neighbours.
    TextMetrics { id: pctMetrics; font.family: Theme.fontUiResolved; font.pixelSize: Theme.fontSizeSm; text: "100%" }

    // Limits of the service's active account (Settings → Subscriptions): the
    // 5-hour and/or weekly window, as the user chose for this item. The service name
    // once, then each window as its own meter: "Claude  5h ▬▬ 38%  Week ▬▬ 27%".
    component PlanUsage: Row {
        id: plan
        property string service
        property string name
        property var options: null
        readonly property var account: Accounts.active[service] || null
        readonly property real five: account ? account.fiveHour : -1
        readonly property real week: account ? account.weekly : -1
        readonly property real month: account ? account.monthly : -1 // OpenCode Go
        readonly property bool known: five >= 0 || week >= 0 || month >= 0
        // A plan without limits (OpenCode Free, Zen) or a CLI that tells none: said in a word.
        readonly property string without: !account || known ? ""
            : service === "opencode" ? account.plan.charAt(0).toUpperCase() + account.plan.slice(1)
            : service === "gemini" ? "–" : ""
        // The windows the user picked; one this plan does not have stays away (Antigravity's
        // free tier has only the weekly one), unless it is the only one picked.
        readonly property bool wantsFive: !options || options.fiveHour !== false
        readonly property bool wantsWeek: !options || options.weekly !== false
        readonly property bool showFive: without === "" && (known ? five >= 0 && (wantsFive || week < 0) : wantsFive)
        readonly property bool showWeek: without === "" && (known ? week >= 0 && (wantsWeek || five < 0) : wantsWeek)
        readonly property string who: account ? (account.label || account.email || name) : ""
        function hint(window, value, resets) {
            if (!account) return qsTr("No %1 account. Add one in Settings → Subscriptions.").arg(name)
            if (service === "opencode" && !known) {
                if (account.limitsError) return qsTr("%1 · %2").arg(who).arg(account.limitsError)
                if (account.plan === "free") return qsTr("OpenCode's free models have no plan limits")
                if (account.plan.split(", ").includes("go")) return qsTr("Add the Go API key in Settings → Subscriptions to see the limits")
                return qsTr("%1: this plan has no limits, it is paid by use").arg(who)
            }
            if (value < 0 && service === "gemini")
                return qsTr("%1: %2 does not report plan limits").arg(who).arg(name)
            if (value < 0) return qsTr("%1: not reported yet").arg(who)
            const used = qsTr("%1 limit: %2% used").arg(window).arg(Math.round(value * 100))
            return resets ? qsTr("%1 · %2 · resets %3").arg(who).arg(used)
                                .arg(new Date(resets).toLocaleString(Qt.locale(), Locale.ShortFormat))
                          : qsTr("%1 · %2").arg(who).arg(used)
        }
        spacing: Theme.spaceMd
        Seg {
            anchors.verticalCenter: parent.verticalCenter
            text: plan.name
            color: Theme.textSecondary
            font.weight: Theme.fontWeightMedium
        }
        Seg {
            id: withoutText
            visible: plan.without.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: plan.without
            muted: true
            HoverHandler { id: withoutHover }
            SxToolTip { visible: withoutHover.hovered; text: plan.hint("", -1, "") }
        }
        Usage {
            visible: plan.showFive
            label: qsTr("5h")
            value: plan.account ? plan.account.fiveHour : -1
            hint: plan.hint(qsTr("5-hour"), value, plan.account ? plan.account.fiveHourResets : "")
        }
        Usage {
            visible: plan.showWeek
            label: qsTr("Week")
            value: plan.account ? plan.account.weekly : -1
            hint: plan.hint(qsTr("Weekly"), value, plan.account ? plan.account.weeklyResets : "")
        }
        Usage {
            visible: plan.month >= 0 && plan.wantsWeek
            label: qsTr("Month")
            value: plan.month
            hint: plan.hint(qsTr("Monthly"), value, plan.account ? plan.account.monthlyResets : "")
        }
    }
    // One meter: muted label, a short bar, the percentage. Amber from 75 %, red from 90 %.
    component Usage: Row {
        id: usage
        property string label
        property real value: -1 // < 0: unknown
        property string hint
        readonly property real fraction: Math.max(0, Math.min(1, value))
        readonly property color tone: value >= 0.9 ? Theme.danger : value >= 0.75 ? Theme.warning : Theme.textSecondary
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        spacing: Theme.spaceXs + 2
        Seg { anchors.verticalCenter: parent.verticalCenter; text: usage.label; muted: true }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 28; height: 4; radius: 2
            color: Theme.bgActive
            Rectangle {
                visible: usage.value > 0
                width: Math.max(height, parent.width * usage.fraction); height: parent.height; radius: 2
                color: usage.tone
                Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
            }
        }
        Seg {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.ceil(pctMetrics.advanceWidth)
            text: usage.value >= 0 ? Math.round(usage.value * 100) + "%" : "–"
            color: usage.value >= 0.75 ? usage.tone : Theme.textSecondary
        }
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
        Usage {
            id: ctx
            // The agent's own count when it gave one, as the composer's meter and Info show.
            readonly property var info: Sessions.contextInfo
            readonly property var detail: info.detail || ({})
            readonly property bool hasDetail: detail.categories !== undefined
            readonly property real tokens: hasDetail ? detail.total : info.tokens !== undefined ? info.tokens : -1
            readonly property real window: hasDetail && detail.window > 0 ? detail.window : info.window || 0
            readonly property bool known: tokens >= 0 && window > 0
            function compact(n) { return n >= 1e6 ? (n / 1e6).toFixed(1) + "M" : n >= 1e3 ? Math.round(n / 1e3) + "k" : String(n) }
            label: qsTr("Context")
            value: known ? Math.min(1, tokens / window) : -1
            hint: known ? qsTr("%1 of %2 tokens used by the last request").arg(compact(tokens)).arg(compact(window))
                : tokens < 0 ? qsTr("No request in this session yet")
                : qsTr("The provider does not report this model's context window")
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
        Row {
            readonly property real n: Stats.tokensToday
            spacing: Theme.spaceXs + 2
            Seg { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Today"); muted: true }
            Seg {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("%1 tokens").arg(parent.n >= 1e6 ? (parent.n / 1e6).toFixed(1) + "M" : parent.n >= 1e3 ? Math.round(parent.n / 1e3) + "k" : parent.n)
            }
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
