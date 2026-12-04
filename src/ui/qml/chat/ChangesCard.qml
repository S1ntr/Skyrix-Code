import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Files the agent changed in one turn, against their state before the turn.
// Review per file and per hunk; undo a hunk, a file or the whole turn.
Rectangle {
    id: root
    property int turnSeq: 0
    // Re-read after every revert (changesRevision) so the card shows the disk as it is.
    readonly property var files: { Sessions.changesRevision; return Sessions.turnChanges(turnSeq) }
    readonly property int added: files.reduce((n, f) => n + f.added, 0)
    readonly property int removed: files.reduce((n, f) => n + f.removed, 0)

    implicitHeight: col.implicitHeight + 2 * Theme.spaceSm
    radius: Theme.radiusMd
    color: "transparent"
    border.width: 1
    border.color: Theme.border

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceSm
        spacing: Theme.spaceXxs

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceXs
            spacing: Theme.spaceSm
            SxIcon { name: "file-diff"; size: Theme.sizeIconSm; color: Theme.textMuted }
            SxLabel {
                text: root.files.length === 0 ? qsTr("All changes of this turn were undone")
                    : root.files.length === 1 ? qsTr("Changed 1 file") : qsTr("Changed %1 files").arg(root.files.length)
                secondary: root.files.length > 0
                muted: root.files.length === 0
                font.weight: Theme.fontWeightMedium
            }
            SxLabel { visible: root.added > 0; text: "+" + root.added; mono: true; font.pixelSize: Theme.fontSizeSm; color: Theme.synAdded }
            SxLabel { visible: root.removed > 0; text: "−" + root.removed; mono: true; font.pixelSize: Theme.fontSizeSm; color: Theme.synRemoved }
            Item { Layout.fillWidth: true }
            SxButton {
                visible: root.files.length > 1
                text: qsTr("Undo all")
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
                Layout.fillWidth: true
                spacing: 0
                Connections { target: Workspace; function onDevOpen(what) { if (what === "changes") fileItem.open = true } }

                T.ItemDelegate {
                    id: fileRow
                    Layout.fillWidth: true
                    implicitHeight: Theme.sizeControlMd
                    hoverEnabled: true
                    leftPadding: Theme.spaceXs
                    rightPadding: Theme.spaceXxs
                    topPadding: 0
                    bottomPadding: 0
                    onClicked: fileItem.open = !fileItem.open
                    contentItem: RowLayout {
                        spacing: Theme.spaceSm
                        SxIcon { name: fileItem.open ? "chevron-down" : "chevron-right"; size: Theme.sizeIconSm; color: Theme.textMuted }
                        SxLabel {
                            Layout.fillWidth: true
                            text: fileItem.modelData.name
                            mono: true
                            font.pixelSize: Theme.fontSizeSm
                            elide: Text.ElideMiddle
                        }
                        SxLabel {
                            visible: !fileItem.modelData.existed || fileItem.modelData.deleted
                            text: !fileItem.modelData.existed ? qsTr("new") : qsTr("deleted")
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                        }
                        SxLabel { visible: fileItem.modelData.added > 0; text: "+" + fileItem.modelData.added; mono: true; font.pixelSize: Theme.fontSizeSm; color: Theme.synAdded }
                        SxLabel { visible: fileItem.modelData.removed > 0; text: "−" + fileItem.modelData.removed; mono: true; font.pixelSize: Theme.fontSizeSm; color: Theme.synRemoved }
                        SxIconButton {
                            iconName: "rotate-ccw"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: !fileItem.modelData.existed ? qsTr("Undo: delete this new file") : qsTr("Undo all changes to this file")
                            onClicked: Sessions.revertFile(root.turnSeq, fileItem.modelData.path)
                        }
                    }
                    background: Rectangle { radius: Theme.radiusSm; color: fileRow.hovered ? Theme.bgHover : "transparent" }
                }

                Repeater {
                    model: fileItem.open ? fileItem.modelData.hunks : []
                    delegate: Rectangle {
                        id: hunk
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spaceLg
                        Layout.topMargin: Theme.spaceXxs
                        Layout.bottomMargin: Theme.spaceXxs
                        implicitHeight: Math.min(hunkLines.implicitHeight, 320) + 2 * Theme.spaceSm
                        radius: Theme.radiusSm
                        color: Theme.codeBg
                        HoverHandler { id: hunkHover }
                        Flickable {
                            anchors.fill: parent
                            anchors.margins: Theme.spaceSm
                            anchors.rightMargin: undoHunk.width + Theme.spaceSm
                            contentWidth: Math.max(width, hunkLines.implicitWidth)
                            contentHeight: hunkLines.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            Column {
                                id: hunkLines
                                Repeater {
                                    model: hunk.modelData.display.split("\n")
                                    delegate: SxLabel {
                                        required property string modelData
                                        text: modelData.length > 0 ? modelData : " "
                                        textFormat: Text.PlainText
                                        mono: true
                                        font.pixelSize: Theme.fontSizeSm
                                        elide: Text.ElideNone
                                        color: modelData.indexOf("+ ") === 0 ? Theme.synAdded
                                             : modelData.indexOf("- ") === 0 ? Theme.synRemoved : Theme.textSecondary
                                    }
                                }
                            }
                        }
                        SxButton {
                            id: undoHunk
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: Theme.spaceXs
                            implicitHeight: Theme.sizeControlSm
                            text: qsTr("Undo")
                            variant: "ghost"
                            opacity: hunkHover.hovered || hovered ? 1 : 0.55
                            onClicked: Sessions.revertHunk(root.turnSeq, fileItem.modelData.path, hunk.index)
                        }
                    }
                }
            }
        }
    }
}
