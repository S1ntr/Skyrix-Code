import QtQuick
import QtQuick.Layouts
import Skyrix

// Provider · model · usage rings · git branch · notifications. Values are placeholders
// until UsageService (phase 6).
Rectangle {
    id: root
    implicitHeight: Theme.sizeStatusBar
    color: Theme.bgSidebar
    signal paletteRequested()

    Rectangle { width: parent.width; height: 1; color: Theme.border }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.spaceMd
        anchors.rightMargin: Theme.spaceMd
        spacing: Theme.spaceLg

        Row {
            spacing: Theme.spaceXs
            Rectangle {
                width: 7; height: 7; radius: 4
                color: Theme.success
                anchors.verticalCenter: parent.verticalCenter
            }
            Item { width: 2; height: 1 }
            SxLabel { text: "Anthropic · claude-opus-5-5"; secondary: true; font.pixelSize: Theme.fontSizeSm }
        }

        Row {
            spacing: Theme.spaceXs
            SxIcon { name: "git-branch"; size: Theme.sizeIconSm; anchors.verticalCenter: parent.verticalCenter }
            SxLabel { text: "main"; secondary: true; font.pixelSize: Theme.fontSizeSm }
        }

        Item { Layout.fillWidth: true }

        UsageChip { label: "5h"; value: 0.34 }
        UsageChip { label: qsTr("week"); value: 0.81 }
        UsageChip { label: "Codex"; value: -1 }
        SxLabel { text: "$1.42 " + qsTr("today"); secondary: true; font.pixelSize: Theme.fontSizeSm }

        SxIconButton {
            iconName: "command"
            size: Theme.sizeControlSm
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("Command palette (Ctrl+K)")
            onClicked: root.paletteRequested()
        }
        SxIconButton {
            iconName: "bell"
            size: Theme.sizeControlSm
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("Notifications")
        }
    }

    component UsageChip: Row {
        property string label
        property real value
        spacing: Theme.spaceXs
        SxProgressRing { value: parent.value; size: 13; thickness: 2; anchors.verticalCenter: parent.verticalCenter }
        SxLabel {
            text: parent.label + (parent.value >= 0 ? " " + Math.round(parent.value * 100) + "%" : " —")
            secondary: true
            font.pixelSize: Theme.fontSizeSm
        }
    }
}
