import QtQuick
import QtQuick.Templates as T
import Skyrix

// Popover that picks the project folder of a new session: search, the projects most recently
// used first (tile, name, short path, last activity), then actions to add one. "Clone from
// GitHub…" turns it to the user's repositories: the one picked is cloned and opens.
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

    // "projects" or "repos" (the second view).
    property string view: "projects"
    property string repoQuery: ""
    readonly property var repos: {
        const q = repoQuery.trim().toLowerCase()
        if (q.length === 0) return GitHub.repos
        return GitHub.repos.filter(r => (r.fullName + " " + (r.description || "")).toLowerCase().indexOf(q) >= 0)
    }
    // A clone started here opens as a project when it is done (even after the popover closed).
    property bool awaitingClone: false
    function showRepos() {
        view = "repos"
        repoQuery = ""
        repoSearch.text = ""
        repoList.currentIndex = 0
        // As many rows as fit on the side it opened to (it never covers the composer).
        const w = anchorItem.Window.window
        const top = anchorItem.mapToItem(null, 0, 0).y
        const room = (w ? (openUp ? top : w.height - top - anchorItem.height) : 1e6)
                     - Theme.spaceXs - Theme.spaceSm - 41 - 38
        const rows = Math.max(4, Math.min(maxRows, Math.floor((room - 2 * Theme.spaceXs) / rowHeight)))
        listHeight = rows * rowHeight + 2 * Theme.spaceXs
        if (GitHub.state === "signedIn" && GitHub.repos.length === 0) GitHub.loadRepos()
        repoSearch.forceActiveFocus()
    }
    function showProjects() {
        view = "projects"
        listHeight = Math.max(1, Math.min(recent.length, maxRows)) * rowHeight + 2 * Theme.spaceXs
        if (searchable) search.forceActiveFocus()
    }
    function cloneRepo(r) {
        if (!r || GitHub.cloning.length > 0) return
        awaitingClone = true
        GitHub.cloneRepo(r.fullName)
    }
    Connections {
        target: GitHub
        function onCloned(path) {
            if (!root.awaitingClone) return
            root.awaitingClone = false
            Sessions.addProject(path)
            root.close()
        }
        function onCloneChanged() { if (GitHub.cloneError.length > 0) root.awaitingClone = false }
    }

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
    implicitHeight: view === "repos" ? 40 + 1 + listHeight + (repoFooter.visible ? 1 + repoFooter.implicitHeight : 0)
                                     : (searchable ? search.height + 1 : 0) + listHeight + 1 + footer.implicitHeight
    height: implicitHeight
    margins: Theme.spaceSm // stay inside the window
    padding: 0
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
    onAboutToShow: {
        view = "projects"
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

    contentItem: Item {
      Column {
        id: projectsView
        width: parent.width
        visible: root.view === "projects"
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
                        size: Theme.sizeIconLg + 6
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
            SidebarRow {
                x: Theme.spaceXs
                width: parent.width - 2 * Theme.spaceXs
                iconSource: "qrc:/qt/qml/Skyrix/assets/providers/github.svg"
                text: qsTr("Clone from GitHub…")
                onClicked: root.showRepos()
            }
        }
      }

      // --- GitHub repositories ---------------------------------------------------------
      Column {
        id: reposView
        width: parent.width
        visible: root.view === "repos"
        Item {
            width: parent.width
            height: 40
            SxIconButton {
                id: back
                x: Theme.spaceXs
                anchors.verticalCenter: parent.verticalCenter
                iconName: "chevron-left"
                tooltip: qsTr("Back to projects")
                onClicked: root.showProjects()
            }
            SxTextField {
                id: repoSearch
                anchors.left: back.right
                anchors.right: parent.right
                height: parent.height
                variant: "plain"
                leftPadding: Theme.spaceXs
                font.pixelSize: Theme.fontSizeSm
                placeholderText: qsTr("Search repositories")
                enabled: GitHub.state === "signedIn"
                onTextChanged: { root.repoQuery = text; repoList.currentIndex = 0 }
                Keys.onDownPressed: repoList.currentIndex = Math.min(repoList.currentIndex + 1, repoList.count - 1)
                Keys.onUpPressed: repoList.currentIndex = Math.max(repoList.currentIndex - 1, 0)
                Keys.onReturnPressed: root.cloneRepo(root.repos[repoList.currentIndex])
                Keys.onEnterPressed: root.cloneRepo(root.repos[repoList.currentIndex])
                Keys.onEscapePressed: event => { if (GitHub.cloning.length === 0) { root.showProjects(); event.accepted = true } }
                Keys.onBacktabPressed: back.forceActiveFocus()
            }
        }
        Rectangle { width: parent.width; height: 1; color: Theme.border }

        Item {
            width: parent.width
            height: root.listHeight

            ListView {
                id: repoList
                anchors.fill: parent
                visible: GitHub.state === "signedIn" && !GitHub.reposLoading && GitHub.reposError.length === 0
                topMargin: Theme.spaceXs
                bottomMargin: Theme.spaceXs
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                highlightMoveDuration: 0
                keyNavigationEnabled: false
                model: root.repos
                T.ScrollBar.vertical: SxScrollBar {}
                delegate: T.ItemDelegate {
                    id: rrow
                    required property var modelData
                    required property int index
                    readonly property bool cloningThis: GitHub.cloning === modelData.fullName
                    x: Theme.spaceXs
                    width: repoList.width - 2 * Theme.spaceXs
                    implicitHeight: root.rowHeight
                    enabled: GitHub.cloning.length === 0 || cloningThis
                    opacity: enabled ? 1 : 0.5
                    hoverEnabled: true
                    leftPadding: Theme.spaceSm + 2
                    rightPadding: Theme.spaceSm + 2
                    topPadding: 0
                    bottomPadding: 0
                    Accessible.name: modelData.fullName
                    onHoveredChanged: if (hovered) repoList.currentIndex = index
                    onClicked: root.cloneRepo(modelData)
                    contentItem: Item {
                        Column {
                            anchors.left: parent.left
                            anchors.right: rtrail.left
                            anchors.rightMargin: Theme.spaceMd
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 1
                            Row {
                                width: parent.width
                                spacing: Theme.spaceXs
                                SxLabel {
                                    id: repoName
                                    text: rrow.modelData.name
                                    font.pixelSize: Theme.fontSizeSm
                                    font.weight: Theme.fontWeightMedium
                                    elide: Text.ElideRight
                                    width: Math.min(implicitWidth, parent.width - ownerLabel.width - privTag.width - 2 * parent.spacing)
                                }
                                SxLabel {
                                    id: ownerLabel
                                    text: rrow.modelData.owner
                                    muted: true
                                    font.pixelSize: Theme.fontSizeXs
                                    anchors.baseline: repoName.baseline
                                }
                                Rectangle {
                                    id: privTag
                                    visible: rrow.modelData.private
                                    width: visible ? privLabel.implicitWidth + 2 * Theme.spaceXs + 2 : 0
                                    height: 16
                                    radius: Theme.radiusXs
                                    color: "transparent"
                                    border.width: 1
                                    border.color: Theme.border
                                    anchors.verticalCenter: repoName.verticalCenter
                                    SxLabel { id: privLabel; anchors.centerIn: parent; text: qsTr("Private"); muted: true; font.pixelSize: 10 }
                                }
                            }
                            SxLabel {
                                width: parent.width
                                visible: text.length > 0
                                text: rrow.modelData.description || ""
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                elide: Text.ElideRight
                            }
                        }
                        Item {
                            id: rtrail
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: rrow.cloningThis ? cloneState.implicitWidth : rtime.implicitWidth
                            height: parent.height
                            SxLabel {
                                id: rtime
                                visible: !rrow.cloningThis
                                text: rrow.modelData.time || ""
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Row {
                                id: cloneState
                                visible: rrow.cloningThis
                                spacing: Theme.spaceXs
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                SxProgressRing {
                                    size: Theme.sizeIconSm
                                    value: Math.max(0.08, GitHub.cloneProgress)
                                    fillColor: Theme.textPrimary
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                SxLabel {
                                    text: GitHub.cloneProgress > 0 ? Math.round(GitHub.cloneProgress * 100) + " %" : qsTr("Cloning…")
                                    secondary: true
                                    font.pixelSize: Theme.fontSizeXs
                                    font.features: { "tnum": 1 }
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }
                        }
                    }
                    background: Rectangle { radius: Theme.radiusSm; color: rrow.ListView.isCurrentItem && rrow.enabled ? Theme.bgHover : "transparent" }
                }

                SxLabel {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Theme.spaceXl
                    horizontalAlignment: Text.AlignHCenter
                    visible: repoList.count === 0
                    text: GitHub.repos.length === 0 ? qsTr("No repositories on this account yet") : qsTr("No repository matches “%1”").arg(root.repoQuery.trim())
                    muted: true
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            // Not connected / loading / failed: one calm message in the middle.
            Column {
                visible: !repoList.visible
                anchors.centerIn: parent
                width: parent.width - 2 * Theme.spaceXl
                spacing: Theme.spaceMd
                SxIcon {
                    visible: !GitHub.reposLoading
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: "qrc:/qt/qml/Skyrix/assets/providers/github.svg"
                    size: 24
                    color: Theme.textMuted
                }
                SxProgressRing {
                    visible: GitHub.reposLoading
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: 20
                    value: 0.3
                    fillColor: Theme.textSecondary
                    RotationAnimator on rotation { running: (GitHub.reposLoading && root.visible) && Theme.ambient; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
                }
                SxLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    text: GitHub.state !== "signedIn" ? qsTr("Connect your GitHub account to start sessions in your repositories.")
                        : GitHub.reposLoading ? qsTr("Loading repositories…")
                        : GitHub.reposError
                    secondary: true
                    font.pixelSize: Theme.fontSizeSm
                }
                SxButton {
                    visible: !GitHub.reposLoading
                    anchors.horizontalCenter: parent.horizontalCenter
                    variant: GitHub.state !== "signedIn" ? "primary" : "secondary"
                    text: GitHub.state !== "signedIn" ? qsTr("Connect GitHub") : qsTr("Try again")
                    onClicked: {
                        if (GitHub.state !== "signedIn") { root.close(); Workspace.devOpen("settings:connections") }
                        else GitHub.loadRepos()
                    }
                }
            }
        }

        Rectangle { visible: repoFooter.visible; width: parent.width; height: 1; color: Theme.border }
        Item {
            id: repoFooter
            visible: GitHub.cloneError.length > 0 || GitHub.cloning.length > 0
            width: parent.width
            implicitHeight: Math.max(36, footLabel.implicitHeight + 2 * Theme.spaceSm)
            SxLabel {
                id: footLabel
                anchors.left: parent.left
                anchors.leftMargin: Theme.spaceMd
                anchors.right: cancelClone.visible ? cancelClone.left : parent.right
                anchors.rightMargin: Theme.spaceSm
                anchors.verticalCenter: parent.verticalCenter
                text: GitHub.cloning.length > 0 ? qsTr("Cloning %1 to %2").arg(GitHub.cloning).arg(qsTr("Documents › GitHub"))
                                                : GitHub.cloneError
                color: GitHub.cloning.length > 0 ? Theme.textMuted : Theme.warning
                font.pixelSize: Theme.fontSizeXs
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                maximumLineCount: 3
            }
            SxButton {
                id: cancelClone
                visible: GitHub.cloning.length > 0
                anchors.right: parent.right
                anchors.rightMargin: Theme.spaceSm
                anchors.verticalCenter: parent.verticalCenter
                variant: "ghost"
                text: qsTr("Cancel")
                onClicked: { root.awaitingClone = false; GitHub.cancelClone() }
            }
        }
      }
    }
    background: SxPopupBackground { radius: Theme.radiusLg }
}
