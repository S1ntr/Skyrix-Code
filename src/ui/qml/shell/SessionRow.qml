import QtQuick
import QtQuick.Templates as T
import Skyrix

// Session nested under its project. A thread line ties it to the project;
// a signal dot on that line means the agent is working right now.
T.ItemDelegate {
    id: root
    property string title
    property string agent
    property string time
    property bool running: false
    property bool active: false
    property bool last: false
    // Renaming in place (double-click or the menu): Enter keeps, Esc cancels.
    property bool editing: false
    signal renamed(string title)
    function startRename() { editing = true; Qt.callLater(() => { edit.text = root.title; edit.selectAll(); edit.forceActiveFocus() }) }
    function finishRename(keep) {
        if (!editing) return
        editing = false
        if (keep && edit.text.trim().length > 0 && edit.text.trim() !== root.title) root.renamed(edit.text.trim())
    }
    // A second click soon after the first renames (the first one opened the session).
    property double lastClick: 0
    onClicked: {
        const now = Date.now()
        if (now - lastClick < Qt.styleHints.mouseDoubleClickInterval && !editing) startRename()
        lastClick = now
    }
    // x of the project's monogram centre, where the thread line runs (ProjectRow: padding,
    // chevron, gap, half the monogram).
    property real threadX: Theme.spaceXs + 2 + 12 + Theme.spaceXs + 1 + 10
    // The tinted row starts after the thread's tick; the title lines up with the project name.
    readonly property real rowX: threadX + Theme.spaceSm + Theme.spaceXxs

    implicitHeight: Theme.sizeControlMd + 2
    leftPadding: rowX + Theme.spaceSm
    rightPadding: Theme.spaceSm
    hoverEnabled: true

    // Thread line
    Rectangle {
        x: root.threadX
        width: 1
        y: 0
        height: root.last ? parent.height / 2 : parent.height
        color: Theme.border
        z: 1
    }
    Rectangle {
        x: root.threadX
        y: parent.height / 2
        width: Theme.spaceSm - 1
        height: 1
        color: Theme.border
        visible: !root.running
        z: 1
    }
    SxSignalDot {
        visible: root.running
        running: root.running
        size: 7
        x: root.threadX - width / 2 + 0.5
        anchors.verticalCenter: parent.verticalCenter
        z: 2
    }

    contentItem: Item {
        TextInput {
            id: edit
            visible: root.editing
            anchors.left: parent.left
            anchors.right: timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            font.family: Theme.fontUiResolved
            font.pixelSize: Theme.fontSizeMd
            clip: true
            selectByMouse: true
            Keys.onReturnPressed: root.finishRename(true)
            Keys.onEnterPressed: root.finishRename(true)
            Keys.onEscapePressed: root.finishRename(false)
            onActiveFocusChanged: if (!activeFocus) root.finishRename(true)
        }
        SxLabel {
            visible: !root.editing
            anchors.left: parent.left
            anchors.right: timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            text: root.title
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textSecondary
            font.weight: root.active ? Theme.fontWeightMedium : Theme.fontWeightRegular
        }
        SxLabel {
            id: timeLabel
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: root.running ? qsTr("working") : root.time
            color: root.running ? Theme.accent : Theme.textMuted
            font.pixelSize: Theme.fontSizeXs
        }
    }

    background: Item {
        Rectangle {
            x: root.rowX
            width: parent.width - x
            height: parent.height
            radius: Theme.radiusSm
            color: root.active ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
            border.width: root.editing ? 1 : 0
            border.color: Theme.focusRing
        }
    }

    SxToolTip {
        visible: root.hovered && !root.editing
        text: root.running ? qsTr("Skyrix is working on this session (%1)").arg(root.agent) : root.agent
        delay: 900
    }
}
