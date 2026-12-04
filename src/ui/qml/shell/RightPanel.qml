import QtQuick
import QtQuick.Layouts
import Skyrix

// Side panel content. Real panels arrive in phase 4; created once and reparented
// between SplitView slot and drawer so their state survives breakpoint changes.
Rectangle {
    id: root
    property string tab: "browser"
    color: Theme.bgApp

    readonly property var tabs: ({
        browser:  { title: qsTr("Browser"),  icon: "globe",
                    empty: qsTr("No page open"),
                    hint: qsTr("Open your dev server here. The agent can click, type and read the page while you watch.") },
        terminal: { title: qsTr("Terminal"), icon: "terminal",
                    empty: qsTr("No terminal running"),
                    hint: qsTr("Shells run in the project folder. Send any output to the agent with one click.") },
        files:    { title: qsTr("Files"),    icon: "folder",
                    empty: qsTr("No project open"),
                    hint: qsTr("The project tree shows git status. Drag a file into the composer to mention it.") },
        session:  { title: qsTr("Session"),  icon: "activity",
                    empty: qsTr("Nothing running"),
                    hint: qsTr("Background tasks, context window usage and checkpoints of this session appear here.") }
    })
    readonly property var current: tabs[tab] || tabs.browser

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
            SxIconButton { iconName: "plus"; tooltip: qsTr("New %1 tab").arg(root.current.title.toLowerCase()); visible: root.tab === "browser" || root.tab === "terminal" }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        // Session tab: context window preview
        ColumnLayout {
            visible: root.tab === "session"
            Layout.fillWidth: true
            Layout.margins: Theme.spaceLg
            spacing: Theme.spaceSm
            RowLayout {
                Layout.fillWidth: true
                SxLabel { text: qsTr("Context window"); secondary: true; Layout.fillWidth: true }
                SxLabel { text: "84k / 200k"; mono: true; muted: true; font.pixelSize: Theme.fontSizeSm }
            }
            Rectangle {
                Layout.fillWidth: true
                height: 6
                radius: 3
                color: Theme.bgActive
                Row {
                    anchors.fill: parent
                    Repeater {
                        model: [ { v: 0.08, o: 1.0 }, { v: 0.12, o: 0.75 }, { v: 0.22, o: 0.5 } ]
                        delegate: Rectangle {
                            required property var modelData
                            width: parent.width * modelData.v
                            height: parent.height
                            color: Theme.textSecondary
                            opacity: modelData.o
                        }
                    }
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spaceMd
                Repeater {
                    model: [ { n: qsTr("System and tools"), o: 1.0 }, { n: qsTr("Files"), o: 0.75 }, { n: qsTr("Conversation"), o: 0.5 } ]
                    delegate: Row {
                        required property var modelData
                        spacing: Theme.spaceXs + 1
                        Rectangle { width: 8; height: 8; radius: 2; color: Theme.textSecondary; opacity: modelData.o; anchors.verticalCenter: parent.verticalCenter }
                        SxLabel { text: modelData.n; muted: true; font.pixelSize: Theme.fontSizeSm }
                    }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Column {
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
                spacing: Theme.spaceSm
                SxIcon {
                    name: root.current.icon
                    size: 20
                    color: Theme.textMuted
                }
                SxLabel {
                    width: parent.width
                    text: root.current.empty
                    font.weight: Theme.fontWeightMedium
                    topPadding: Theme.spaceXs
                }
                SxLabel {
                    width: parent.width
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    lineHeight: 1.35
                    text: root.current.hint
                }
            }
        }
    }
}
