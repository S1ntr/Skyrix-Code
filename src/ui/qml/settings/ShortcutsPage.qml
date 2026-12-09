import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Keyboard shortcuts: every command with its keys. Click a row's keys and press
// the new ones; Esc cancels, Backspace removes the shortcut. A combination taken from
// another command leaves that one without.
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    T.ScrollBar.vertical: SxScrollBar {}

    readonly property var rows: { Commands.shortcuts; return Commands.commandList() }
    readonly property var categories: {
        const out = []
        for (const r of rows) if (!out.includes(r.category)) out.push(r.category)
        return out
    }
    property string recording: "" // the command waiting for its new keys

    Column {
        id: col
        width: Math.min(page.width - Theme.sizeScrollGutter, 640) // the scroll bar keeps its own lane
        spacing: Theme.spaceXl

        RowLayout {
            width: parent.width
            spacing: Theme.spaceMd
            Column {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                SxLabel { text: qsTr("Keyboard shortcuts"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
                SxLabel {
                    width: parent.width
                    text: qsTr("Click a shortcut and press the new keys. Esc cancels, Backspace removes it.")
                    secondary: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
            SxButton {
                text: qsTr("Reset all")
                variant: "ghost"
                enabled: page.rows.some(r => r.shortcut !== r.defaultShortcut)
                onClicked: Commands.resetAllShortcuts()
            }
        }

        Repeater {
            model: page.categories
            delegate: Column {
                id: group
                required property string modelData
                width: col.width
                spacing: Theme.spaceXs
                SxLabel { text: group.modelData; muted: true; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium }
                Repeater {
                    model: page.rows.filter(r => r.category === group.modelData)
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool listening: page.recording === modelData.id
                        readonly property bool changed: modelData.shortcut !== modelData.defaultShortcut
                        width: col.width
                        height: Theme.sizeControlLg + Theme.spaceXs
                        radius: Theme.radiusMd
                        color: rowHover.hovered ? Theme.bgHover : "transparent"
                        HoverHandler { id: rowHover }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spaceSm
                            anchors.rightMargin: Theme.spaceXs
                            spacing: Theme.spaceSm
                            SxLabel { Layout.fillWidth: true; text: row.modelData.title }
                            // The keys: click to record new ones.
                            T.AbstractButton {
                                id: keys
                                implicitWidth: Math.max(Theme.sizeControlLg * 3.5, keysContent.implicitWidth + 2 * Theme.spaceSm)
                                implicitHeight: Theme.sizeControlMd
                                hoverEnabled: true
                                focusPolicy: Qt.StrongFocus
                                onClicked: { page.recording = row.modelData.id; forceActiveFocus() }
                                onActiveFocusChanged: if (!activeFocus && row.listening) page.recording = ""
                                // While recording, app shortcuts (Ctrl+K…) must not fire: the keys are ours.
                                Keys.onShortcutOverride: (event) => { event.accepted = row.listening }
                                Keys.onPressed: (event) => {
                                    if (!row.listening) return
                                    event.accepted = true
                                    if (event.key === Qt.Key_Escape) { page.recording = ""; return }
                                    if (event.key === Qt.Key_Backspace && event.modifiers === Qt.NoModifier) {
                                        const id = row.modelData.id
                                        page.recording = "" // before: the change rebuilds this row
                                        Commands.setShortcut(id, "")
                                        return
                                    }
                                    const seq = Commands.sequenceFor(event.key, event.modifiers)
                                    if (seq.length === 0) return // a modifier alone: keep listening
                                    const id = row.modelData.id
                                    page.recording = ""
                                    Commands.setShortcut(id, seq)
                                }
                                contentItem: Item {
                                    implicitWidth: keysContent.implicitWidth
                                    Item {
                                        id: keysContent
                                        anchors.centerIn: parent
                                        implicitWidth: row.listening ? waiting.implicitWidth : row.modelData.shortcut ? cap.implicitWidth : none.implicitWidth
                                        implicitHeight: Theme.sizeControlSm
                                        width: implicitWidth
                                        height: implicitHeight
                                        SxLabel { id: waiting; visible: row.listening; anchors.centerIn: parent; text: qsTr("Press keys…"); color: Theme.accent; font.pixelSize: Theme.fontSizeSm }
                                        SxKeycap { id: cap; visible: !row.listening && !!row.modelData.shortcut; anchors.centerIn: parent; sequence: row.modelData.shortcut }
                                        SxLabel { id: none; visible: !row.listening && !row.modelData.shortcut; anchors.centerIn: parent; text: qsTr("None"); muted: true; font.pixelSize: Theme.fontSizeSm }
                                    }
                                }
                                background: Rectangle {
                                    radius: Theme.radiusSm
                                    color: row.listening ? Theme.accentMuted : keys.hovered ? Theme.bgActive : "transparent"
                                    border.width: row.listening || keys.visualFocus ? 1 : 0
                                    border.color: Theme.accent
                                }
                            }
                            SxIconButton {
                                iconName: "rotate-ccw"
                                opacity: row.changed ? 1 : 0
                                enabled: row.changed
                                size: Theme.sizeControlSm + 2
                                iconSize: Theme.sizeIconSm
                                tooltip: qsTr("Back to %1").arg(row.modelData.defaultShortcut || qsTr("none"))
                                onClicked: Commands.resetShortcut(row.modelData.id)
                            }
                        }
                    }
                }
            }
        }
    }
}
