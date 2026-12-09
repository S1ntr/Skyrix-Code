import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// The agent's to-do list, pinned above the composer. The header always says where the
// agent is (the step in progress, or how many are done); the list folds away.
Rectangle {
    id: root
    property var items: []      // [{id, text, status, activeText}] (Sessions.todos)
    property bool running: false
    property bool expanded: true

    readonly property int doneCount: items.filter(t => t.status === "completed").length
    readonly property var current: items.find(t => t.status === "in_progress") || null
    readonly property bool allDone: items.length > 0 && doneCount === items.length
    readonly property int maxRows: 6
    // Every step done: the list folds away after a moment so it does not take room (a click
    // opens it again). A new plan or a reopened step opens it again by itself.
    property int foldDelay: 3000
    onAllDoneChanged: {
        if (allDone) {
            autoFold.restart()
        } else {
            autoFold.stop()
            if (items.length > 0)
                expanded = true
        }
    }
    // A list that was finished before (a session opened later) starts folded.
    Component.onCompleted: if (allDone) expanded = false
    // The step to keep in view: the one in progress, else the first not done yet.
    readonly property int focusIndex: {
        const i = items.findIndex(t => t.status === "in_progress")
        if (i >= 0) return i
        const next = items.findIndex(t => t.status !== "completed")
        return next >= 0 ? next : items.length - 1
    }
    // A longer list follows the work: as steps get checked off it scrolls so the step in
    // progress sits near the top (one done step above it for context) and the steps after
    // it show, instead of a view full of crossed-out ones. Scrolling by hand stays until the
    // list changes again.
    function followFocus(animate) {
        if (!expanded || focusIndex < 0 || flick.contentHeight <= flick.height) return
        const above = stepRepeater.itemAt(Math.max(0, focusIndex - 1))
        if (!above) return
        const target = Math.max(0, Math.min(above.y, flick.contentHeight - flick.height))
        if (Math.abs(target - flick.contentY) < 1) return
        followAnim.stop()
        if (animate) { followAnim.to = target; followAnim.start() }
        else flick.contentY = target
    }
    onItemsChanged: Qt.callLater(followFocus, true)
    onExpandedChanged: if (expanded) Qt.callLater(followFocus, false)
    Timer {
        id: autoFold
        interval: root.foldDelay
        onTriggered: if (root.allDone) root.expanded = false
    }

    visible: items.length > 0
    implicitHeight: visible ? col.implicitHeight + 2 * Theme.spaceXs : 0
    radius: Theme.radiusLg
    color: Theme.bgSurface
    border.width: 1
    border.color: Theme.border
    clip: true
    Behavior on implicitHeight { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceXs
        spacing: 0

        // Header: toggles the list.
        T.AbstractButton {
            id: header
            objectName: "todoTrayHeader"
            Layout.fillWidth: true
            implicitHeight: Theme.sizeControlSm + 4
            hoverEnabled: true
            onClicked: { autoFold.stop(); root.expanded = !root.expanded }
            Accessible.name: root.expanded ? qsTr("Hide the to-do list") : qsTr("Show the to-do list")
            background: Rectangle {
                radius: Theme.radiusSm
                color: header.hovered ? Theme.bgHover : "transparent"
            }
            contentItem: RowLayout {
                spacing: Theme.spaceSm
                Item {
                    Layout.leftMargin: Theme.spaceSm - 2
                    implicitWidth: Theme.sizeIconMd
                    implicitHeight: Theme.sizeIconMd
                    SxProgressRing {
                        anchors.centerIn: parent
                        visible: !root.allDone
                        size: Theme.sizeIconMd
                        value: root.items.length > 0 ? root.doneCount / root.items.length : 0
                        fillColor: Theme.textSecondary
                    }
                    SxIcon {
                        anchors.centerIn: parent
                        visible: root.allDone
                        name: "check"
                        size: Theme.sizeIconSm
                        color: Theme.success
                    }
                }
                SxLabel {
                    Layout.fillWidth: true
                    // Folded, it names the step in progress; open, the list below does.
                    text: root.allDone ? qsTr("All %n step(s) done", "", root.items.length || 0)
                        : !root.expanded && root.current ? (root.current.activeText.length > 0 ? root.current.activeText : root.current.text)
                        : qsTr("To-do list")
                    textFormat: Text.PlainText
                    font.weight: Theme.fontWeightMedium
                    color: root.allDone || (root.expanded && !root.allDone) ? Theme.textSecondary : Theme.textPrimary
                    elide: Text.ElideRight
                }
                SxLabel {
                    visible: !root.allDone
                    text: qsTr("%1 of %2").arg(root.doneCount).arg(root.items.length)
                    muted: true
                    font.pixelSize: Theme.fontSizeSm
                    font.features: { "tnum": 1 }
                }
                SxIcon {
                    Layout.rightMargin: Theme.spaceSm - 2
                    name: "chevron-down"
                    size: Theme.sizeIconSm
                    color: header.hovered ? Theme.textSecondary : Theme.textMuted
                    rotation: root.expanded ? 180 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                }
            }
        }

        // Steps: at most maxRows high, the rest scrolls.
        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.preferredHeight: root.expanded ? Math.min(steps.implicitHeight, root.maxRows * Theme.sizeControlSm + Theme.spaceXs) : 0
            visible: Layout.preferredHeight > 0
            contentHeight: steps.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            T.ScrollBar.vertical: SxScrollBar { }
            // Rows wrap once the width is known: place the step again when the height settles.
            onContentHeightChanged: Qt.callLater(root.followFocus, false)
            onHeightChanged: Qt.callLater(root.followFocus, false)
            NumberAnimation {
                id: followAnim
                target: flick
                property: "contentY"
                duration: Theme.motionNormal
                easing.type: Easing.OutCubic
            }

            Column {
                id: steps
                width: flick.width
                bottomPadding: Theme.spaceXs
                Repeater {
                    id: stepRepeater
                    model: root.items
                    delegate: Item {
                        id: step
                        required property var modelData
                        readonly property bool done: modelData.status === "completed"
                        readonly property bool active: modelData.status === "in_progress"
                        width: steps.width
                        implicitHeight: Math.max(Theme.sizeControlSm, stepText.implicitHeight + Theme.spaceXs * 2)

                        // Status: hollow circle, signal dot while worked on, check when done.
                        Item {
                            id: mark
                            x: Theme.spaceSm - 2
                            y: Math.round((Theme.sizeControlSm - height) / 2)
                            width: Theme.sizeIconMd
                            height: Theme.sizeIconMd
                            Rectangle {
                                anchors.centerIn: parent
                                visible: !step.done && !step.active
                                width: 10; height: 10; radius: 5
                                color: "transparent"
                                border.width: 1
                                border.color: Theme.textMuted
                            }
                            SxSignalDot {
                                anchors.centerIn: parent
                                visible: step.active
                                size: 8
                                running: root.running
                            }
                            SxIcon {
                                anchors.centerIn: parent
                                visible: step.done
                                name: "check"
                                size: Theme.sizeIconSm
                                color: Theme.textMuted
                            }
                        }
                        SxLabel {
                            id: stepText
                            anchors.left: mark.right
                            anchors.leftMargin: Theme.spaceSm
                            anchors.right: parent.right
                            anchors.rightMargin: Theme.spaceSm
                            y: Theme.spaceXs + Math.max(0, Math.round((Theme.sizeControlSm - 2 * Theme.spaceXs - implicitHeight) / 2))
                            text: step.modelData.text
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                            font.strikeout: step.done
                            font.weight: step.active ? Theme.fontWeightMedium : Theme.fontWeightRegular
                            color: step.done ? Theme.textMuted : step.active ? Theme.textPrimary : Theme.textSecondary
                        }
                    }
                }
            }
        }
    }
}
