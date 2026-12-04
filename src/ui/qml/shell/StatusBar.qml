import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// User-arranged status bar: items, order and visibility come from Prefs
// (Settings → Status bar). Values are placeholders until UsageService (phase 6).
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
        property real value
        spacing: Theme.spaceXs + 1
        SxProgressRing { value: usage.value; size: 12; thickness: 2; anchors.verticalCenter: parent.verticalCenter }
        Seg { text: usage.label + " " + (usage.value >= 0 ? Math.round(usage.value * 100) + "%" : "–") }
    }

    Component {
        id: branchItem
        Row {
            spacing: Theme.spaceXs
            SxIcon { name: "git-branch"; size: 13; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            Seg { text: Workspace.currentProject ? Workspace.currentProject.branch : "–"; mono: true }
        }
    }
    Component {
        id: agentItem
        Row {
            spacing: Theme.spaceXs + 1
            SxIcon { name: "bot"; size: 13; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            Seg { text: Workspace.labelOf(Workspace.agents, Workspace.agent) }
            Seg { text: Workspace.model; mono: true; color: Theme.textMuted }
        }
    }
    Component {
        id: contextItem
        Row {
            spacing: Theme.spaceXs + 1
            Rectangle {
                width: 32; height: 4; radius: 2
                color: Theme.bgActive
                anchors.verticalCenter: parent.verticalCenter
                Rectangle { width: parent.width * 0.42; height: parent.height; radius: 2; color: Theme.textSecondary }
            }
            Seg { text: qsTr("Context 42%") }
        }
    }
    Component { id: claudeItem; Row { spacing: Theme.spaceMd; Usage { label: qsTr("Claude 5h"); value: 0.34 } Usage { label: qsTr("week"); value: 0.81 } } }
    Component { id: codexItem; Usage { label: "Codex"; value: -1 } }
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
