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
    signal stopRequested()
    // Ctrl+Enter: send immediately, interrupting the agent. Empty text = oldest queued message.
    signal submitNowRequested(string text)
    readonly property bool hasText: input.text.trim().length > 0
    readonly property bool narrow: width < 640

    // While busy, Enter queues the message (the session decides); idle, it sends.
    function submit() {
        const text = input.text
        if (text.trim().length === 0) return
        input.text = "" // before emitting: the handler may replace this view
        root.submitted(text)
    }
    function submitNow() {
        const text = input.text
        input.text = ""
        root.submitNowRequested(text)
    }
    function handleReturn(event) {
        if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
        if (event.modifiers & Qt.ControlModifier) root.submitNow()
        else root.submit()
    }
    function focusInput() { input.forceActiveFocus() }
    function setText(t) { input.text = t; input.cursorPosition = t.length }
    // Brings text back for editing without losing what is already typed.
    function editText(t) {
        setText(input.text.trim().length > 0 ? input.text.replace(/\s+$/, "") + "
" + t : t)
        input.forceActiveFocus()
    }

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
            Keys.onReturnPressed: (event) => root.handleReturn(event)
            Keys.onEnterPressed: (event) => root.handleReturn(event)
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

            SxModelPicker {
                compact: root.width < 460
                providers: Workspace.providers
                models: Workspace.models
                currentId: Workspace.model
                onPicked: (id) => Sessions.model = id
            }
            SxChoiceChip {
                compact: root.width < 520
                title: qsTr("Thinking")
                iconName: "gauge"
                options: Workspace.efforts
                currentId: Workspace.effort
                onPicked: (id) => Sessions.effort = id
            }
            SxChoiceChip {
                compact: root.narrow
                title: qsTr("Permissions")
                iconName: "shield"
                options: Workspace.permissions
                currentId: Workspace.permission
                onPicked: (id) => Sessions.permission = id
            }

            Item { Layout.fillWidth: true }

            SxButton {
                variant: "primary"
                iconName: !root.busy ? "send" : root.hasText ? "layers" : "x"
                implicitWidth: Theme.sizeControlMd
                Accessible.name: !root.busy ? qsTr("Send") : root.hasText ? qsTr("Add to queue") : qsTr("Stop")
                enabled: root.busy || root.hasText
                onClicked: root.busy && !root.hasText ? root.stopRequested() : root.submit()
                SxToolTip {
                    visible: parent.hovered
                    text: !root.busy ? qsTr("Send (Enter)")
                        : root.hasText ? qsTr("Add to queue (Enter) · Send now (Ctrl+Enter)")
                        : qsTr("Stop the agent")
                }
            }
        }
    }
}
