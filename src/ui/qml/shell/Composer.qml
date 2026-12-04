import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Prompt composer. Run settings (agent, model, thinking, permissions) sit in the
// bottom row; the signal line on the top edge lights up on focus and travels
// while the agent is working (`busy`).
Rectangle {
    id: root
    property bool busy: false
    property bool large: false
    property string placeholder: qsTr("Describe the change you want")
    signal submitted(string text)
    readonly property bool narrow: width < 640

    function submit() {
        if (input.text.trim().length === 0) return
        root.submitted(input.text)
        input.text = ""
    }
    function focusInput() { input.forceActiveFocus() }

    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusXl
    color: Theme.bgSurface
    border.width: 1
    border.color: input.activeFocus ? Theme.borderStrong : Theme.border
    Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }

    SxSignalLine {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.radius
        anchors.rightMargin: root.radius
        anchors.topMargin: -1
        running: root.busy
        opacity: input.activeFocus || root.busy ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        anchors.leftMargin: Theme.spaceMd + 2
        spacing: Theme.spaceSm

        T.TextArea {
            id: input
            Layout.fillWidth: true
            Layout.minimumHeight: root.large ? 72 : 44
            Layout.maximumHeight: 240
            leftPadding: Theme.spaceXxs
            wrapMode: TextEdit.Wrap
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            placeholderText: root.placeholder
            placeholderTextColor: Theme.textMuted
            font.family: Theme.fontUiResolved
            font.pixelSize: Theme.fontSizeLg
            topPadding: Theme.spaceXs
            Keys.onReturnPressed: (event) => {
                if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
                root.submit()
            }
            SxLabel {
                x: input.leftPadding
                y: input.topPadding
                text: input.placeholderText
                color: input.placeholderTextColor
                font: input.font
                visible: !input.length && !input.preeditText
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceXxs

            SxIconButton { iconName: "paperclip"; tooltip: qsTr("Attach files or images"); size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm }
            Rectangle { implicitWidth: 1; implicitHeight: 14; color: Theme.border; Layout.leftMargin: Theme.spaceXs; Layout.rightMargin: Theme.spaceXs }

            SxChoiceChip {
                compact: root.narrow
                title: qsTr("Agent")
                iconName: "bot"
                options: Workspace.agents
                currentId: Workspace.agent
                onPicked: (id) => Workspace.agent = id
            }
            SxChoiceChip {
                title: qsTr("Model")
                iconName: "cpu"
                mono: true
                options: Workspace.models
                currentId: Workspace.model
                onPicked: (id) => Workspace.model = id
            }
            SxChoiceChip {
                compact: root.width < 520
                title: qsTr("Thinking")
                iconName: "gauge"
                options: Workspace.efforts
                currentId: Workspace.effort
                onPicked: (id) => Workspace.effort = id
            }
            SxChoiceChip {
                compact: root.narrow
                title: qsTr("Permissions")
                iconName: "shield"
                options: Workspace.permissions
                currentId: Workspace.permission
                onPicked: (id) => Workspace.permission = id
            }

            Item { Layout.fillWidth: true }

            SxButton {
                variant: "primary"
                iconName: root.busy ? "x" : "send"
                implicitWidth: Theme.sizeControlMd
                Accessible.name: root.busy ? qsTr("Stop") : qsTr("Send")
                enabled: root.busy || input.text.trim().length > 0
                onClicked: root.submit()
                SxToolTip { visible: parent.hovered; text: root.busy ? qsTr("Stop the agent") : qsTr("Send (Enter)") }
            }
        }
    }
}
