import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Projects are destinations; sessions live under the project they work in.
Rectangle {
    id: root
    color: Theme.bgSidebar
    signal collapseRequested()
    signal settingsRequested()
    signal addProjectRequested()

    // Search (Ctrl+P): titles fuzzy, message text as is; a short pause while typing.
    property string query: ""
    // Long projects show their latest sessions; the rest on request (per project id).
    readonly property int recentLimit: 6
    property var showAll: ({})
    Timer { id: searchTimer; interval: 120; onTriggered: root.query = searchField.text.trim() }
    readonly property var shownProjects: {
        Workspace.projects // follows renames, new sessions, running state
        return query.length > 0 ? Sessions.searchSessions(query) : Workspace.projects
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.border
    }

    // Own title bar (Windows): the brand row moves the window.
    SxWindowDragArea { width: parent.width; height: Theme.sizeTitleBar }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        // Brand
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeTitleBar
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            Image {
                source: "qrc:/qt/qml/Skyrix/assets/icon/icon-64.png"
                sourceSize: Qt.size(18, 18)
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
            }
            SxLabel {
                text: "Skyrix Code"
                font.weight: Theme.fontWeightSemibold
                Layout.fillWidth: true
            }
            SxIconButton {
                iconName: "panel-left"
                tooltip: qsTr("Hide sidebar")
                onClicked: root.collapseRequested()
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceSm
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceXs

            T.Button {
                id: newBtn
                Layout.fillWidth: true
                implicitHeight: Theme.sizeControlMd + 2
                enabled: Workspace.currentProject !== null
                hoverEnabled: true
                leftPadding: Theme.spaceSm + 2
                rightPadding: Theme.spaceXs + 2
                onClicked: Workspace.newSession(Workspace.currentProjectId)
                contentItem: Item {
                    SxIcon {
                        id: plusIcon
                        name: "plus"
                        size: Theme.sizeIconSm
                        color: Theme.textPrimary
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    SxLabel {
                        anchors.left: plusIcon.right
                        anchors.leftMargin: Theme.spaceSm
                        anchors.right: newKeys.left
                        anchors.rightMargin: Theme.spaceSm
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("New session")
                        font.weight: Theme.fontWeightMedium
                    }
                    SxKeycap {
                        id: newKeys
                        sequence: Commands.shortcuts["app.newSession"] || ""
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        opacity: newBtn.hovered ? 1 : 0
                        Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: newBtn.down ? Theme.bgActive : newBtn.hovered ? Theme.bgHover : Theme.bgSurface
                    border.width: 1
                    border.color: Theme.borderStrong
                }
                SxToolTip {
                    visible: newBtn.hovered && Workspace.currentProject !== null
                    text: qsTr("Starts in %1").arg(Workspace.currentProject ? Workspace.currentProject.name : "")
                }
            }
            SxTextField {
                id: searchField
                Layout.fillWidth: true
                iconName: "search"
                placeholderText: qsTr("Search sessions")
                shortcut: Commands.shortcuts["session.search"] || ""
                Keys.onEscapePressed: { text = ""; focus = false }
                onTextChanged: searchTimer.restart()
                Connections {
                    target: Commands
                    function onTriggered(id) { if (id === "session.search") { searchField.forceActiveFocus(); searchField.selectAll() } }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spaceLg
            Layout.leftMargin: Theme.spaceMd + 2
            Layout.rightMargin: Theme.spaceSm
            SxLabel {
                text: qsTr("Projects")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                Layout.fillWidth: true
            }
            SxIconButton {
                iconName: "folder-plus"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Add project folder")
                onClicked: root.addProjectRequested()
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: Theme.spaceXxs
            contentHeight: tree.implicitHeight + Theme.spaceMd
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: tree
                x: Theme.spaceSm
                width: parent.width - 2 * Theme.spaceSm
                spacing: Theme.spaceSm

                // Empty state: sessions always run inside a project folder.
                SidebarRow {
                    visible: Workspace.projects.length === 0
                    width: tree.width
                    iconName: "folder-plus"
                    text: qsTr("Add a project folder")
                    onClicked: root.addProjectRequested()
                }

                // While searching: matching sessions (title or message text), projects expanded.
                SidebarRow {
                    visible: root.query.length > 0 && root.shownProjects.length === 0
                    width: tree.width
                    iconName: "search"
                    text: qsTr("No sessions match")
                    enabled: false
                }

                Repeater {
                    model: root.shownProjects
                    delegate: Column {
                        id: projectBlock
                        required property var modelData
                        required property int index
                        width: tree.width

                        ProjectRow {
                            width: parent.width
                            project: projectBlock.modelData
                            current: Workspace.currentProjectId === projectBlock.modelData.id
                            onClicked: Workspace.setExpanded(projectBlock.modelData.id, !projectBlock.modelData.expanded)
                            onNewSessionClicked: Workspace.newSession(projectBlock.modelData.id)
                            onMenuRequested: (anchor) => projectMenu.popup(anchor, 0, anchor.height + Theme.spaceXxs)
                            // Dev/screenshot hooks.
                            Connections {
                                target: Workspace
                                function onDevOpen(what) {
                                    if (projectBlock.index !== 0) return
                                    if (what === "menu:project") projectMenu.popup(parent, parent.width - 60, parent.height / 2)
                                    else if (what === "dialog:project") confirm.ask("project", projectBlock.modelData.id, projectBlock.modelData.name)
                                }
                            }
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                // At the point clicked (also without a real pointer: touch, pen).
                                onTapped: (point) => projectMenu.popup(parent, point.position.x, point.position.y)
                            }
                            SxMenu {
                                id: projectMenu
                                SxMenuItem {
                                    text: qsTr("New session")
                                    iconName: "plus"
                                    onTriggered: Workspace.newSession(projectBlock.modelData.id)
                                }
                                SxMenuItem {
                                    text: qsTr("Name and color…")
                                    iconName: "palette"
                                    onTriggered: projectLook.edit(projectBlock.modelData.name)
                                }
                                SxMenuSeparator {}
                                // Forgets the project and its sessions; files on disk stay untouched.
                                SxMenuItem {
                                    text: qsTr("Remove from Skyrix")
                                    iconName: "trash"
                                    destructive: true
                                    onTriggered: confirm.ask("project", projectBlock.modelData.id, projectBlock.modelData.name)
                                }
                            }
                        }

                        // Draft row while composing a new session in this project.
                        SessionRow {
                            visible: projectBlock.modelData.expanded && root.query.length === 0
                                     && Workspace.currentProjectId === projectBlock.modelData.id
                                     && Workspace.currentSessionId === ""
                            width: parent.width
                            title: qsTr("New session")
                            time: qsTr("draft")
                            agent: Workspace.model
                            active: true
                            last: projectBlock.modelData.sessions.length === 0
                        }

                        // Latest first, the rest folded away in long projects (never while searching).
                        readonly property bool folded: root.query.length === 0 && !root.showAll[modelData.id]
                                                       && modelData.sessions.length > root.recentLimit + 1
                        readonly property var shownSessions: folded ? modelData.sessions.slice(0, root.recentLimit) : modelData.sessions
                        Repeater {
                            model: projectBlock.modelData.expanded ? projectBlock.shownSessions : []
                            delegate: SessionRow {
                                id: sessionRow
                                required property var modelData
                                required property int index
                                width: projectBlock.width
                                title: modelData.title
                                agent: modelData.agent
                                time: modelData.time
                                running: modelData.running
                                waiting: modelData.waiting === true
                                active: Workspace.currentSessionId === modelData.id
                                last: index === projectBlock.shownSessions.length - 1 && !projectBlock.folded
                                onMenuRequested: (anchor) => sessionMenu.popup(anchor, 0, anchor.height + Theme.spaceXxs)
                                onClicked: Workspace.openSession(modelData.id)
                                onRenamed: (title) => Sessions.renameSession(modelData.id, title)
                                TapHandler {
                                    acceptedButtons: Qt.RightButton
                                    onTapped: (point) => sessionMenu.popup(parent, point.position.x, point.position.y)
                                }
                                SxMenu {
                                    id: sessionMenu
                                    SxMenuItem {
                                        text: qsTr("Rename")
                                        iconName: "pencil"
                                        onTriggered: sessionRow.startRename()
                                    }
                                    SxMenuSeparator {}
                                    SxMenuItem {
                                        text: qsTr("Delete session")
                                        iconName: "trash"
                                        destructive: true
                                        onTriggered: confirm.ask("session", modelData.id, modelData.title)
                                    }
                                }
                            }
                        }
                        // The rest of a long project.
                        T.ItemDelegate {
                            id: moreRow
                            visible: projectBlock.modelData.expanded && projectBlock.folded
                            width: projectBlock.width
                            implicitHeight: Theme.sizeControlMd
                            hoverEnabled: true
                            leftPadding: Theme.spaceXs + 2 + 12 + Theme.spaceXs + 1 + 10 + Theme.spaceSm + Theme.spaceXxs + Theme.spaceSm
                            onClicked: {
                                const all = Object.assign({}, root.showAll)
                                all[projectBlock.modelData.id] = true
                                root.showAll = all
                            }
                            contentItem: SxLabel {
                                text: qsTr("Show %1 more").arg(projectBlock.modelData.sessions.length - root.recentLimit)
                                font.pixelSize: Theme.fontSizeSm
                                color: moreRow.hovered ? Theme.textPrimary : Theme.textMuted
                            }
                            // The thread ends here.
                            Rectangle {
                                x: Theme.spaceXs + 2 + 12 + Theme.spaceXs + 1 + 10
                                width: 1
                                height: parent.height / 2
                                color: Theme.border
                            }
                        }
                    }
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        SidebarRow {
            Layout.fillWidth: true
            Layout.margins: Theme.spaceSm
            iconName: "settings"
            text: qsTr("Settings")
            shortcut: Commands.shortcuts["app.settings"] || ""
            onClicked: root.settingsRequested()
        }
    }

    // A project's own name and tile colour: preset swatches or any hex colour.
    SxDialog {
        id: projectLook
        property string project: ""
        property string color: ""
        function edit(name) {
            project = name
            color = Workspace.projectColor(name)
            nameField.text = Workspace.projectLabel(name)
            hexField.text = color
            open()
            nameField.forceActiveFocus()
        }
        function save() {
            Workspace.setProjectLook(project, nameField.text.length > 0 ? nameField.text : project, color)
            close()
        }
        title: qsTr("Name and color")
        SxLabel { text: qsTr("Name"); secondary: true; font.pixelSize: Theme.fontSizeSm }
        SxTextField {
            id: nameField
            width: parent.width
            placeholderText: projectLook.project
            onAccepted: projectLook.save()
        }
        Item { width: 1; height: Theme.spaceXs }
        SxLabel { text: qsTr("Color"); secondary: true; font.pixelSize: Theme.fontSizeSm }
        Flow {
            width: parent.width
            spacing: Theme.spaceSm
            // "" = the default graphite tile.
            Repeater {
                model: [""].concat(Workspace.projectColors)
                delegate: T.AbstractButton {
                    id: swatch
                    required property string modelData
                    readonly property bool selected: projectLook.color.toLowerCase() === modelData.toLowerCase()
                    width: 28; height: 28
                    hoverEnabled: true
                    Accessible.name: modelData.length > 0 ? modelData : qsTr("Default")
                    onClicked: { projectLook.color = modelData; hexField.text = modelData }
                    background: Rectangle {
                        radius: 8
                        color: swatch.modelData.length > 0 ? swatch.modelData : Theme.bgActive
                        border.width: swatch.selected ? 2 : swatch.modelData.length > 0 ? 0 : 1
                        border.color: swatch.selected ? Theme.focusRing : Theme.borderStrong
                        scale: swatch.hovered ? 1.08 : 1
                        Behavior on scale { NumberAnimation { duration: Theme.motionFast; easing.type: Easing.OutCubic } }
                        SxLabel {
                            anchors.centerIn: parent
                            visible: swatch.modelData.length === 0
                            text: Workspace.monogram(Workspace.projectLabel(projectLook.project))
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Theme.fontWeightSemibold
                            secondary: true
                        }
                    }
                }
            }
        }
        RowLayout {
            width: parent.width
            spacing: Theme.spaceSm
            // Preview of the colour being picked (not saved yet).
            Rectangle {
                width: 28; height: 28; radius: 8
                color: projectLook.color.length > 0 ? projectLook.color : Theme.bgActive
                border.width: projectLook.color.length > 0 ? 0 : 1
                border.color: Theme.border
                Behavior on color { ColorAnimation { duration: Theme.motionNormal } }
                SxLabel {
                    anchors.centerIn: parent
                    text: Workspace.monogram(nameField.text.length > 0 ? nameField.text : projectLook.project)
                    font.pixelSize: Theme.fontSizeXs
                    font.weight: Theme.fontWeightSemibold
                    color: {
                        if (projectLook.color.length === 0) return Theme.textSecondary
                        const c = Qt.color(projectLook.color)
                        return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b > 0.6 ? "#111111" : "#FFFFFF"
                    }
                }
            }
            SxTextField {
                id: hexField
                Layout.fillWidth: true
                placeholderText: qsTr("Own color, e.g. #7C3AED")
                onTextEdited: {
                    const t = text.trim()
                    if (/^#?[0-9a-fA-F]{6}$/.test(t)) projectLook.color = t.startsWith("#") ? t : "#" + t
                    else if (t.length === 0) projectLook.color = ""
                }
                onAccepted: projectLook.save()
            }
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: projectLook.close() },
            SxButton { text: qsTr("Save"); variant: "primary"; onClicked: projectLook.save() }
        ]
    }

    // Deleting history cannot be undone, so it is always confirmed.
    SxDialog {
        id: confirm
        property string kind: ""
        property string targetId: ""
        property string name: ""
        function ask(k, id, n) { kind = k; targetId = id; name = n; open() }
        title: kind === "project" ? qsTr("Remove project?") : qsTr("Delete session?")
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: confirm.kind === "project"
                  ? qsTr("“%1” and the history of all its sessions will be removed from Skyrix. Files on disk are not touched.").arg(confirm.name)
                  : qsTr("“%1” and its history will be deleted. This cannot be undone.").arg(confirm.name)
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: confirm.close() },
            SxButton {
                text: confirm.kind === "project" ? qsTr("Remove") : qsTr("Delete")
                variant: "danger"
                onClicked: {
                    if (confirm.kind === "project") Sessions.removeProject(confirm.targetId)
                    else Sessions.deleteSession(confirm.targetId)
                    confirm.close()
                }
            }
        ]
    }
}
