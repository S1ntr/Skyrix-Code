import QtQuick
import QtQuick.Layouts
import Skyrix

// Right sidebar content. Real panels arrive in phase 4; created once and reparented
// between SplitView slot and drawer so their state survives breakpoint changes.
Rectangle {
    id: root
    property string tab: "browser"
    color: Theme.bgSurface

    readonly property var tabs: ({
        browser:  { title: qsTr("Browser"),  icon: "globe",    hint: qsTr("Embedded Chromium with DevTools and agent control (CDP).") },
        terminal: { title: qsTr("Terminal"), icon: "terminal", hint: qsTr("Tabs, splits and shell profiles. Output can be sent to the agent.") },
        files:    { title: qsTr("Files"),    icon: "folder",   hint: qsTr("Project tree with git status and fuzzy search.") },
        session:  { title: qsTr("Session"),  icon: "activity", hint: qsTr("Background tasks, context window usage, checkpoints.") }
    })
    readonly property var current: tabs[tab] || tabs.browser

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            SxIcon { name: root.current.icon; color: Theme.textSecondary }
            SxLabel {
                text: root.current.title
                font.weight: Theme.fontWeightSemibold
                Layout.fillWidth: true
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Column {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.spaceXl
                spacing: Theme.spaceSm
                SxIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    name: root.current.icon
                    size: 28
                    color: Theme.textMuted
                }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    text: root.current.hint
                }
            }
        }

        // Session tab preview: context window ring.
        RowLayout {
            visible: root.tab === "session"
            Layout.fillWidth: true
            Layout.margins: Theme.spaceMd
            spacing: Theme.spaceSm
            SxProgressRing { value: 0.42; size: 28; thickness: 3.5 }
            SxLabel { text: qsTr("Context window · 42 %"); secondary: true }
        }
    }
}
