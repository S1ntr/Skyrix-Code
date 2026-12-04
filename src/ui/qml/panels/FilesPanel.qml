import QtQuick
import QtQuick.Templates as T
import Skyrix

// Side panel → Files: the project tree from Files (C++), git status at the right.
// Files are created, renamed, copied, moved (also by dragging, to and from the
// system) and deleted here; the tree follows the disk by itself.
Item {
    id: root
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
    property bool active: false
    onProjectPathChanged: Files.root = projectPath
    onActiveChanged: if (active) Files.refreshSoon()
    Component.onCompleted: Files.root = projectPath

    function refresh() { Files.refresh() }

    // The item the keyboard and the menu act on ("" = the project folder).
    property string selected: ""
    property string selectAfterReset: ""
    function select(path) { selected = path; root.forceActiveFocus() }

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
        function onRootChanged() { root.expanded = []; root.selected = "" }
        function onFailed(message) { Workspace.toastRequested(message, "danger") }
        function onDone(paths) {
            root.selected = paths[0]
            root.selectAfterReset = paths[0]
            restore.restart()
        }
    }
    function reveal(path) {
        const idx = Files.indexOfPath(path)
        if (!idx.valid) return false
        tree.expandToIndex(idx)
        tree.positionViewAtRow(tree.rowAtIndex(idx), TableView.Contain)
        return true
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
            if (root.selectAfterReset.length > 0 && root.reveal(root.selectAfterReset))
                root.selectAfterReset = ""
        }
    }

    // --- Keyboard ------------------------------------------------------------
    Keys.onPressed: (event) => {
        const ctrl = event.modifiers & Qt.ControlModifier
        const sel = root.selected
        if (event.key === Qt.Key_Delete && sel.length > 0) confirmDelete.ask(sel)
        else if (event.key === Qt.Key_F2 && sel.length > 0) nameDialog.ask("rename", sel)
        else if (ctrl && event.key === Qt.Key_C && sel.length > 0) Files.toClipboard([sel], false)
        else if (ctrl && event.key === Qt.Key_X && sel.length > 0) Files.toClipboard([sel], true)
        else if (ctrl && event.key === Qt.Key_V && Files.canPaste) Files.paste(Files.folderOf(sel))
        else if (ctrl && event.key === Qt.Key_D && sel.length > 0) Files.duplicate(sel)
        else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && sel.length > 0) Workspace.openFile(sel)
        else return
        event.accepted = true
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
            readonly property bool chosen: root.selected === d.model.path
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
                         : d.chosen || d.hovered ? Theme.textPrimary : Theme.textSecondary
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
                color: drop.containsDrag && d.model.isDir ? Theme.bgActive
                     : d.chosen ? Theme.bgActive : d.hovered ? Theme.bgHover : "transparent"
                border.width: drop.containsDrag && d.model.isDir ? 1 : 0
                border.color: Theme.focusRing
            }
            onClicked: {
                root.select(d.model.path)
                if (!d.model.isDir) Workspace.openFile(d.model.path)
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: { root.select(d.model.path); menu.path = d.model.path; menu.popup() }
            }

            // Drag out (to a folder here, or to the system as files).
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
            Drag.proposedAction: Qt.MoveAction
            Drag.mimeData: ({ "text/uri-list": Files.urlsOf([d.model.path]).map(u => "" + u).join("\r\n") })
            Drag.active: dragger.active
            DragHandler { id: dragger; target: null }
            // Drop into the folder of this row (a file row means its folder).
            DropArea {
                id: drop
                anchors.fill: parent
                keys: ["text/uri-list"]
                onDropped: (event) => {
                    Files.drop(event.urls, Files.folderOf(d.model.path), event.proposedAction === Qt.CopyAction)
                    event.acceptProposedAction()
                }
            }
        }
    }

    // Empty space below the rows: drops and the menu go to the project folder.
    DropArea {
        anchors.fill: parent
        z: -1
        keys: ["text/uri-list"]
        onDropped: (event) => {
            Files.drop(event.urls, "", event.proposedAction === Qt.CopyAction)
            event.acceptProposedAction()
        }
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onTapped: (point, button) => {
            root.select("")
            if (button === Qt.RightButton) { menu.path = ""; menu.popup() }
        }
    }

    SxMenu {
        id: menu
        property string path
        readonly property bool item: path.length > 0
        readonly property string folder: Files.folderOf(path)
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Open"); iconName: "file"; onTriggered: Workspace.openFile(menu.path) }
        SxMenuItem { text: qsTr("New file…"); iconName: "file"; onTriggered: nameDialog.ask("file", menu.folder) }
        SxMenuItem { text: qsTr("New folder…"); iconName: "folder-plus"; onTriggered: nameDialog.ask("folder", menu.folder) }
        SxMenuSeparator {}
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Cut"); iconName: "scissors"; shortcutText: "Ctrl+X"; onTriggered: Files.toClipboard([menu.path], true) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Copy"); iconName: "copy"; shortcutText: "Ctrl+C"; onTriggered: Files.toClipboard([menu.path], false) }
        SxMenuItem { enabled: Files.canPaste; text: qsTr("Paste"); iconName: "clipboard"; shortcutText: "Ctrl+V"; onTriggered: Files.paste(menu.folder) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Duplicate"); iconName: "layers"; shortcutText: "Ctrl+D"; onTriggered: Files.duplicate(menu.path) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Rename…"); iconName: "pencil"; shortcutText: "F2"; onTriggered: nameDialog.ask("rename", menu.path) }
        SxMenuSeparator {}
        SxMenuItem { text: qsTr("Copy path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, true) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Copy relative path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, false) }
        SxMenuItem { text: qsTr("Show in folder"); iconName: "external"; onTriggered: Files.reveal(menu.path) }
        SxMenuSeparator { visible: menu.item; height: visible ? implicitHeight : 0 }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Delete…"); iconName: "trash"; destructive: true; shortcutText: "Del"; onTriggered: confirmDelete.ask(menu.path) }
    }

    // New file / new folder / rename.
    SxDialog {
        id: nameDialog
        property string mode: "file"   // file | folder | rename
        property string target: ""     // folder for new items, the item for rename
        function ask(m, t) {
            mode = m
            target = t
            nameField.text = m === "rename" ? t.substring(t.lastIndexOf("/") + 1) : ""
            open()
            nameField.forceActiveFocus()
            // Select the name without its extension when renaming a file.
            const dot = nameField.text.lastIndexOf(".")
            nameField.select(0, m === "rename" && dot > 0 ? dot : nameField.text.length)
        }
        function accept() {
            const name = nameField.text.trim()
            if (name.length === 0) return
            if (mode === "file") Files.createFile(target, name)
            else if (mode === "folder") Files.createFolder(target, name)
            else Files.rename(target, name)
            close()
        }
        title: mode === "file" ? qsTr("New file") : mode === "folder" ? qsTr("New folder") : qsTr("Rename")
        SxTextField {
            id: nameField
            width: parent.width
            placeholderText: nameDialog.mode === "folder" ? qsTr("Folder name") : qsTr("File name")
            onAccepted: nameDialog.accept()
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: nameDialog.close() },
            SxButton {
                text: nameDialog.mode === "rename" ? qsTr("Rename") : qsTr("Create")
                variant: "primary"
                enabled: nameField.text.trim().length > 0
                onClicked: nameDialog.accept()
            }
        ]
    }
    Connections {
        target: Files
        // A new file opens in the editor.
        function onDone(paths) {
            if (nameDialog.mode === "file" && !nameDialog.visible && paths.length === 1 && paths[0].length > 0
                    && !Files.data(Files.indexOfPath(paths[0]), Qt.UserRole + 4))
                createdFile.path = paths[0]
        }
    }
    QtObject {
        id: createdFile
        property string path
        onPathChanged: if (path.length > 0) { Workspace.openFile(path); path = "" }
    }

    SxDialog {
        id: confirmDelete
        property string target
        function ask(p) { target = p; open() }
        title: qsTr("Delete “%1”?").arg(target.substring(target.lastIndexOf("/") + 1))
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: qsTr("It moves to the trash.")
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: confirmDelete.close() },
            SxButton {
                text: qsTr("Delete")
                variant: "danger"
                onClicked: { Files.remove([confirmDelete.target]); root.selected = ""; confirmDelete.close() }
            }
        ]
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

    // Dev hooks (--open panel:files:menu / panel:files:new).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "files:menu") { root.select("README.md"); menu.path = "README.md"; menu.popup(root, root.width / 3, 120) }
            else if (what === "files:new") nameDialog.ask("file", "")
        }
    }
}
