import QtQuick
import QtQuick.Layouts
import Skyrix

// One piece of work the agent left running in the background, in the Info panel: a
// command (a build, a dev server) or an agent. Its state (signal dot while it runs), the
// what it is for and the command (one line each), how long it has run or how it ended; on
// hover stop and the whole command. A click opens its output
// below, live while it runs: it keeps to the newest line like a terminal until scrolled up.
ColumnLayout {
    id: root
    property var task: ({})
    // Kept by the panel: the rows are rebuilt whenever the list changes.
    property bool open: false
    property real now: Date.now()
    readonly property bool running: task.running === true
    readonly property bool canOpen: task.hasOutput === true
    signal openToggled()
    spacing: 0

    function clock(ms) {
        const s = Math.max(0, Math.floor(ms / 1000))
        const h = Math.floor(s / 3600)
        const m = Math.floor(s / 60) % 60
        const ss = String(s % 60).padStart(2, "0")
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + ss : m + ":" + ss
    }
    readonly property string timeText: task.startedAt > 0
        ? clock((running || !(task.endedAt > 0) ? now : task.endedAt) - task.startedAt) : ""

    Item {
        Layout.fillWidth: true
        implicitHeight: Math.max(Theme.sizeControlMd, textCol.implicitHeight + Theme.spaceSm)
        HoverHandler { id: hover }
        // The whole command, also when its row shows only the start of it.
        SxToolTip {
            visible: hover.hovered && text.length > 0 && !root.open
            delay: 700
            text: { const c = root.task.full || ""; return c.length > 600 ? c.slice(0, 600) + "…" : c }
        }
        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusSm
            color: hover.hovered && root.canOpen ? Theme.bgHover : "transparent"
        }
        MouseArea {
            anchors.fill: parent
            enabled: root.canOpen
            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: root.openToggled()
        }
        // State mark, centred on the first line.
        Item {
            id: mark
            x: Theme.spaceXs
            y: Theme.spaceXs + Math.round((commandLabel.implicitHeight - height) / 2)
            width: Theme.sizeIconSm
            height: Theme.sizeIconSm
            SxSignalDot {
                anchors.centerIn: parent
                visible: root.running
                size: 8
            }
            SxIcon {
                anchors.centerIn: parent
                visible: !root.running
                name: root.task.stopped ? "minus" : root.task.failed ? "x" : "check"
                size: Theme.sizeIconSm
                color: root.task.failed ? Theme.danger : Theme.textMuted
            }
        }
        ColumnLayout {
            id: textCol
            x: mark.x + mark.width + Theme.spaceSm
            y: Theme.spaceXs
            width: Math.max(0, side.x - x - Theme.spaceSm)
            spacing: Theme.spaceXxs
            SxLabel {
                id: commandLabel
                Layout.fillWidth: true
                // What it is for when the agent said so, else the command itself.
                readonly property bool isCommand: !root.task.detail
                text: root.task.detail || root.task.command || ""
                mono: isCommand
                font.pixelSize: Theme.fontSizeSm
                color: root.running ? Theme.textPrimary : Theme.textSecondary
                elide: Text.ElideRight
                maximumLineCount: 1
                wrapMode: Text.NoWrap
            }
            SxLabel {
                visible: text.length > 0
                Layout.fillWidth: true
                text: root.task.detail ? root.task.command || "" : ""
                mono: true
                muted: true
                font.pixelSize: Theme.fontSizeXs
                elide: Text.ElideRight
                maximumLineCount: 1
                wrapMode: Text.NoWrap
            }
        }
        // How long it has run (or ran) and how it ended; on hover, stop and open.
        Item {
            id: side
            anchors.right: parent.right
            anchors.rightMargin: Theme.spaceXxs
            y: Theme.spaceXxs
            width: Math.max(info.implicitWidth + info.anchors.rightMargin, actions.implicitWidth)
            height: Theme.sizeControlSm
            SxLabel {
                id: info
                anchors.right: parent.right
                anchors.rightMargin: Theme.spaceXs
                anchors.verticalCenter: parent.verticalCenter
                opacity: hover.hovered ? 0 : 1
                text: root.task.status ? root.timeText + " · " + root.task.status : root.timeText
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
                color: root.task.failed ? Theme.danger : Theme.textMuted
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            }
            Row {
                id: actions
                anchors.right: parent.right
                spacing: 0
                opacity: hover.hovered ? 1 : 0
                enabled: opacity > 0
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                SxIconButton {
                    visible: root.task.canStop === true
                    iconName: "x"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Stop")
                    onClicked: Sessions.stopBackground(root.task.id)
                }
                SxIconButton {
                    visible: root.canOpen
                    iconName: root.open ? "chevron-down" : "chevron-right"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: root.open ? qsTr("Hide the output") : qsTr("Show the output")
                    onClicked: root.openToggled()
                }
            }
        }
    }

    // Its output, as a terminal shows it.
    Rectangle {
        id: outBox
        visible: root.open
        Layout.fillWidth: true
        Layout.leftMargin: Theme.spaceXs
        Layout.topMargin: Theme.spaceXxs
        Layout.bottomMargin: Theme.spaceSm
        // (Blank lines a command starts with are not worth the room.)
        readonly property string text: root.open ? Sessions.backgroundOutput.replace(/^(?:[ \t]*\r?\n)+/, "") : ""
        readonly property bool empty: text.length === 0
        implicitHeight: empty ? Theme.sizeControlMd
                              : Math.min(outText.implicitHeight + 2 * Theme.spaceSm, 260)
        radius: Theme.radiusSm
        color: Theme.codeBg
        border.width: 1
        border.color: Theme.border
        // While it runs the end stays in view, until the user scrolls up.
        property bool stuck: true

        SxLabel {
            visible: outBox.empty
            anchors.centerIn: parent
            text: root.running ? qsTr("No output yet") : qsTr("No output")
            muted: true
            font.pixelSize: Theme.fontSizeXs
        }
        Flickable {
            id: outFlick
            visible: !outBox.empty
            anchors.fill: parent
            anchors.margins: Theme.spaceSm
            contentHeight: outText.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: false // the wheel (below); a drag selects text
            readonly property real endY: Math.max(0, contentHeight - height)
            readonly property bool atEnd: contentY >= endY - 2
            function toEnd() { contentY = endY }
            // Layout settles first (the box grows with its first lines).
            onContentHeightChanged: if (outBox.stuck) Qt.callLater(toEnd)
            onHeightChanged: if (outBox.stuck) Qt.callLater(toEnd)
            Component.onCompleted: toEnd()
            // Only the user lets go of the end (scrolled up) or holds it again (down to it);
            // the box growing or new lines never do.
            SxNestedWheel {
                id: outWheel
                flickable: outFlick
                // The glide ends a moment later: judged where it goes.
                onScrolled: outBox.stuck = outWheel.glide.running ? outWheel.glide.to >= outFlick.endY - 2 : outFlick.atEnd
            }
            TextEdit {
                id: outText
                width: outFlick.width - Theme.spaceMd // room for the scroll bar
                text: outBox.text
                textFormat: TextEdit.PlainText
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                color: Theme.textSecondary
                selectionColor: Theme.accentMuted
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeXs
            }
        }
        SxScrollBar {
            parent: outBox
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spaceXxs
            orientation: Qt.Vertical
            autoScroll: false
            visible: !outBox.empty && size < 1
            size: outFlick.visibleArea.heightRatio
            position: outFlick.visibleArea.yPosition
            active: hovered || pressed
            onPositionChanged: if (pressed) {
                outFlick.contentY = Math.max(0, Math.min(outFlick.endY, position * outFlick.contentHeight))
                outBox.stuck = outFlick.atEnd
            }
        }
        // Back to the end (and following it again).
        Rectangle {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spaceXs
            width: Theme.sizeControlSm
            height: Theme.sizeControlSm
            radius: Theme.radiusSm
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.border
            visible: opacity > 0
            opacity: !outBox.empty && !outFlick.atEnd ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            SxIconButton {
                anchors.fill: parent
                iconName: "chevron-down"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Jump to the end")
                onClicked: { outBox.stuck = true; outFlick.toEnd() }
            }
        }
    }
}
