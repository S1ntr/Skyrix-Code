import QtQuick
import QtQuick.Layouts
import Skyrix

// Messages written while the agent works. They wait above the composer and are
// sent one by one as turns finish. Each can be sent now (interrupts the agent),
// pulled back into the composer for editing, or dropped.
Rectangle {
    id: root
    property var items: []
    property bool running: false
    signal sendNow(string id)
    signal edit(string id)
    signal remove(string id)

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
                text: qsTr("Queued · %1").arg(root.items.length)
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
            }
            SxLabel {
                Layout.fillWidth: true
                text: root.running ? qsTr("Sends when the agent finishes")
                                   : qsTr("Paused. Send one to continue")
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
            SxKeycap { sequence: "Ctrl+Enter" }
            SxLabel { text: qsTr("sends now"); muted: true; font.pixelSize: Theme.fontSizeSm }
        }

        Repeater {
            model: root.items
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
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
                        name: "corner-down-left"
                        size: Theme.sizeIconSm
                        color: row.index === 0 ? Theme.textSecondary : Theme.textMuted
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: row.modelData.text.replace(/\s+/g, " ")
                        textFormat: Text.PlainText
                        secondary: row.index === 0
                        muted: row.index !== 0
                        elide: Text.ElideRight
                    }
                    SxIconButton {
                        iconName: "send"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: root.running ? qsTr("Send now (interrupts the agent)") : qsTr("Send now")
                        onClicked: root.sendNow(row.modelData.id)
                    }
                    SxIconButton {
                        iconName: "pencil"
                        size: Theme.sizeControlSm
                        iconSize: Theme.sizeIconSm
                        tooltip: qsTr("Edit")
                        onClicked: root.edit(row.modelData.id)
                    }
                    SxIconButton {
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
