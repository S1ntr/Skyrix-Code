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
    property var items: Prefs.statusItems
    signal paletteRequested()
    signal customizeRequested()

    Rectangle { width: parent.width; height: 1; color: Theme.border; visible: !root.preview }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: root.preview ? 0 : 1
        anchors.leftMargin: Theme.spaceMd
        anchors.rightMargin: Theme.spaceSm
        spacing: Theme.spaceLg

        Repeater {
            model: root.items
            delegate: Loader {
                required property var modelData
                active: modelData.visible
                visible: active
                Layout.alignment: Qt.AlignVCenter
                sourceComponent: {
                    switch (modelData.id) {
                    case "branch": return branchItem
                    case "agent": return agentItem
                    case "context": return contextItem
                    case "claude": return claudeItem
                    case "codex": return codexItem
                    case "spend": return spendItem
                    case "palette": return paletteItem
                    }
                    return null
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
            iconName: "bell"
            size: Theme.sizeControlSm - 2
            iconSize: 13
            tooltip: qsTr("Notifications")
        }
    }

    component Seg: SxLabel {
        secondary: true
        font.pixelSize: Theme.fontSizeSm
        font.features: { "tnum": 1 }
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
            readonly property real tokens: Sessions.contextTokens
            readonly property real window: Sessions.contextWindow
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
    Component {
        id: claudeItem
        Row {
            spacing: Theme.spaceMd
            Usage { label: qsTr("Claude 5h"); hint: qsTr("Connect a Claude subscription in Settings → Agent accounts to see its limits") }
            Usage { label: qsTr("week"); hint: qsTr("Connect a Claude subscription in Settings → Agent accounts to see its limits") }
        }
    }
    Component { id: codexItem; Usage { label: "Codex"; hint: qsTr("Connect a ChatGPT plan in Settings → Agent accounts to see its limits") } }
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
            contentItem: Item { SxKeycap { id: keys; anchors.centerIn: parent; sequence: "Ctrl+K" } }
            background: Rectangle { radius: Theme.radiusXs; color: parent.hovered ? Theme.bgHover : "transparent" }
            SxToolTip { visible: parent.hovered; text: qsTr("Command palette") }
        }
    }
}
