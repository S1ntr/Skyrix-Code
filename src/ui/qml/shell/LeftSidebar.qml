import QtQuick
import QtQuick.Layouts
import Skyrix

// Projects + sessions. Placeholder data until SessionManager lands (phase 2).
Rectangle {
    id: root
    color: Theme.bgSidebar
    signal newSessionRequested()

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceMd

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            Image {
                source: "qrc:/qt/qml/Skyrix/assets/icon/icon-64.png"
                sourceSize: Qt.size(20, 20)
                Layout.preferredWidth: 20
                Layout.preferredHeight: 20
            }
            SxLabel {
                text: "Skyrix"
                font.pixelSize: Theme.fontSizeLg
                font.weight: Theme.fontWeightSemibold
                Layout.fillWidth: true
            }
            SxIconButton {
                iconName: "plus"
                tooltip: qsTr("New session (Ctrl+N)")
                onClicked: root.newSessionRequested()
            }
        }

        SxTextField {
            Layout.fillWidth: true
            iconName: "search"
            placeholderText: qsTr("Search sessions")
        }

        SxLabel {
            text: qsTr("PROJECTS")
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.weight: Theme.fontWeightSemibold
            font.letterSpacing: 0.6
            Layout.topMargin: Theme.spaceXs
        }

        Repeater {
            model: [
                { name: "skyrix-code", active: true },
                { name: "website", active: false }
            ]
            delegate: SidebarRow {
                required property var modelData
                Layout.fillWidth: true
                iconName: "folder"
                text: modelData.name
                active: modelData.active
            }
        }

        SxLabel {
            text: qsTr("SESSIONS")
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.weight: Theme.fontWeightSemibold
            font.letterSpacing: 0.6
            Layout.topMargin: Theme.spaceSm
        }

        Repeater {
            model: [
                { title: "Design system tokens", meta: "Skyrix · now", active: true },
                { title: "Provider registry", meta: "Claude Code · 2h", active: false },
                { title: "Terminal spike", meta: "Codex · yesterday", active: false }
            ]
            delegate: SidebarRow {
                required property var modelData
                Layout.fillWidth: true
                iconName: "message"
                text: modelData.title
                subtitle: modelData.meta
                active: modelData.active
            }
        }

        Item { Layout.fillHeight: true }

        SidebarRow {
            Layout.fillWidth: true
            iconName: "settings"
            text: qsTr("Settings")
        }
    }
}
