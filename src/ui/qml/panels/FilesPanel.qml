import QtQuick
import QtQuick.Templates as T
import Skyrix

// Side panel → Files: the project tree from Files (C++), git status at the right.
// Expanded folders survive refreshes (the model resets when files change).
Item {
    id: root
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
    property bool active: false
    onProjectPathChanged: Files.root = projectPath
    onActiveChanged: if (active) Files.refreshSoon()
    Component.onCompleted: Files.root = projectPath

    function refresh() { Files.refresh() }

    // Expanded folders by path, restored after every model reset.
    property var expanded: []
    Connections {
        target: Files
        function onModelAboutToBeReset() {
            const out = []
            for (let r = 0; r < tree.rows; ++r)
                if (tree.isExpanded(r)) out.push(Files.pathOf(tree.index(r, 0)))
            if (out.length > 0 || Files.root === root.projectPath) root.expanded = out
        }
        function onModelReset() { restore.restart() }
        function onRootChanged() { root.expanded = [] }
    }
    Timer {
        id: restore
        interval: 0
        onTriggered: {
            for (const p of root.expanded) {
                const idx = Files.indexOfPath(p)
                if (!idx.valid) continue
                tree.expandToIndex(idx)
                tree.expand(tree.rowAtIndex(idx))
            }
        }
    }

    TreeView {
        id: tree
        anchors.fill: parent
        anchors.topMargin: Theme.spaceXs
        anchors.leftMargin: Theme.spaceXs
        anchors.rightMargin: Theme.spaceXs
        visible: root.projectPath.length > 0 && Files.fileCount > 0
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: Files
        selectionModel: ItemSelectionModel {}
        // Dev hook (--open panel:files): a folder open for the screenshot.
        Connections {
            target: Workspace
            function onDevOpen(what) {
                if (what !== "files") return
                for (let r = 0; r < tree.rows; ++r)
                    if (Files.data(tree.index(r, 0), Qt.UserRole + 4)) { tree.expand(r); break }
            }
        }

        delegate: T.TreeViewDelegate {
            id: d
            required property var model
            implicitWidth: tree.width
            implicitHeight: Theme.sizeControlSm
            indentation: Theme.spaceMd + 2
            leftMargin: Theme.spaceXs
            hoverEnabled: true
            readonly property string status: d.model.status !== undefined ? d.model.status : ""
            readonly property color statusColor: status === "M" ? Theme.warning
                                               : status === "A" || status === "U" ? Theme.success
                                               : status === "D" || status === "C" ? Theme.danger
                                               : Theme.textMuted

            indicator: SxIcon {
                x: d.leftMargin + d.depth * d.indentation
                anchors.verticalCenter: parent.verticalCenter
                name: d.expanded ? "chevron-down" : "chevron-right"
                size: 12
                color: Theme.textMuted
                visible: d.isTreeNode && d.hasChildren
            }
            leftPadding: d.leftMargin + d.depth * d.indentation + 14
            rightPadding: Theme.spaceSm

            contentItem: Item {
                SxIcon {
                    id: icon
                    anchors.verticalCenter: parent.verticalCenter
                    name: d.model.isDir ? (d.expanded ? "folder-open" : "folder") : "file"
                    size: 14
                    color: Theme.textMuted
                }
                SxLabel {
                    anchors.left: icon.right
                    anchors.leftMargin: Theme.spaceXs + 2
                    anchors.right: mark.left
                    anchors.rightMargin: Theme.spaceSm
                    anchors.verticalCenter: parent.verticalCenter
                    text: d.model.display
                    elide: Text.ElideMiddle
                    color: d.status.length > 0 && d.status !== "*" ? d.statusColor
                         : d.current || d.hovered ? Theme.textPrimary : Theme.textSecondary
                }
                // Git status: a letter on files, a dot on folders with changes below.
                Item {
                    id: mark
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: d.status.length > 0 ? 12 : 0
                    height: parent.height
                    SxLabel {
                        anchors.centerIn: parent
                        visible: d.status.length > 0 && d.status !== "*"
                        text: d.status
                        mono: true
                        font.pixelSize: Theme.fontSizeXs
                        font.weight: Theme.fontWeightMedium
                        color: d.statusColor
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        visible: d.status === "*"
                        width: 5; height: 5; radius: 2.5
                        color: Theme.warning
                        opacity: 0.8
                    }
                }
            }
            background: Rectangle {
                radius: Theme.radiusSm
                color: d.current ? Theme.bgActive : d.hovered ? Theme.bgHover : "transparent"
            }
            onClicked: if (!d.model.isDir) Workspace.openFile(d.model.path)
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (point) => { menu.path = d.model.path; menu.popup() }
            }
        }
    }

    SxMenu {
        id: menu
        property string path
        SxMenuItem { text: qsTr("Open"); iconName: "file"; onTriggered: Workspace.openFile(menu.path) }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Copy path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, true) }
        SxMenuItem { text: qsTr("Copy relative path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, false) }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Show in folder"); iconName: "external"; onTriggered: Files.reveal(menu.path) }
    }

    Column {
        anchors.centerIn: parent
        visible: !tree.visible
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { name: "folder"; size: 20; color: Theme.textMuted }
        SxLabel {
            width: parent.width
            topPadding: Theme.spaceXs
            font.weight: Theme.fontWeightMedium
            text: root.projectPath.length === 0 ? qsTr("No project open")
                : Files.loading ? qsTr("Reading the folder…") : qsTr("The folder is empty")
        }
    }
}
