import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Side chat (/sidechat): questions on the side of the open session, with a
// model of its own. It knows the main conversation and only reads, so the main agent
// keeps working undisturbed.
Item {
    id: root
    readonly property var side: Sessions.side
    readonly property bool hasSession: side.available === true
    readonly property bool busy: side.running === true
    // Picked before the side chat exists: it starts on this model.
    property string chosenModel: ""
    readonly property string modelId: side.exists ? side.model : (chosenModel.length > 0 ? chosenModel : Workspace.model)
    function ensureSide() {
        if (root.side.exists) return true
        if (!Sessions.openSide()) return false
        if (root.chosenModel.length > 0) Sessions.setSideModel(root.chosenModel)
        return true
    }

    function send() {
        const text = input.text.trim()
        if (text.length === 0 || !root.hasSession || !root.ensureSide()) return
        if (Sessions.sendSide(text)) input.text = ""
    }
    function focusInput() { input.forceActiveFocus() }

    // The model it answers with, and starting over (for the frame's header).
    // Always there: the model can be chosen before the first question.
    readonly property Item actions: Row {
        spacing: Theme.spaceXxs
        SxModelPicker {
            anchors.verticalCenter: parent.verticalCenter
            compact: root.width < 300
            providers: Workspace.providers
            models: Workspace.models
            currentId: root.modelId
            onPicked: (id) => {
                root.chosenModel = id
                if (root.side.exists) Sessions.setSideModel(id)
            }
        }
        SxIconButton {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.side.exists === true
            iconName: "rotate-ccw"
            size: Theme.sizeControlSm
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("New side chat")
            onClicked: Sessions.clearSide()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Transcript {
                id: transcript
                anchors.fill: parent
                visible: count > 0
                readonly property int count: model ? model.count || 0 : 0
                model: Sessions.sideTranscript
                running: root.busy
                status: root.side.status || ""
            }
            // Before the first question.
            Column {
                visible: !transcript.visible
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
                spacing: Theme.spaceSm
                SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "message"; size: 20; color: Theme.textMuted }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    topPadding: Theme.spaceXs
                    font.weight: Theme.fontWeightMedium
                    text: root.hasSession ? qsTr("Ask on the side") : qsTr("No session open")
                }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    secondary: true
                    font.pixelSize: Theme.fontSizeSm
                    text: root.hasSession
                          ? qsTr("Questions about this session, with a model of your choice. It reads the conversation and the project; the main agent keeps working.")
                          : qsTr("Open or start a session; its side chat appears here.")
                }
            }
        }

        // The question.
        Rectangle {
            Layout.fillWidth: true
            Layout.margins: Theme.spaceSm
            implicitHeight: Math.min(160, input.implicitHeight) + 2 * Theme.spaceSm
            radius: Theme.radiusMd
            color: Theme.bgSurface
            border.width: 1
            border.color: input.activeFocus ? Theme.borderStrong : Theme.border
            opacity: root.hasSession ? 1 : 0.5

            Flickable {
                id: inputFlick
                anchors.left: parent.left
                anchors.right: sendButton.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.margins: Theme.spaceSm
                anchors.rightMargin: Theme.spaceXs
                contentHeight: input.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                T.TextArea {
                    id: input
                    width: inputFlick.width
                    implicitHeight: contentHeight + topPadding + bottomPadding
                    enabled: root.hasSession
                    wrapMode: TextEdit.Wrap
                    color: Theme.textPrimary
                    selectionColor: Theme.accentMuted
                    selectedTextColor: Theme.textPrimary
                    font.family: Theme.fontUiResolved
                    font.pixelSize: Theme.fontSizeMd
                    padding: 0
                    background: null
                    Keys.onReturnPressed: (event) => {
                        if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
                        root.send()
                    }
                    Keys.onEnterPressed: root.send()
                    Keys.onEscapePressed: if (root.busy) Sessions.stopSide()
                    SxLabel {
                        visible: input.text.length === 0 && !input.preeditText
                        text: qsTr("Ask on the side…")
                        color: Theme.textMuted
                        font: input.font
                    }
                    onCursorRectangleChanged: {
                        const r = cursorRectangle
                        if (r.y < inputFlick.contentY) inputFlick.contentY = r.y
                        else if (r.y + r.height > inputFlick.contentY + inputFlick.height)
                            inputFlick.contentY = r.y + r.height - inputFlick.height
                    }
                }
            }
            SxIconButton {
                id: sendButton
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Theme.spaceXs
                size: Theme.sizeControlSm + 2
                iconSize: Theme.sizeIconSm
                iconName: root.busy ? "x" : "send"
                enabled: root.busy || input.text.trim().length > 0
                tooltip: root.busy ? qsTr("Stop") : qsTr("Send (Enter)")
                onClicked: root.busy ? Sessions.stopSide() : root.send()
            }
        }
    }
}
