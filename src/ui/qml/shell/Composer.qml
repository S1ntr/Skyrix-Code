import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Prompt composer. The signal line on its top edge lights up on focus and
// travels while the agent is working (`busy`).
Rectangle {
    id: root
    property bool busy: false
    property bool large: false
    signal submitted(string text)

    function submit() {
        if (input.text.trim().length === 0) return
        root.submitted(input.text)
        input.text = ""
    }

    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusXl
    color: Theme.bgSurface
    border.width: 1
    border.color: input.activeFocus ? Theme.borderStrong : Theme.border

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
        anchors.leftMargin: Theme.spaceLg - 2
        spacing: Theme.spaceMd

        T.TextArea {
            id: input
            Layout.fillWidth: true
            Layout.minimumHeight: root.large ? 64 : 40
            Layout.maximumHeight: 240
            wrapMode: TextEdit.Wrap
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            placeholderText: qsTr("Describe the change you want")
            placeholderTextColor: Theme.textMuted
            font.family: Theme.fontUiResolved
            font.pixelSize: Theme.fontSizeLg
            topPadding: Theme.spaceXs
            Keys.onReturnPressed: (event) => {
                if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
                root.submit()
            }
            SxLabel {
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

            SxIconButton { iconName: "paperclip"; tooltip: qsTr("Attach files"); size: Theme.sizeControlMd }
            Rectangle { width: 1; height: 16; color: Theme.border; Layout.leftMargin: Theme.spaceXs; Layout.rightMargin: Theme.spaceXs }
            Chip { text: "Skyrix agent" }
            Chip { text: "claude-opus-5-5"; mono: true }
            Chip { text: qsTr("Ask before edits") }
            Item { Layout.fillWidth: true }
            SxLabel {
                visible: input.activeFocus
                text: qsTr("Shift+Enter for new line")
                muted: true
                font.pixelSize: Theme.fontSizeXs
                Layout.rightMargin: Theme.spaceSm
            }
            SxButton {
                variant: "primary"
                iconName: "send"
                implicitWidth: Theme.sizeControlMd
                Accessible.name: qsTr("Send")
                enabled: input.text.trim().length > 0
                onClicked: root.submit()
            }
        }
    }

    component Chip: T.Button {
        id: chip
        property string iconName: ""
        property bool mono: false
        implicitHeight: Theme.sizeControlSm + 2
        implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceSm
        hoverEnabled: true
        contentItem: Item {
            Row {
                id: chipRow
                anchors.centerIn: parent
                spacing: Theme.spaceXs + 1
                SxIcon {
                    visible: chip.iconName.length > 0
                    name: chip.iconName
                    size: Theme.sizeIconSm
                    color: chip.hovered ? Theme.textPrimary : Theme.textSecondary
                    anchors.verticalCenter: parent.verticalCenter
                }
                SxLabel {
                    text: chip.text
                    mono: chip.mono
                    font.pixelSize: Theme.fontSizeSm
                    color: chip.hovered ? Theme.textPrimary : Theme.textSecondary
                    anchors.verticalCenter: parent.verticalCenter
                }
                SxIcon {
                    name: "chevron-down"
                    size: 12
                    color: Theme.textMuted
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }
        background: Rectangle {
            radius: Theme.radiusSm
            color: chip.hovered ? Theme.bgHover : "transparent"
        }
    }
}
