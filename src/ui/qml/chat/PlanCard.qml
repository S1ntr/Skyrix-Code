import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Plan mode: the agent's plan waiting for the user. Docked above the composer like the
// other "your move" cards: the plan to read (scrolls when long), the mode to build it
// in, approve; or say what should change and the agent revises it.
// plan: {title, plan (Markdown), cli}
Rectangle {
    id: root
    property var plan: ({})
    property string buildMode: "auto"
    signal approve(string mode)
    signal revise(string feedback)

    readonly property bool active: plan && plan.plan !== undefined
    visible: active
    implicitHeight: visible ? col.implicitHeight + 2 * Theme.spaceMd : 0
    radius: Theme.radiusLg
    color: Theme.bgSurface
    border.width: 1
    border.color: Theme.borderStrong
    onActiveChanged: { feedback.text = ""; changing = false }
    property bool changing: false // the "what should change" field is open

    SxSignalLine {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.radius
        anchors.rightMargin: root.radius
        anchors.topMargin: -1
        running: root.visible
    }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceSm

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxIcon { name: "plan"; size: Theme.sizeIconMd; color: Theme.accent }
            SxLabel {
                Layout.fillWidth: true
                text: root.active ? root.plan.title : ""
                font.weight: Theme.fontWeightSemibold
                elide: Text.ElideRight
            }
            SxLabel { text: qsTr("Ready for review"); muted: true; font.pixelSize: Theme.fontSizeSm }
        }

        // The plan itself.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.min(planText.implicitHeight + 2 * Theme.spaceSm, 300)
            radius: Theme.radiusMd
            color: Theme.bgApp
            Flickable {
                id: planFlick
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                contentHeight: planText.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                T.ScrollBar.vertical: SxScrollBar {}
                SxNestedWheel { flickable: planFlick }
                MarkdownView {
                    id: planText
                    width: planFlick.width - Theme.spaceSm
                    markdown: root.active ? root.plan.plan : ""
                    fontSize: Theme.fontSizeMd
                }
            }
        }

        // Approve: in which mode the agent builds it.
        RowLayout {
            visible: !root.changing
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Build in"); secondary: true; font.pixelSize: Theme.fontSizeSm }
            SxSegmented {
                // Full auto only once the user allowed it (Settings → Advanced).
                options: [
                    { id: "ask",  label: qsTr("Ask") },
                    { id: "auto", label: qsTr("Auto-edit") },
                    { id: "full", label: qsTr("Full auto") }
                ].filter(o => o.id !== "full" || Sessions.fullAutoAllowed)
                currentId: root.buildMode
                onPicked: (id) => root.buildMode = id
            }
            Item { Layout.fillWidth: true }
            SxButton {
                text: qsTr("Change it")
                variant: "ghost"
                onClicked: { root.changing = true; feedback.forceActiveFocus() }
            }
            SxButton {
                objectName: "plan:approve"
                text: qsTr("Approve plan")
                iconName: "check"
                variant: "primary"
                onClicked: root.approve(root.buildMode)
            }
        }

        // Ask for changes: what the plan is missing.
        RowLayout {
            visible: root.changing
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxTextField {
                id: feedback
                Layout.fillWidth: true
                placeholderText: qsTr("What should change in the plan?")
                onAccepted: if (text.trim().length > 0) root.revise(text.trim())
                Keys.onEscapePressed: root.changing = false
            }
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: root.changing = false }
            SxButton {
                text: qsTr("Send")
                variant: "primary"
                enabled: feedback.text.trim().length > 0
                onClicked: root.revise(feedback.text.trim())
            }
        }
    }
}
