import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Prompt composer: text, agent/model/mode chips, attach, send.
Rectangle {
    id: root
    signal submitted(string text)

    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusXl
    color: Theme.bgSurface
    border.width: input.activeFocus ? 2 : 1
    border.color: input.activeFocus ? Theme.focusRing : Theme.borderStrong

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceSm

        T.TextArea {
            id: input
            Layout.fillWidth: true
            Layout.minimumHeight: 44
            Layout.maximumHeight: 220
            wrapMode: TextEdit.Wrap
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            placeholderText: qsTr("Ask Skyrix… (@ to mention files, / for commands)")
            placeholderTextColor: Theme.textMuted
            font.family: Theme.fontUiResolved
            font.pixelSize: Theme.fontSizeLg
            Keys.onReturnPressed: (event) => {
                if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
                if (text.trim().length > 0) { root.submitted(text); text = "" }
            }
            SxLabel {
                text: input.placeholderText
                color: input.placeholderTextColor
                font: input.font
                visible: !input.length && !input.preeditText
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceXs
            SxIconButton { iconName: "paperclip"; tooltip: qsTr("Attach files") }
            Chip { text: "Skyrix agent"; iconName: "sparkle" }
            Chip { text: "claude-opus-5-5"; iconName: "layers" }
            Chip { text: qsTr("Ask"); iconName: "command" }
            Item { Layout.fillWidth: true }
            SxButton {
                variant: "primary"
                iconName: "send"
                text: qsTr("Send")
                enabled: input.text.trim().length > 0
                onClicked: { root.submitted(input.text); input.text = "" }
            }
        }
    }

    component Chip: SxButton {
        variant: "ghost"
        implicitHeight: Theme.sizeControlSm + 2
        font.pixelSize: Theme.fontSizeSm
        leftPadding: Theme.spaceSm
        rightPadding: Theme.spaceSm
    }
}
