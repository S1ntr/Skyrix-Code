import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Files the agent changed in one turn, against their state before the turn.
// A quiet surface: what changed at a glance (a mark per file, folder dimmed, the share
// of added and removed lines as a split line), the diff of a file a click away, and
// undo (a hunk, a file, the whole turn) shown where the pointer is.
Rectangle {
    id: root
    property int turnSeq: 0
    // Re-read after every revert (changesRevision) so the card shows the disk as it is.
    readonly property var files: { Sessions.changesRevision; return Sessions.turnChanges(turnSeq) }
    readonly property int added: files.reduce((n, f) => n + f.added, 0)
    readonly property int removed: files.reduce((n, f) => n + f.removed, 0)

    implicitHeight: col.implicitHeight + 2 * Theme.spaceXs
    radius: Theme.radiusMd
    color: Theme.bgSurface
    border.width: 1
    border.color: Qt.alpha(Theme.border, 0.6)
    HoverHandler { id: cardHover }

    // Added and removed lines as one split line (its length is fixed: the share matters).
    component Split: Item {
        property int plus: 0
        property int minus: 0
        readonly property real total: Math.max(1, plus + minus)
        implicitWidth: 28
        implicitHeight: 4
        Rectangle {
            width: parent.width * parent.plus / parent.total
            height: parent.height
            radius: 2
            color: Theme.synAdded
        }
        Rectangle {
            anchors.right: parent.right
            width: parent.width * parent.minus / parent.total - (parent.plus > 0 && parent.minus > 0 ? 2 : 0)
            height: parent.height
            radius: 2
            color: Theme.synRemoved
        }
    }
    component Counts: Row {
        property int plus: 0
        property int minus: 0
        spacing: Theme.spaceXs
        SxLabel { visible: parent.plus > 0; text: "+" + parent.plus; mono: true; font.pixelSize: Theme.fontSizeXs; color: Theme.synAdded }
        SxLabel { visible: parent.minus > 0; text: "−" + parent.minus; mono: true; font.pixelSize: Theme.fontSizeXs; color: Theme.synRemoved }
    }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spaceXs
        spacing: 0

        // Summary: how much, and undoing the turn.
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceXxs
            spacing: Theme.spaceSm
            SxLabel {
                text: root.files.length === 0 ? qsTr("Changes undone")
                    : qsTr("%n files edited", "", root.files.length || 0)
                secondary: root.files.length > 0
                muted: root.files.length === 0
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
            }
            Split { visible: root.files.length > 0; plus: root.added; minus: root.removed; Layout.alignment: Qt.AlignVCenter }
            Counts { visible: root.files.length > 0; plus: root.added; minus: root.removed }
            Item { Layout.fillWidth: true }
            SxButton {
                visible: root.files.length > 1
                opacity: cardHover.hovered ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                text: qsTr("Undo turn")
                iconName: "rotate-ccw"
                variant: "ghost"
                implicitHeight: Theme.sizeControlSm
                onClicked: Sessions.revertTurn(root.turnSeq)
            }
        }

        Repeater {
            model: root.files
            delegate: ColumnLayout {
                id: fileItem
                required property var modelData
                property bool open: false
                readonly property string dir: modelData.name.lastIndexOf("/") >= 0 ? modelData.name.substring(0, modelData.name.lastIndexOf("/") + 1) : ""
                readonly property string base: modelData.name.substring(dir.length)
                readonly property color mark: !modelData.existed ? Theme.synAdded
                                            : modelData.deleted ? Theme.synRemoved : Theme.textMuted
                Layout.fillWidth: true
                spacing: 0
                Connections { target: Workspace; function onDevOpen(what) { if (what === "changes") fileItem.open = true } }

                T.ItemDelegate {
                    id: fileRow
                    Layout.fillWidth: true
                    implicitHeight: Theme.sizeControlSm + 4
                    hoverEnabled: true
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceXxs
                    topPadding: 0
                    bottomPadding: 0
                    onClicked: fileItem.open = !fileItem.open
                    contentItem: RowLayout {
                        spacing: Theme.spaceSm
                        // New, deleted or edited: a mark, the word on hover.
                        Rectangle {
                            implicitWidth: 6
                            implicitHeight: 6
                            radius: 3
                            color: fileItem.mark
                            HoverHandler { id: markHover }
                            SxToolTip {
                                visible: markHover.hovered
                                text: !fileItem.modelData.existed ? qsTr("New file") : fileItem.modelData.deleted ? qsTr("Deleted") : qsTr("Edited")
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            textFormat: Text.StyledText
                            elide: Text.ElideLeft
                            font.family: Theme.fontMonoResolved
                            font.pixelSize: Theme.fontSizeSm
                            color: fileRow.hovered || fileItem.open ? Theme.textPrimary : Theme.textSecondary
                            // The folder steps back, the file name carries the row.
                            text: (fileItem.dir.length > 0 ? "<font color='" + Theme.textMuted + "'>" + fileItem.dir.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</font>" : "")
                                  + fileItem.base.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                            font.strikeout: fileItem.modelData.deleted === true
                        }
                        Counts { plus: fileItem.modelData.added; minus: fileItem.modelData.removed }
                        SxIconButton {
                            opacity: fileRow.hovered ? 1 : 0
                            iconName: "rotate-ccw"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: !fileItem.modelData.existed ? qsTr("Undo: delete this new file") : qsTr("Undo changes to this file")
                            onClicked: Sessions.revertFile(root.turnSeq, fileItem.modelData.path)
                        }
                        SxIcon {
                            name: "chevron-right"
                            size: Theme.sizeIconSm
                            color: Theme.textMuted
                            rotation: fileItem.open ? 90 : 0
                            Behavior on rotation { NumberAnimation { duration: Theme.motionFast } }
                        }
                    }
                    background: Rectangle { radius: Theme.radiusSm; color: fileRow.hovered ? Theme.bgHover : "transparent" }
                }

                // The diff, hunk by hunk: changed lines on a tint of their colour.
                Repeater {
                    model: fileItem.open ? fileItem.modelData.hunks : []
                    delegate: Rectangle {
                        id: hunk
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spaceSm
                        Layout.rightMargin: Theme.spaceXxs
                        Layout.topMargin: Theme.spaceXxs
                        Layout.bottomMargin: Theme.spaceXs
                        implicitHeight: Math.min(hunkLines.implicitHeight, 320) + 2 * Theme.spaceXs
                        radius: Theme.radiusSm
                        color: Theme.codeBg
                        clip: true
                        HoverHandler { id: hunkHover }
                        Flickable {
                            id: hunkFlick
                            anchors.fill: parent
                            anchors.topMargin: Theme.spaceXs
                            anchors.bottomMargin: Theme.spaceXs
                            contentWidth: Math.max(width, hunkLines.implicitWidth)
                            contentHeight: hunkLines.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            SxNestedWheel { flickable: hunkFlick }
                            Column {
                                id: hunkLines
                                width: Math.max(parent.width, implicitWidth)
                                Repeater {
                                    model: hunk.modelData.display.split("\n")
                                    delegate: Rectangle {
                                        required property string modelData
                                        readonly property bool plus: modelData.indexOf("+ ") === 0
                                        readonly property bool minus: modelData.indexOf("- ") === 0
                                        width: hunkLines.width
                                        implicitWidth: line.implicitWidth + 2 * Theme.spaceSm
                                        implicitHeight: line.implicitHeight
                                        color: plus ? Qt.alpha(Theme.synAdded, 0.12) : minus ? Qt.alpha(Theme.synRemoved, 0.12) : "transparent"
                                        // A bar at the edge marks the line's kind.
                                        Rectangle {
                                            visible: parent.plus || parent.minus
                                            width: 2
                                            height: parent.height
                                            color: parent.plus ? Theme.synAdded : Theme.synRemoved
                                        }
                                        SxLabel {
                                            id: line
                                            x: Theme.spaceSm
                                            text: parent.modelData.length > 0 ? parent.modelData : " "
                                            textFormat: Text.PlainText
                                            mono: true
                                            font.pixelSize: Theme.fontSizeSm
                                            elide: Text.ElideNone
                                            color: parent.plus || parent.minus ? Theme.textPrimary : Theme.textSecondary
                                        }
                                    }
                                }
                            }
                        }
                        SxButton {
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: Theme.spaceXxs
                            implicitHeight: Theme.sizeControlSm
                            text: qsTr("Undo")
                            iconName: "rotate-ccw"
                            variant: "secondary"
                            opacity: hunkHover.hovered ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                            onClicked: Sessions.revertHunk(root.turnSeq, fileItem.modelData.path, hunk.index)
                        }
                    }
                }
            }
        }
    }
}
