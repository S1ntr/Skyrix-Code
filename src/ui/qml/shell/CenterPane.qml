import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Chat area + composer. Placeholder until the agent runtime (phase 2).
Rectangle {
    id: root
    color: Theme.bgApp
    property bool showLeftToggle: true
    property bool showRightToggle: true
    signal toggleLeft()
    signal toggleRight()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            SxIconButton {
                iconName: "panel-left"
                tooltip: qsTr("Toggle sidebar (Ctrl+B)")
                visible: root.showLeftToggle
                onClicked: root.toggleLeft()
            }
            SxLabel {
                text: qsTr("Design system tokens")
                font.weight: Theme.fontWeightMedium
                Layout.fillWidth: true
            }
            SxIconButton {
                iconName: "panel-right"
                tooltip: qsTr("Toggle right panel (Ctrl+Alt+B)")
                visible: root.showRightToggle
                onClicked: root.toggleRight()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        // Empty state
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Column {
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.spaceXl, 520)
                spacing: Theme.spaceLg

                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: "qrc:/qt/qml/Skyrix/assets/icon/icon-128.png"
                    sourceSize: Qt.size(56, 56)
                    opacity: 0.95
                }
                SxLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("What are we building?")
                    font.pixelSize: Theme.fontSize2xl
                    font.weight: Theme.fontWeightSemibold
                }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    secondary: true
                    text: qsTr("Pick an agent, describe the task, and Skyrix will plan, edit and verify it with you.")
                }
                Flow {
                    width: parent.width
                    spacing: Theme.spaceSm
                    Repeater {
                        model: [qsTr("Explain this codebase"), qsTr("Fix failing tests"),
                                qsTr("Add a settings screen"), qsTr("Review my diff")]
                        delegate: SxButton {
                            required property string modelData
                            text: modelData
                            iconName: "sparkle"
                        }
                    }
                }
            }
        }

        Composer {
            Layout.fillWidth: true
            Layout.maximumWidth: 860
            Layout.alignment: Qt.AlignHCenter
            Layout.margins: Theme.spaceLg
        }
    }
}
