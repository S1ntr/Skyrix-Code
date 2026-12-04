import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Provider, model, branch | usage limits, spend, palette. Values are placeholders
// until UsageService (phase 6).
Rectangle {
    id: root
    implicitHeight: Theme.sizeStatusBar
    color: Theme.bgSidebar
    signal paletteRequested()

    Rectangle { width: parent.width; height: 1; color: Theme.border }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.leftMargin: Theme.spaceMd
        anchors.rightMargin: Theme.spaceSm
        spacing: Theme.spaceMd

        Row {
            spacing: Theme.spaceXs + 2
            Rectangle {
                width: 6; height: 6; radius: 3
                color: Theme.success
                anchors.verticalCenter: parent.verticalCenter
            }
            Seg { text: "Anthropic" }
        }
        Seg { text: "claude-opus-5-5"; mono: true }
        Divider {}
        Row {
            spacing: Theme.spaceXs
            SxIcon { name: "git-branch"; size: 13; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
            Seg { text: "main"; mono: true }
        }

        Item { Layout.fillWidth: true }

        Usage { label: qsTr("5h"); value: 0.34 }
        Usage { label: qsTr("Week"); value: 0.81 }
        Usage { label: "Codex"; value: -1 }
        Divider {}
        Seg { text: qsTr("$1.42 today") }
        Divider {}

        T.AbstractButton {
            implicitHeight: Theme.sizeStatusBar - 6
            implicitWidth: keys.implicitWidth + 2 * Theme.spaceXs
            hoverEnabled: true
            onClicked: root.paletteRequested()
            contentItem: Item { SxKeycap { id: keys; anchors.centerIn: parent; sequence: "Ctrl+K" } }
            background: Rectangle { radius: Theme.radiusXs; color: parent.hovered ? Theme.bgHover : "transparent" }
            SxToolTip { visible: parent.hovered; text: qsTr("Command palette") }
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
    }
    component Divider: Rectangle {
        implicitWidth: 1
        implicitHeight: 12
        color: Theme.borderStrong
    }
    component Usage: Row {
        id: usage
        property string label
        property real value
        spacing: Theme.spaceXs + 1
        SxProgressRing { value: usage.value; size: 12; thickness: 2; anchors.verticalCenter: parent.verticalCenter }
        SxLabel {
            text: usage.label + "  " + (usage.value >= 0 ? Math.round(usage.value * 100) + "%" : "–")
            secondary: true
            font.pixelSize: Theme.fontSizeSm
            font.features: { "tnum": 1 }
        }
    }
}
