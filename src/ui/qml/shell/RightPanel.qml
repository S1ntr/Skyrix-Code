import QtQuick
import QtQuick.Layouts
import Skyrix

// Side panel. Each panel is created once and kept (StackLayout), and the whole panel
// is reparented between the SplitView slot and the drawer, so state survives
// breakpoint changes.
Rectangle {
    id: root
    property string tab: "browser"
    color: Theme.bgApp

    readonly property var tabs: ({
        browser:  { title: qsTr("Browser"),  icon: "globe",    empty: qsTr("No page open") },
        terminal: { title: qsTr("Terminal"), icon: "terminal", empty: qsTr("No terminal running") },
        files:    { title: qsTr("Files"),    icon: "folder" },
        editor:   { title: qsTr("Editor"),   icon: "file" },
        session:  { title: qsTr("Session"),  icon: "activity" }
    })
    readonly property var current: tabs[tab] || tabs.browser
    readonly property var order: ["browser", "terminal", "files", "editor", "session"]

    Rectangle { width: 1; height: parent.height; color: Theme.border }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            SxLabel {
                text: root.current.title
                font.weight: Theme.fontWeightMedium
                Layout.fillWidth: true
            }
            SxIconButton {
                visible: root.tab === "files" && Files.root.length > 0
                iconName: "refresh"
                tooltip: qsTr("Refresh")
                onClicked: filesPanel.refresh()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: Math.max(0, root.order.indexOf(root.tab))

            EmptyPanel { info: root.tabs.browser }
            EmptyPanel { info: root.tabs.terminal }
            FilesPanel { id: filesPanel; active: root.tab === "files" && root.visible }
            EditorPanel {}
            SessionPanel {}
        }
    }

    component EmptyPanel: Item {
        property var info
        Column {
            anchors.centerIn: parent
            width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
            spacing: Theme.spaceSm
            SxIcon { name: parent.parent.info.icon; size: 20; color: Theme.textMuted }
            SxLabel {
                width: parent.width
                text: parent.parent.info.empty
                font.weight: Theme.fontWeightMedium
                topPadding: Theme.spaceXs
            }
        }
    }
}
