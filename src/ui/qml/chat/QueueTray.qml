import QtQuick
import QtQuick.Layouts
import Skyrix

// Messages written while the agent works. They wait above the composer and are
// sent one by one as turns finish. Each can be sent now (the agent reads it at its next
// step and works on), pulled back into the composer for editing, or dropped. One sent now
// stays here, marked, until the agent has read it.
Rectangle {
    id: root
    property var items: []
    property bool running: false
    signal sendNow(string id)
    signal edit(string id)
    signal remove(string id)
    readonly property int waiting: items.filter(i => !i.sending).length

    visible: items.length > 0
    implicitHeight: visible ? col.implicitHeight + 2 * Theme.spaceXs : 0
    radius: Theme.radiusLg
    color: Theme.bgSurface
    border.width: 1
    border.color: Theme.border

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceXs
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceSm
            Layout.preferredHeight: Theme.sizeControlSm
            spacing: Theme.spaceSm
            SxLabel {
                text: root.waiting > 0 ? qsTr("Queued · %1").arg(root.waiting) : qsTr("Sent to the agent")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
            }
            SxLabel {
                Layout.fillWidth: true
                text: root.waiting === 0 ? qsTr("It reads it at its next step")
                    : root.running ? qsTr("Sends when the agent finishes")
                                   : qsTr("Paused. Send one to continue")
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
            SxKeycap { visible: root.waiting > 0; sequence: "Ctrl+Enter" }
            SxLabel { visible: root.waiting > 0; text: qsTr("sends now"); muted: true; font.pixelSize: Theme.fontSizeSm }
        }

        Repeater {
            model: root.items
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                // Sent into the running turn; the agent has not read it yet.
                readonly property bool sending: modelData.sending === true
                readonly property bool next: sending || index === root.items.length - root.waiting
                Layout.fillWidth: true
                implicitHeight: Theme.sizeControlMd
                radius: Theme.radiusSm
                color: hover.hovered ? Theme.bgHover : "transparent"

                HoverHandler { id: hover }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spaceSm
                    anchors.rightMargin: Theme.spaceXxs
                    spacing: Theme.spaceSm
                    SxIcon {
                        name: row.sending ? "send" : "corner-down-left"
                        size: Theme.sizeIconSm
                        color: row.next ? Theme.textSecondary : Theme.textMuted
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: row.modelData.text.replace(/\s+/g, " ")
                        textFormat: Text.PlainText
                        secondary: row.next
                        muted: !row.next
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        visible: row.sending && root.waiting > 0
                        Layout.rightMargin: Theme.spaceSm
                        text: qsTr("Sent, read at the next step")
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxIconButton {
                        visible: !row.sending
                        iconName: "send"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: qsTr("Send now")
                        onClicked: root.sendNow(row.modelData.id)
                    }
                    SxIconButton {
                        visible: !row.sending
                        iconName: "pencil"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: qsTr("Edit")
                        onClicked: root.edit(row.modelData.id)
                    }
                    SxIconButton {
                        visible: !row.sending
                        iconName: "x"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: qsTr("Remove from queue")
                        onClicked: root.remove(row.modelData.id)
                    }
                }
            }
        }
    }
}
