import QtQuick
import QtQuick.Layouts
import Skyrix

// Session canvas. Empty session: the composer is the hero, centred.
// With messages (phase 2) the composer docks at the bottom of the chat column.
Rectangle {
    id: root
    color: Theme.bgApp
    property bool leftCollapsed: false
    property bool hasMessages: false
    property bool busy: false
    signal toggleLeft()
    signal toggleRight()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            SxIconButton {
                visible: root.leftCollapsed
                iconName: "panel-left"
                tooltip: qsTr("Show sidebar")
                onClicked: root.toggleLeft()
            }
            SxLabel {
                text: qsTr("New session")
                font.weight: Theme.fontWeightMedium
            }
            SxSignalDot { visible: root.busy; running: root.busy; size: 6 }
            Item { Layout.fillWidth: true }
            SxIconButton {
                iconName: "panel-right"
                tooltip: qsTr("Toggle side panel")
                onClicked: root.toggleRight()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        // Empty state: the composer is the most characteristic object here.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Column {
                id: hero
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: -Theme.spaceXxxl
                width: Math.min(parent.width - 2 * Theme.spaceXl, 680)
                spacing: Theme.spaceXl

                Column {
                    width: parent.width
                    spacing: Theme.spaceSm
                    SxLabel {
                        width: parent.width
                        text: qsTr("New session in skyrix-code")
                        font.pixelSize: Theme.fontSize3xl
                        font.weight: Theme.fontWeightSemibold
                        font.letterSpacing: -0.6
                    }
                    SxLabel {
                        width: parent.width
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        secondary: true
                        font.pixelSize: Theme.fontSizeLg
                        lineHeight: 1.4
                        text: qsTr("Describe a change. The agent plans it, edits the files and runs the checks, asking before it touches anything.")
                    }
                }

                Composer {
                    width: parent.width
                    large: true
                    busy: root.busy
                }

                Column {
                    width: parent.width
                    spacing: Theme.spaceXxs
                    SxLabel {
                        height: 24
                        text: qsTr("Start from")
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Theme.fontWeightMedium
                        leftPadding: Theme.spaceSm + 2
                    }
                    Repeater {
                        model: [
                            { icon: "search",   text: qsTr("Explain how this codebase is structured") },
                            { icon: "activity", text: qsTr("Find out why the tests fail and fix them") },
                            { icon: "git-branch", text: qsTr("Review the changes on this branch") }
                        ]
                        delegate: SidebarRow {
                            required property var modelData
                            width: hero.width
                            iconName: modelData.icon
                            text: modelData.text
                        }
                    }
                }
            }
        }
    }
}
