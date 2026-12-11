import QtQuick
import QtQuick.Templates as T
import Skyrix

// Session nested under its project. A thread line ties it to the project;
// a signal dot on that line means the agent is working right now, a blinking
// amber one that it waits for the user (an approval or an answer).
T.ItemDelegate {
    id: root
    property string title
    property string agent
    property string time
    property bool running: false
    property bool sandbox: false // works in its own git worktree
    property bool waiting: false // the agent waits for an approval or an answer
    property bool active: false
    property bool last: false
    // Renaming in place (double-click or the menu): Enter keeps, Esc cancels.
    property bool editing: false
    signal renamed(string title)
    signal menuRequested(Item anchor) // the "…" button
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
    // x of the project's folder icon centre, where the thread line runs (ProjectRow: padding,
    // half the icon).
    property real threadX: Theme.spaceXs + 2 + Theme.sizeIconMd / 2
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
        visible: !root.running && !root.waiting
        z: 1
    }
    // Waiting for the user: an amber dot on the thread that blinks until they respond.
    Rectangle {
        id: waitDot
        visible: root.waiting
        width: 7
        height: 7
        radius: 3.5
        x: root.threadX - width / 2 + 0.5
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.warning
        z: 3
        SequentialAnimation on opacity {
            running: waitDot.visible && !Theme.reduceMotion
            loops: Animation.Infinite
            NumberAnimation { to: 0.2; duration: Theme.motionShimmer / 4; easing.type: Easing.InOutSine }
            NumberAnimation { to: 1.0; duration: Theme.motionShimmer / 4; easing.type: Easing.InOutSine }
            onStopped: waitDot.opacity = 1
        }
    }
    SxSignalDot {
        visible: root.running && !root.waiting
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
            anchors.right: sandboxMark.visible ? sandboxMark.left : timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            text: root.title
            color: root.active || root.hovered ? Theme.textPrimary : Theme.textSecondary
            font.weight: root.active ? Theme.fontWeightMedium : Theme.fontWeightRegular
        }
        SxIcon {
            id: sandboxMark
            visible: root.sandbox && !root.editing
            anchors.right: timeLabel.left
            anchors.rightMargin: Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            name: "box"
            size: Theme.sizeIconSm
            color: Theme.textMuted
        }
        // When it was last active; on hover the session's menu takes its place.
        // The dot on the thread already says whether the agent works or waits.
        Item {
            id: timeLabel
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(stateLabel.implicitWidth, more.visible ? more.width : 0)
            height: parent.height
            SxLabel {
                id: stateLabel
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: !more.visible
                text: root.time
                color: Theme.textMuted
                font.pixelSize: Theme.fontSizeXs
            }
            SxIconButton {
                id: more
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: root.hovered && !root.editing && !root.running && !root.waiting
                size: Theme.sizeControlSm - 2
                iconSize: Theme.sizeIconSm
                iconName: "more"
                onClicked: root.menuRequested(more)
            }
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
        visible: root.hovered && !root.editing && !more.hovered
        text: root.waiting ? qsTr("Waiting for you: an approval or an answer")
            : root.running ? qsTr("Skyrix is working on this session (%1)").arg(root.agent) : root.agent
        delay: 900
    }
}
