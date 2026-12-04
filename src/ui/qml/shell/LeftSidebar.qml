import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Project switcher, new session, sessions grouped by recency.
// Placeholder data until SessionManager lands (phase 2).
Rectangle {
    id: root
    color: Theme.bgSidebar
    signal newSessionRequested()
    signal collapseRequested()

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        // Project switcher
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceXs

            T.AbstractButton {
                id: switcher
                Layout.fillWidth: true
                implicitHeight: Theme.sizeControlMd + 2
                hoverEnabled: true
                contentItem: RowLayout {
                    spacing: Theme.spaceSm
                    Image {
                        source: "qrc:/qt/qml/Skyrix/assets/icon/icon-64.png"
                        sourceSize: Qt.size(18, 18)
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                        Layout.leftMargin: Theme.spaceXs + 2
                    }
                    SxLabel {
                        text: "skyrix-code"
                        font.weight: Theme.fontWeightSemibold
                        Layout.fillWidth: false
                    }
                    SxIcon { name: "chevron-down"; size: Theme.sizeIconSm; color: Theme.textMuted }
                    Item { Layout.fillWidth: true }
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: switcher.hovered ? Theme.bgHover : "transparent"
                }
            }
            SxIconButton {
                iconName: "panel-left"
                tooltip: qsTr("Hide sidebar")
                onClicked: root.collapseRequested()
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceXxs

            SidebarRow {
                Layout.fillWidth: true
                iconName: "plus"
                text: qsTr("New session")
                shortcut: "Ctrl+N"
                onClicked: root.newSessionRequested()
            }
            SxTextField {
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceXs
                iconName: "search"
                placeholderText: qsTr("Search sessions")
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.spaceMd
            contentHeight: groups.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: groups
                width: parent.width
                spacing: Theme.spaceLg

                Repeater {
                    model: [
                        { label: qsTr("Today"), items: [
                            { title: "Design system tokens", agent: "Skyrix", time: "2m", running: true, active: false },
                            { title: "Provider registry", agent: "Claude Code", time: "2h", running: false, active: false }
                        ] },
                        { label: qsTr("Yesterday"), items: [
                            { title: "Terminal spike with ConPTY", agent: "Codex", time: "Wed", running: false, active: false },
                            { title: "CI matrix for macOS", agent: "Skyrix", time: "Wed", running: false, active: false }
                        ] }
                    ]
                    delegate: Column {
                        id: group
                        required property var modelData
                        width: groups.width
                        spacing: Theme.spaceXxs

                        SxLabel {
                            x: Theme.spaceLg + 2
                            height: 22
                            text: group.modelData.label
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Theme.fontWeightMedium
                        }
                        Repeater {
                            model: group.modelData.items
                            delegate: SessionRow {
                                required property var modelData
                                x: Theme.spaceSm
                                width: groups.width - 2 * Theme.spaceSm
                                title: modelData.title
                                agent: modelData.agent
                                time: modelData.time
                                running: modelData.running
                                active: modelData.active
                            }
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        SidebarRow {
            Layout.fillWidth: true
            Layout.margins: Theme.spaceSm
            iconName: "settings"
            text: qsTr("Settings")
            shortcut: "Ctrl+,"
        }
    }
}
