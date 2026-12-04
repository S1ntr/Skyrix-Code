import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// A question from the agent (ask_user). Docked above the composer like the
// permission card: the agent waits, so the answer belongs where the user types.
// Options answer with one click (or the A–D keys); the field takes an own answer.
// question: {id, question, options: [{key, label, description, tag}], allowCustom}
Rectangle {
    id: root
    property var question: ({})
    signal choose(int index)
    signal answer(string text)

    readonly property bool active: question && question.id !== undefined
    readonly property var options: active ? question.options : []

    visible: active
    implicitHeight: visible ? col.implicitHeight + 2 * Theme.spaceMd : 0
    radius: Theme.radiusLg
    color: Theme.bgSurface
    border.width: 1
    border.color: Theme.borderStrong
    // Never takes focus by itself (typing "also…" in the composer must not pick
    // option A). The A–D keys work once the card is clicked or tabbed to.
    activeFocusOnTab: true
    onActiveChanged: if (active) custom.text = ""
    TapHandler { onTapped: root.forceActiveFocus() }

    SxSignalLine {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.radius
        anchors.rightMargin: root.radius
        anchors.topMargin: -1
        running: root.visible
    }

    Keys.onPressed: (event) => {
        if (custom.activeFocus) return
        const i = event.key - Qt.Key_A
        if (i >= 0 && i < root.options.length) { root.choose(i); event.accepted = true }
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceSm

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxIcon { Layout.alignment: Qt.AlignTop; Layout.topMargin: 2; name: "message"; size: Theme.sizeIconMd; color: Theme.textSecondary }
            SxLabel {
                Layout.fillWidth: true
                text: root.active ? root.question.question : ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                font.weight: Theme.fontWeightMedium
                font.pixelSize: Theme.fontSizeLg
            }
        }

        Repeater {
            model: root.options
            delegate: T.ItemDelegate {
                id: opt
                required property var modelData
                required property int index
                Layout.fillWidth: true
                // Templates delegates have no padding of their own: set all four sides,
                // and size from the content so multi-line descriptions never clip.
                implicitHeight: optRow.implicitHeight + topPadding + bottomPadding
                hoverEnabled: true
                topPadding: Theme.spaceSm + 2
                bottomPadding: Theme.spaceSm + 2
                leftPadding: Theme.spaceMd
                rightPadding: Theme.spaceMd
                onClicked: root.choose(index)
                contentItem: RowLayout {
                    id: optRow
                    spacing: Theme.spaceMd
                    // Aligned with the label's first line, not the whole option.
                    SxKeycap { Layout.alignment: Qt.AlignTop; Layout.topMargin: 1; sequence: opt.modelData.key }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        RowLayout {
                            spacing: Theme.spaceSm
                            SxLabel { text: opt.modelData.label; font.weight: Theme.fontWeightMedium }
                            Rectangle {
                                visible: opt.modelData.tag.length > 0
                                radius: Theme.radiusXs
                                color: Theme.accentMuted
                                implicitWidth: tagLabel.implicitWidth + 2 * Theme.spaceSm
                                implicitHeight: tagLabel.implicitHeight + 2
                                SxLabel { id: tagLabel; anchors.centerIn: parent; text: opt.modelData.tag; font.pixelSize: Theme.fontSizeXs; color: Theme.textPrimary }
                            }
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            visible: opt.modelData.description.length > 0
                            text: opt.modelData.description
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                        }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusMd
                    color: opt.down ? Theme.bgActive : opt.hovered ? Theme.bgHover : "transparent"
                    border.width: 1
                    border.color: opt.hovered ? Theme.borderStrong : Theme.border
                }
            }
        }

        // Own answer instead of an option.
        RowLayout {
            Layout.fillWidth: true
            visible: root.active && root.question.allowCustom
            spacing: Theme.spaceSm
            SxTextField {
                id: custom
                Layout.fillWidth: true
                placeholderText: qsTr("Or write your own answer")
                onAccepted: if (text.trim().length > 0) root.answer(text)
            }
            SxButton {
                text: qsTr("Answer")
                variant: "primary"
                enabled: custom.text.trim().length > 0
                onClicked: root.answer(custom.text)
            }
        }
    }
}
