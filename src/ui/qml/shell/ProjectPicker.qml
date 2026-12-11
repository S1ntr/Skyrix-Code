import QtQuick
import QtQuick.Templates as T
import Skyrix

// Popover that picks the project folder of a new session: search, the projects most recently
// used first (tile, name, short path, last activity), then actions to add one.
// Keyboard: type to filter, ↑/↓ to move, Enter to pick, Esc to close.
T.Popup {
    id: root
    // The chip it opens from (placement above or below is decided when opening).
    property Item anchorItem: parent

    readonly property int rowHeight: 44
    readonly property int maxRows: 7
    property string query: ""
    readonly property var recent: Workspace.projects.slice().sort((a, b) => b.lastActive - a.lastActive)
    readonly property var filtered: {
        const q = query.trim().toLowerCase()
        if (q.length === 0) return recent
        return recent.filter(p => (Workspace.projectLabel(p.name) + " " + p.name + " " + p.path).toLowerCase().indexOf(q) >= 0)
    }
    readonly property bool searchable: recent.length > 0

    function pick(p) {
        if (!p) return
        Workspace.newSession(p.id)
        close()
    }

    property bool openUp: false
    // Fixed while open (filtering never makes it jump); a short list leaves no empty block.
    property int listHeight: 0
    function openNear() {
        listHeight = Math.max(1, Math.min(recent.length, maxRows)) * rowHeight + 2 * Theme.spaceXs
        const w = anchorItem.Window.window
        const top = anchorItem.mapToItem(null, 0, 0).y
        const below = w ? w.height - top - anchorItem.height : 1e6
        openUp = below < implicitHeight + Theme.spaceXl && top > below
        open()
    }

    x: 0
    y: openUp ? -height - Theme.spaceXs : anchorItem.height + Theme.spaceXs
    width: 360
    implicitHeight: (searchable ? search.height + 1 : 0) + listHeight + 1 + footer.implicitHeight
    height: implicitHeight
    margins: Theme.spaceSm // stay inside the window
    padding: 0
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
    onAboutToShow: {
        query = ""
        search.text = ""
        const cur = filtered.findIndex(p => p.id === Workspace.currentProjectId)
        list.currentIndex = cur >= 0 ? cur : 0
        list.positionViewAtIndex(list.currentIndex, ListView.Contain)
        if (searchable) search.forceActiveFocus()
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast }
            NumberAnimation { property: "scale"; from: 0.98; to: 1; duration: Theme.motionNormal; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

    contentItem: Column {
        SxTextField {
            id: search
            visible: root.searchable
            width: parent.width
            implicitHeight: 40
            variant: "plain"
            iconName: "search"
            leftPadding: Theme.spaceSm + Theme.spaceMd + Theme.sizeIconSm + Theme.spaceSm
            font.pixelSize: Theme.fontSizeSm
            placeholderText: qsTr("Search projects")
            onTextChanged: { root.query = text; list.currentIndex = 0 }
            Keys.onDownPressed: list.currentIndex = Math.min(list.currentIndex + 1, list.count - 1)
            Keys.onUpPressed: list.currentIndex = Math.max(list.currentIndex - 1, 0)
            Keys.onReturnPressed: root.pick(root.filtered[list.currentIndex])
            Keys.onEnterPressed: root.pick(root.filtered[list.currentIndex])
        }
        Rectangle { visible: root.searchable; width: parent.width; height: 1; color: Theme.border }

        ListView {
            id: list
            width: parent.width
            height: root.listHeight
            topMargin: Theme.spaceXs
            bottomMargin: Theme.spaceXs
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            keyNavigationEnabled: false
            model: root.filtered
            delegate: T.ItemDelegate {
                id: row
                required property var modelData
                required property int index
                readonly property bool current: modelData.id === Workspace.currentProjectId
                readonly property bool lit: ListView.isCurrentItem
                x: Theme.spaceXs
                width: list.width - 2 * Theme.spaceXs
                implicitHeight: root.rowHeight
                hoverEnabled: true
                leftPadding: Theme.spaceSm
                rightPadding: Theme.spaceSm + 2
                topPadding: 0
                bottomPadding: 0
                Accessible.name: Workspace.projectLabel(modelData.name)
                onHoveredChanged: if (hovered) list.currentIndex = index
                onClicked: root.pick(modelData)
                contentItem: Item {
                    SxProjectIcon {
                        id: tile
                        project: row.modelData.name
                        size: Theme.sizeControlMd
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Column {
                        anchors.left: tile.right
                        anchors.leftMargin: Theme.spaceSm + 2
                        anchors.right: trail.left
                        anchors.rightMargin: Theme.spaceMd
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1
                        SxLabel {
                            width: parent.width
                            text: Workspace.projectLabel(row.modelData.name)
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Theme.fontWeightMedium
                            elide: Text.ElideRight
                        }
                        SxLabel {
                            width: parent.width
                            text: row.modelData.displayPath || row.modelData.path
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            elide: Text.ElideMiddle
                        }
                    }
                    Item {
                        id: trail
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(check.width, when.implicitWidth)
                        height: parent.height
                        SxIcon {
                            id: check
                            visible: row.current
                            name: "check"
                            size: Theme.sizeIconSm
                            color: Theme.textPrimary
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxLabel {
                            id: when
                            visible: !row.current
                            text: row.modelData.time || ""
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
                background: Rectangle { radius: Theme.radiusSm; color: row.lit ? Theme.bgHover : "transparent" }
                SxToolTip { visible: row.hovered; delay: 700; text: row.modelData.path }
            }

            SxLabel {
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.spaceXl
                horizontalAlignment: Text.AlignHCenter
                visible: list.count === 0
                text: root.recent.length === 0 ? qsTr("No projects yet") : qsTr("No project matches “%1”").arg(root.query.trim())
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
        }

        Rectangle { width: parent.width; height: 1; color: Theme.border }

        Column {
            id: footer
            width: parent.width
            topPadding: Theme.spaceXs
            bottomPadding: Theme.spaceXs
            SidebarRow {
                x: Theme.spaceXs
                width: parent.width - 2 * Theme.spaceXs
                iconName: "folder-plus"
                text: qsTr("Open folder…")
                onClicked: { root.close(); Workspace.addProjectRequested() }
            }
        }
    }
    background: SxPopupBackground { radius: Theme.radiusLg }
}
