import QtQuick
import QtQuick.Templates as T
import Skyrix

// Side panel → Files: the project tree from Files (C++), git status at the right.
// Files are created, renamed, copied, moved (also by dragging, to and from the
// system) and deleted here; the tree follows the disk by itself.
Item {
    id: root
    // The shown session's folder: its sandbox (git worktree), else the project.
    readonly property string projectPath: Workspace.panelRoot
    property bool active: false
    onProjectPathChanged: Files.root = projectPath
    onActiveChanged: if (active) Files.refreshSoon()
    Component.onCompleted: { Files.root = projectPath; shownSession = Workspace.panelSession }

    // Each session keeps the tree as it left it: open folders, selection, filter, scroll.
    property string shownSession: ""
    property var sessionViews: ({})
    // Set while a session's tree is being brought back (its folder may still be read):
    // where it was scrolled. The open folders are in `expanded` meanwhile.
    property var pendingView: null
    Connections {
        target: Workspace
        function onPanelSessionLeaving(session) {
            if (session !== root.shownSession) return
            const open = []
            for (let r = 0; r < tree.rows; ++r)
                if (tree.isExpanded(r)) open.push(Files.pathOf(tree.index(r, 0)))
            root.sessionViews[session] = {
                folder: Files.root, expanded: open, selected: root.selected,
                selection: root.selection, filter: filterField.text, contentY: tree.contentY
            }
        }
        function onPanelSessionChanged() { root.showSession(Workspace.panelSession) }
        function onPanelSessionRenamed(from, to) {
            if (root.shownSession === from) root.shownSession = to
        }
        function onPanelSessionClosed(session) { delete root.sessionViews[session] }
    }
    function showSession(key) {
        if (key === shownSession) return
        shownSession = key
        const v = sessionViews[key]
        delete sessionViews[key]
        const same = v !== undefined && v.folder === Files.root
        filterField.text = same ? v.filter : ""
        expanded = same ? v.expanded : []
        selected = same ? v.selected : ""
        selection = same ? v.selection : []
        pendingView = { contentY: same ? v.contentY : 0 }
        tree.collapseRecursively()
        restore.restart() // again when the folder has been read (onModelReset)
    }

    function focusFilter() { filterField.forceActiveFocus(); filterField.selectAll() }
    function collapseAll() { root.expanded = []; tree.collapseRecursively() }

    // Buttons for the panel's header (the frame takes this item).
    readonly property Item actions: Row {
        visible: root.projectPath.length > 0
        spacing: 2
        SxIconButton {
            iconName: "chevrons-in"
            size: Theme.sizeControlSm + 2
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("Collapse all")
            onClicked: root.collapseAll()
        }
        // No refresh button: the tree follows the disk by itself (DirWatcher).
    }

    // Filter: names as you type; "?" first searches inside the files.
    readonly property bool contentMode: filterField.text.indexOf("?") === 0
    readonly property string query: (contentMode ? filterField.text.substring(1) : filterField.text).trim()
    readonly property bool filtering: query.length > 0
    property var contentHits: []
    property string contentFor: "" // the text contentHits answer
    readonly property bool searching: contentMode && filtering && contentFor !== query
    readonly property var results: {
        if (!filtering) return []
        if (!contentMode) { Files.fileCount; return Files.search(query, 200) }
        const out = []
        let last = ""
        for (const h of contentHits) {
            if (h.path !== last) { out.push({ header: true, path: h.path, iconName: h.iconName }); last = h.path }
            out.push(h)
        }
        return out
    }
    onQueryChanged: if (contentMode) contentTimer.restart()
    onContentModeChanged: if (contentMode) contentTimer.restart()
    Timer { id: contentTimer; interval: 160; onTriggered: if (root.contentMode) Files.findInFiles(root.query) }
    Connections {
        target: Files
        function onContentFound(text, hits) { root.contentHits = hits; root.contentFor = text.trim() }
    }
    function openResult(r) {
        if (!r || r.header) return
        if (r.line !== undefined) Workspace.openFile(r.path, r.line)
        else if (r.isDir) { filterField.text = ""; root.reveal(r.path); root.select(r.path); const i = Files.indexOfPath(r.path); tree.expand(tree.rowAtIndex(i)) }
        else { root.select(r.path); Workspace.openFile(r.path) }
    }
    function esc(t) { return String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }

    // The items the keyboard and the menu act on. `selected` is the one last clicked
    // (also the anchor of a Shift range; "" = the project folder), `selection` all of them.
    property string selected: ""
    property var selection: []
    property string selectAfterReset: ""
    function select(path) {
        selected = path
        selection = path.length > 0 ? [path] : []
        root.forceActiveFocus()
    }
    function isPicked(path) { return selection.indexOf(path) >= 0 }
    function toggle(path) {
        const i = selection.indexOf(path)
        const next = selection.slice()
        if (i >= 0) next.splice(i, 1); else next.push(path)
        selection = next
        selected = i >= 0 ? (next.length > 0 ? next[next.length - 1] : "") : path
        root.forceActiveFocus()
    }
    // Shift: everything between the anchor and `path` in the visible rows.
    function selectRange(path) {
        let a = -1, b = -1
        for (let r = 0; r < tree.rows; ++r) {
            const p = Files.pathOf(tree.index(r, 0))
            if (p === selected) a = r
            if (p === path) b = r
        }
        if (a < 0 || b < 0) { select(path); return }
        const out = []
        for (let r = Math.min(a, b); r <= Math.max(a, b); ++r) out.push(Files.pathOf(tree.index(r, 0)))
        selection = out
        root.forceActiveFocus()
    }
    function selectAll() {
        const out = []
        for (let r = 0; r < tree.rows; ++r) out.push(Files.pathOf(tree.index(r, 0)))
        selection = out
    }
    // What a command acts on: the selection, or the one item under the pointer.
    function targets(path) { return isPicked(path) ? selection : [path] }
    // Move the selection one visible row up or down.
    function step(delta) {
        let at = -1
        for (let r = 0; r < tree.rows; ++r)
            if (Files.pathOf(tree.index(r, 0)) === selected) { at = r; break }
        const r = Math.max(0, Math.min(tree.rows - 1, at < 0 ? 0 : at + delta))
        if (tree.rows === 0) return
        select(Files.pathOf(tree.index(r, 0)))
        tree.positionViewAtRow(r, TableView.Contain)
    }

    // Expanded folders by path, restored after every model reset.
    property var expanded: []
    Connections {
        target: Files
        function onModelAboutToBeReset() {
            if (root.pendingView) return // a session's tree is still being brought back
            const out = []
            for (let r = 0; r < tree.rows; ++r)
                if (tree.isExpanded(r)) out.push(Files.pathOf(tree.index(r, 0)))
            if (out.length > 0 || Files.root === root.projectPath) root.expanded = out
        }
        function onModelReset() { restore.restart() }
        // Another folder: what was open there means nothing here (a session's own comes
        // after this, showSession).
        function onRootChanged() { root.expanded = []; root.selected = ""; root.selection = [] }
        function onFailed(message) { Workspace.toastRequested(message, "danger") }
        function onDone(paths) {
            root.selected = paths[paths.length - 1]
            root.selection = paths
            root.selectAfterReset = paths[paths.length - 1]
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
            // A session shown again: where its tree was scrolled (once its rows are there).
            if (root.pendingView && (tree.rows > 0 || !Files.loading)) {
                tree.forceLayout()
                tree.contentY = Math.max(0, Math.min(root.pendingView.contentY, tree.contentHeight - tree.height))
                root.pendingView = null
            }
        }
    }

    // --- Keyboard ------------------------------------------------------------
    Keys.onPressed: (event) => {
        const ctrl = event.modifiers & Qt.ControlModifier
        const sel = root.selected
        const all = root.selection
        const one = all.length === 1
        if (event.key === Qt.Key_Delete && all.length > 0) confirmDelete.ask(all)
        else if (event.key === Qt.Key_F2 && one) nameDialog.ask("rename", sel)
        else if (ctrl && event.key === Qt.Key_C && all.length > 0) Files.toClipboard(all, false)
        else if (ctrl && event.key === Qt.Key_X && all.length > 0) Files.toClipboard(all, true)
        else if (ctrl && event.key === Qt.Key_V && Files.canPaste) Files.paste(Files.folderOf(sel))
        else if (ctrl && event.key === Qt.Key_D && all.length > 0) Files.duplicate(all)
        else if (ctrl && event.key === Qt.Key_A) root.selectAll()
        else if (ctrl && event.key === Qt.Key_Z && Files.canUndo) Files.undo()
        else if (event.key === Qt.Key_Escape && all.length > 0) root.select("")
        else if (event.key === Qt.Key_Up) root.step(-1)
        else if (event.key === Qt.Key_Down) root.step(1)
        else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && one && !Files.data(Files.indexOfPath(sel), Qt.UserRole + 4)) Workspace.openFile(sel)
        else return
        event.accepted = true
    }

    SxTextField {
        id: filterField
        visible: root.projectPath.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.spaceSm
        anchors.rightMargin: Theme.spaceSm
        y: Theme.spaceXxs
        implicitHeight: Theme.sizeControlMd
        iconName: "search"
        placeholderText: qsTr("Filter, or ? to search")
        font.pixelSize: Theme.fontSizeSm
        Keys.onEscapePressed: { if (text.length > 0) text = ""; else root.forceActiveFocus() }
        Keys.onDownPressed: if (resultList.count > 0) { resultList.currentIndex = resultList.firstItem(); resultList.forceActiveFocus() }
        onAccepted: root.openResult(root.results[resultList.firstItem()])
    }

    // Matches: names (fuzzy), or lines inside files grouped by file.
    ListView {
        id: resultList
        visible: root.filtering
        anchors.fill: parent
        anchors.topMargin: filterField.y + filterField.height + Theme.spaceXs
        anchors.leftMargin: Theme.spaceXs
        anchors.rightMargin: Theme.spaceXs
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.results
        T.ScrollBar.vertical: SxScrollBar {}
        currentIndex: -1
        highlightFollowsCurrentItem: false
        keyNavigationEnabled: false
        function firstItem() {
            for (let i = 0; i < root.results.length; ++i) if (!root.results[i].header) return i
            return -1
        }
        function step(d) {
            let i = currentIndex
            do { i += d } while (i >= 0 && i < count && root.results[i].header)
            if (i >= 0 && i < count) { currentIndex = i; positionViewAtIndex(i, ListView.Contain) }
            else if (i < 0) { currentIndex = -1; filterField.forceActiveFocus() }
        }
        Keys.onDownPressed: step(1)
        Keys.onUpPressed: step(-1)
        Keys.onReturnPressed: root.openResult(root.results[currentIndex])
        Keys.onEnterPressed: root.openResult(root.results[currentIndex])
        Keys.onEscapePressed: { filterField.text = ""; filterField.forceActiveFocus() }
        delegate: T.ItemDelegate {
            id: hit
            required property var modelData
            required property int index
            readonly property bool header: modelData.header === true
            readonly property bool line: modelData.line !== undefined
            width: resultList.width
            implicitHeight: header ? Theme.sizeControlMd + (index > 0 ? Theme.spaceXs : 0) : Theme.sizeControlMd
            enabled: !header
            hoverEnabled: true
            leftPadding: line ? Theme.spaceXl : Theme.spaceSm
            rightPadding: Theme.spaceSm
            onClicked: root.openResult(modelData)
            contentItem: Item {
                SxIcon {
                    id: hitIcon
                    visible: !hit.line
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: hit.header && hit.index > 0 ? Theme.spaceXs / 2 : 0
                    name: hit.modelData.iconName || "file"
                    size: 15
                    color: Theme.textMuted
                }
                SxLabel {
                    anchors.left: hit.line ? parent.left : hitIcon.right
                    anchors.leftMargin: hit.line ? 0 : Theme.spaceSm
                    anchors.right: lineNo.left
                    anchors.rightMargin: Theme.spaceSm
                    anchors.verticalCenter: hitIcon.verticalCenter
                    textFormat: Text.StyledText
                    elide: Text.ElideRight
                    font.pixelSize: Theme.fontSizeSm
                    font.family: hit.line ? Theme.fontMonoResolved : Theme.fontUiResolved
                    color: Theme.textSecondary
                    text: {
                        const m = hit.modelData
                        if (hit.header) {
                            const slash = m.path.lastIndexOf("/")
                            return "<font color='" + Theme.textPrimary + "'>" + root.esc(m.path.substring(slash + 1)) + "</font>"
                                + (slash > 0 ? "&nbsp;&nbsp;<font color='" + Theme.textMuted + "'>" + root.esc(m.path.substring(0, slash)) + "</font>" : "")
                        }
                        if (hit.line)
                            return root.esc(m.text.substring(0, m.start))
                                + "<font color='" + Theme.textPrimary + "'><b>" + root.esc(m.text.substr(m.start, m.length)) + "</b></font>"
                                + root.esc(m.text.substring(m.start + m.length))
                        return "<font color='" + (m.status && m.status.length > 0 ? statusColor(m.status) : Theme.textPrimary) + "'>" + root.esc(m.name) + "</font>"
                            + (m.dir.length > 0 ? "&nbsp;&nbsp;<font color='" + Theme.textMuted + "'>" + root.esc(m.dir) + "</font>" : "")
                    }
                    function statusColor(s) { return s === "M" ? Theme.warning : s === "A" || s === "U" ? Theme.success : Theme.danger }
                }
                SxLabel {
                    id: lineNo
                    visible: hit.line
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? implicitWidth : 0
                    text: hit.line ? hit.modelData.line : ""
                    mono: true
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                }
            }
            background: Rectangle {
                radius: Theme.radiusSm
                color: hit.header ? "transparent" : hit.index === resultList.currentIndex && resultList.activeFocus ? Theme.bgActive
                     : hit.hovered ? Theme.bgHover : "transparent"
            }
        }
        SxLabel {
            anchors.horizontalCenter: parent.horizontalCenter
            y: Theme.spaceXl
            visible: resultList.count === 0
            text: root.searching ? qsTr("Searching…") : qsTr("No matches")
            muted: true
        }
    }

    // A folder opens or closes on click, after the click is over (changing rows inside
    // the delegate's own click handler pulls the delegate away under the pointer).
    Timer {
        id: folderToggle
        property int row: -1
        interval: 0
        function toggle(r) { row = r; restart() }
        onTriggered: if (row >= 0) tree.toggleExpanded(row)
    }

    TreeView {
        id: tree
        anchors.fill: parent
        anchors.topMargin: filterField.visible ? filterField.y + filterField.height + Theme.spaceXs : Theme.spaceXs
        anchors.leftMargin: Theme.spaceXs
        anchors.rightMargin: Theme.spaceXs
        visible: root.projectPath.length > 0 && Files.fileCount > 0 && !root.filtering
        clip: true
        T.ScrollBar.vertical: SxScrollBar {}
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
            required property int row
            implicitWidth: tree.width
            implicitHeight: Theme.sizeControlMd
            indentation: Theme.spaceMd + 2
            leftMargin: Theme.spaceXs
            hoverEnabled: true
            readonly property bool chosen: root.isPicked(d.model.path)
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
                    name: d.model.isDir ? (d.expanded ? "folder-open" : "folder") : d.model.iconName
                    size: 15
                    color: Theme.textMuted
                }
                SxLabel {
                    anchors.left: icon.right
                    anchors.leftMargin: Theme.spaceSm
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
                const mods = Qt.application.keyboardModifiers
                if (mods & Qt.ControlModifier) root.toggle(d.model.path)
                else if (mods & Qt.ShiftModifier) root.selectRange(d.model.path)
                else {
                    root.select(d.model.path)
                    if (d.model.isDir) folderToggle.toggle(d.row)
                    else Workspace.openFile(d.model.path)
                }
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (point) => {
                    if (!root.isPicked(d.model.path)) root.select(d.model.path)
                    else root.selected = d.model.path
                    menu.path = d.model.path
                    menu.paths = root.selection
                    menu.popup(d, point.position.x, point.position.y)
                }
            }

            // Drag out (to a folder here, or to the system as files).
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
            Drag.proposedAction: Qt.MoveAction
            Drag.mimeData: ({ "text/uri-list": Files.urlsOf(root.targets(d.model.path)).map(u => "" + u).join("\r\n") })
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
            // Taps on a row reach this handler too: they are the row's.
            if (tree.visible && tree.cellAtPosition(tree.contentItem.mapFromItem(root, point.position), true).y >= 0) return
            root.select("")
            if (button === Qt.RightButton) { menu.path = ""; menu.paths = []; menu.popup(root, point.position.x, point.position.y) }
        }
    }

    SxMenu {
        id: menu
        property string path
        property var paths: []
        readonly property bool item: path.length > 0
        readonly property bool many: paths.length > 1
        readonly property bool single: item && !many
        readonly property string folder: Files.folderOf(path)
        readonly property bool isDir: item && folder === path
        SxMenuItem { visible: menu.single && !menu.isDir; height: visible ? implicitHeight : 0; text: qsTr("Open"); iconName: "file"; onTriggered: Workspace.openFile(menu.path) }
        SxMenuItem { visible: !menu.many; height: visible ? implicitHeight : 0; text: qsTr("New file…"); iconName: "file"; onTriggered: nameDialog.ask("file", menu.folder) }
        SxMenuItem { visible: !menu.many; height: visible ? implicitHeight : 0; text: qsTr("New folder…"); iconName: "folder-plus"; onTriggered: nameDialog.ask("folder", menu.folder) }
        SxMenuSeparator { visible: !menu.many; height: visible ? implicitHeight : 0 }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Cut"); iconName: "scissors"; shortcutText: "Ctrl+X"; onTriggered: Files.toClipboard(menu.paths, true) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Copy"); iconName: "copy"; shortcutText: "Ctrl+C"; onTriggered: Files.toClipboard(menu.paths, false) }
        SxMenuItem { enabled: Files.canPaste; text: qsTr("Paste"); iconName: "clipboard"; shortcutText: "Ctrl+V"; onTriggered: Files.paste(menu.folder) }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Duplicate"); iconName: "layers"; shortcutText: "Ctrl+D"; onTriggered: Files.duplicate(menu.paths) }
        SxMenuItem { visible: menu.single; height: visible ? implicitHeight : 0; text: qsTr("Rename…"); iconName: "pencil"; shortcutText: "F2"; onTriggered: nameDialog.ask("rename", menu.path) }
        SxMenuSeparator { visible: !menu.many; height: visible ? implicitHeight : 0 }
        SxMenuItem { visible: !menu.many; height: visible ? implicitHeight : 0; text: qsTr("Copy path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, true) }
        SxMenuItem { visible: menu.single; height: visible ? implicitHeight : 0; text: qsTr("Copy relative path"); iconName: "copy"; onTriggered: Files.copyPath(menu.path, false) }
        SxMenuItem { visible: !menu.many; height: visible ? implicitHeight : 0; text: qsTr("Show in folder"); iconName: "external"; onTriggered: Files.reveal(menu.path) }
        SxMenuSeparator { visible: Files.canUndo; height: visible ? implicitHeight : 0 }
        SxMenuItem { visible: Files.canUndo; height: visible ? implicitHeight : 0; text: qsTr("Undo"); iconName: "rotate-ccw"; shortcutText: "Ctrl+Z"; onTriggered: Files.undo() }
        SxMenuSeparator { visible: menu.item; height: visible ? implicitHeight : 0 }
        SxMenuItem { visible: menu.item; height: visible ? implicitHeight : 0; text: qsTr("Delete…"); iconName: "trash"; destructive: true; shortcutText: "Del"; onTriggered: confirmDelete.ask(menu.paths) }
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
        property var targets: []
        function ask(p) { targets = p; open() }
        title: targets.length === 1 ? qsTr("Delete “%1”?").arg(targets[0].substring(targets[0].lastIndexOf("/") + 1))
                                    : qsTr("Delete %n items?", "", targets.length || 0)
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
                onClicked: { Files.remove(confirmDelete.targets); root.select(""); confirmDelete.close() }
            }
        ]
    }

    Column {
        anchors.centerIn: parent
        visible: !tree.visible && !root.filtering
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "folder"; size: 20; color: Theme.textMuted }
        SxLabel { horizontalAlignment: Text.AlignHCenter;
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
            if (what === "files:menu") { root.select("README.md"); menu.path = "README.md"; menu.paths = ["README.md"]; menu.popup(root, root.width / 3, 120) }
            else if (what === "files:multi") {
                const out = []
                for (let r = 0; r < Math.min(tree.rows, 4); ++r) if (r !== 1) out.push(Files.pathOf(tree.index(r, 0)))
                root.selection = out; root.selected = out[out.length - 1]
                menu.path = root.selected; menu.paths = out; menu.popup(root, root.width / 3, 120)
            }
            else if (what === "files:select") {
                const out = []
                for (let r = 0; r < Math.min(tree.rows, 5); ++r) if (r !== 2) out.push(Files.pathOf(tree.index(r, 0)))
                root.selection = out; root.selected = out[out.length - 1]
            }
            else if (what === "files:new") nameDialog.ask("file", "")
        }
    }
}
