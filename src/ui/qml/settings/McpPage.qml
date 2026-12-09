import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → MCP servers: the open project's servers (.mcp.json, shared with the
// repository) and the user's own (every project). Add, edit, switch off, remove,
// approve, restart; what each server offers and why one does not run.
Item {
    id: page
    // The server being edited: {scope, oldName, …form} or null (the list).
    property var editing: null
    property string formError: ""
    property string confirmRemove: "" // "scope/name" waiting for a second click

    readonly property var servers: Mcp.servers
    readonly property bool hasProject: Mcp.projectConfigPath.length > 0
    readonly property var groups: [
        { scope: "project", title: qsTr("This project"), hint: qsTr(".mcp.json in the project, shared with everyone who clones it") },
        { scope: "user", title: qsTr("Your servers"), hint: qsTr("In every project, only on this computer") },
        { scope: "plugin", title: qsTr("From plugins"), hint: qsTr("Come and go with their plugin (Settings → Plugins)") }
    ]

    function edit(scope, name) {
        formError = ""
        editing = name.length > 0 ? Object.assign({ oldName: name }, Mcp.entry(scope, name))
                                  : { oldName: "", scope: hasProject ? "project" : "user", name: "", type: "stdio",
                                      command: "", args: "", env: "", url: "", headers: "", disabled: false }
    }
    function stateText(s) {
        return s.state === "ready" ? qsTr("%n tools", "", s.toolCount || 0)
             : s.state === "starting" ? qsTr("Starting…")
             : s.state === "pending" ? qsTr("Needs approval")
             : s.state === "denied" ? qsTr("Blocked")
             : s.state === "disabled" ? qsTr("Off")
             : s.state === "auth" ? qsTr("Sign-in required")
             : s.state === "authorizing" ? qsTr("Waiting for the browser…")
             : s.state === "failed" ? qsTr("Failed") : qsTr("Stopped")
    }

    // --- List --------------------------------------------------------------------
    Flickable {
        contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
        anchors.fill: parent
        visible: page.editing === null
        contentHeight: list.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: SxScrollBar {}

        ColumnLayout {
            id: list
            width: parent.width
            spacing: Theme.spaceLg

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxLabel { Layout.fillWidth: true; text: qsTr("MCP servers"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
                SxButton {
                    objectName: "settings:add"
                    text: qsTr("Add server")
                    iconName: "plus"
                    variant: "primary"
                    onClicked: page.edit("", "")
                }
            }

            Repeater {
                model: Mcp.configErrors
                delegate: SxLabel {
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    color: Theme.danger
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            Repeater {
                model: page.groups
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    readonly property var items: page.servers.filter(s => s.scope === modelData.scope)
                    visible: modelData.scope === "user" || (modelData.scope === "plugin" ? items.length > 0 : page.hasProject)
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        SxLabel { text: group.modelData.title; font.weight: Theme.fontWeightMedium }
                        SxLabel { Layout.fillWidth: true; text: group.modelData.hint; muted: true; font.pixelSize: Theme.fontSizeXs; elide: Text.ElideRight }
                        SxButton {
                            visible: group.modelData.scope !== "plugin"
                            text: qsTr("Open file")
                            iconName: "file-code"
                            variant: "ghost"
                            onClicked: Mcp.openConfig(group.modelData.scope)
                        }
                    }
                    // Nothing yet: one quiet row.
                    Rectangle {
                        visible: group.items.length === 0
                        Layout.fillWidth: true
                        implicitHeight: Theme.sizeControlLg + Theme.spaceSm
                        radius: Theme.radiusLg
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.border
                        SxLabel {
                            anchors.verticalCenter: parent.verticalCenter
                            x: Theme.spaceMd
                            text: qsTr("No servers")
                            muted: true
                        }
                    }
                    Repeater {
                        model: group.items
                        delegate: ServerRow {
                            required property var modelData
                            server: modelData
                            Layout.fillWidth: true
                            objectName: "settings:server:" + modelData.name
                        }
                    }
                }
            }
        }
    }

    // --- Form --------------------------------------------------------------------
    Flickable {
        contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
        anchors.fill: parent
        visible: page.editing !== null
        contentHeight: form.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: SxScrollBar {}

        ColumnLayout {
            id: form
            width: parent.width
            spacing: Theme.spaceMd
            readonly property var e: page.editing || ({})
            readonly property bool local: (e.type || "stdio") === "stdio"

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxIconButton { iconName: "chevron-right"; rotation: 180; size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm; tooltip: qsTr("Back to servers"); onClicked: page.editing = null }
                SxLabel {
                    Layout.fillWidth: true
                    text: form.e.oldName ? form.e.oldName : qsTr("Add an MCP server")
                    font.pixelSize: Theme.fontSizeXl
                    font.weight: Theme.fontWeightSemibold
                    elide: Text.ElideRight
                }
            }

            Field {
                label: qsTr("Name")
                SxTextField {
                    id: nameField
                    Layout.fillWidth: true
                    text: form.e.name || ""
                    placeholderText: qsTr("e.g. github")
                    onTextEdited: page.editing.name = text
                }
            }
            Field {
                label: qsTr("Available in")
                visible: !form.e.oldName // moving between files: remove and add again
                SxSegmented {
                    options: page.hasProject ? [{ id: "project", label: qsTr("This project") }, { id: "user", label: qsTr("All my projects") }]
                                             : [{ id: "user", label: qsTr("All my projects") }]
                    currentId: form.e.scope || "user"
                    onPicked: (id) => page.editing = Object.assign({}, page.editing, { scope: id })
                }
            }
            Field {
                label: qsTr("Connection")
                SxSegmented {
                    options: [{ id: "stdio", label: qsTr("Local command") }, { id: "http", label: qsTr("HTTP") }, { id: "sse", label: qsTr("SSE (older)") }]
                    currentId: form.e.type || "stdio"
                    onPicked: (id) => page.editing = Object.assign({}, page.editing, { type: id })
                }
            }
            Field {
                visible: form.local
                label: qsTr("Command")
                SxTextField {
                    Layout.fillWidth: true
                    text: form.e.command || ""
                    placeholderText: "npx"
                    font.family: Theme.fontMonoResolved
                    onTextEdited: page.editing.command = text
                }
            }
            Field {
                visible: form.local
                label: qsTr("Arguments")
                note: qsTr("One per line")
                Lines {
                    text: form.e.args || ""
                    placeholder: "-y\n@modelcontextprotocol/server-github"
                    onEdited: (t) => page.editing.args = t
                }
            }
            Field {
                visible: form.local
                label: qsTr("Environment")
                note: qsTr("KEY=value per line · ${VAR} reads your environment")
                Lines {
                    text: form.e.env || ""
                    placeholder: "GITHUB_TOKEN=${GITHUB_TOKEN}"
                    onEdited: (t) => page.editing.env = t
                }
            }
            Field {
                visible: !form.local
                label: qsTr("URL")
                SxTextField {
                    Layout.fillWidth: true
                    text: form.e.url || ""
                    placeholderText: "https://example.com/mcp"
                    font.family: Theme.fontMonoResolved
                    onTextEdited: page.editing.url = text
                }
            }
            Field {
                visible: !form.local
                label: qsTr("Headers")
                note: qsTr("Name: value per line")
                Lines {
                    text: form.e.headers || ""
                    placeholder: "Authorization: Bearer ${API_TOKEN}"
                    onEdited: (t) => page.editing.headers = t
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxSwitch {
                    checked: !(form.e.disabled || false)
                    onToggled: page.editing.disabled = !checked
                }
                SxLabel { text: qsTr("Start it"); secondary: true }
            }
            SxLabel {
                visible: page.formError.length > 0
                Layout.fillWidth: true
                text: page.formError
                color: Theme.danger
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.spaceSm
                spacing: Theme.spaceSm
                Item { Layout.fillWidth: true }
                SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: page.editing = null }
                SxButton {
                    text: form.e.oldName ? qsTr("Save") : qsTr("Add server")
                    variant: "primary"
                    onClicked: {
                        const error = Mcp.save(page.editing.scope, page.editing.oldName, page.editing)
                        if (error.length > 0) page.formError = error
                        else page.editing = null
                    }
                }
            }
        }
    }

    // A labelled form row; the control goes inside.
    component Field: ColumnLayout {
        id: field
        property string label
        property string note: ""
        default property alias content: holder.data
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        RowLayout {
            spacing: Theme.spaceSm
            SxLabel { text: field.label; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium; secondary: true }
            SxLabel { visible: text.length > 0; text: field.note; font.pixelSize: Theme.fontSizeXs; muted: true }
        }
        RowLayout { id: holder; Layout.fillWidth: true }
    }

    // A few lines of plain text (arguments, environment, headers).
    component Lines: Rectangle {
        id: lines
        property alias text: area.text
        property string placeholder
        signal edited(string text)
        Layout.fillWidth: true
        implicitHeight: Math.max(area.implicitHeight, 3 * 18 + 2 * Theme.spaceSm) + 2
        radius: Theme.radiusMd
        color: Theme.bgInput
        border.width: 1
        border.color: area.activeFocus ? Theme.focusRing : Theme.borderStrong
        T.TextArea {
            id: area
            anchors.fill: parent
            anchors.margins: 1
            implicitHeight: contentHeight + topPadding + bottomPadding
            padding: Theme.spaceSm
            wrapMode: TextEdit.Wrap
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            font.family: Theme.fontMonoResolved
            font.pixelSize: Theme.fontSizeSm
            onTextChanged: if (activeFocus) lines.edited(text)
            SxLabel {
                x: area.leftPadding
                y: area.topPadding
                visible: area.length === 0 && !area.activeFocus
                text: lines.placeholder
                font: area.font
                muted: true
                elide: Text.ElideNone
            }
        }
    }

    component Tag: Rectangle {
        property alias text: tagLabel.text
        radius: Theme.radiusXs
        color: Theme.bgHover
        implicitWidth: Math.round(tagLabel.implicitWidth) + 2 * Theme.spaceSm
        implicitHeight: 18
        SxLabel { id: tagLabel; x: Theme.spaceSm; y: Math.round((parent.height - height) / 2); font.pixelSize: Theme.fontSizeXs; font.weight: Theme.fontWeightMedium; secondary: true }
    }

    component ServerRow: Rectangle {
        id: row
        property var server
        readonly property string key: server.scope + "/" + server.name
        readonly property bool asking: server.state === "pending" || server.state === "denied"
        readonly property bool on: server.state !== "disabled"
        readonly property bool busy: server.state === "starting" || server.state === "authorizing"
        implicitHeight: rowCol.implicitHeight + 2 * Theme.spaceMd
        radius: Theme.radiusLg
        color: "transparent"
        border.width: 1
        border.color: Theme.border

        ColumnLayout {
            id: rowCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.spaceMd
            anchors.rightMargin: Theme.spaceSm
            spacing: Theme.spaceXs

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                Item {
                    implicitWidth: Theme.sizeIconMd
                    implicitHeight: Theme.sizeIconMd
                    SxSignalDot { anchors.centerIn: parent; visible: row.busy; size: Theme.spaceXs + Theme.spaceXxs }
                    SxIcon {
                        anchors.centerIn: parent
                        visible: !row.busy
                        name: row.server.state === "failed" ? "x" : row.server.state === "auth" ? "key" : "plug"
                        size: Theme.sizeIconMd
                        color: row.server.state === "ready" ? Theme.textPrimary
                             : row.server.state === "failed" ? Theme.danger
                             : row.server.state === "auth" ? Theme.warning : Theme.textMuted
                    }
                }
                SxLabel {
                    text: row.server.name
                    font.weight: Theme.fontWeightMedium
                    color: row.on ? Theme.textPrimary : Theme.textSecondary
                    elide: Text.ElideRight
                    Layout.maximumWidth: row.width * 0.4
                }
                Tag { text: row.server.transport === "stdio" ? qsTr("local") : row.server.transport.toUpperCase() }
                SxLabel {
                    Layout.fillWidth: true
                    text: page.stateText(row.server)
                    color: row.server.state === "failed" ? Theme.danger
                         : row.server.state === "pending" || row.server.state === "auth" ? Theme.warning : Theme.textMuted
                    font.pixelSize: Theme.fontSizeSm
                    elide: Text.ElideRight
                }
                // Approval of a project's own server: what runs is on the line below.
                SxButton { visible: row.asking; text: qsTr("Allow"); variant: "primary"; implicitHeight: Theme.sizeControlSm; onClicked: Mcp.approve(row.server.name) }
                SxButton { visible: row.server.state === "pending"; text: qsTr("Block"); implicitHeight: Theme.sizeControlSm; onClicked: Mcp.deny(row.server.name) }
                // Remote servers with OAuth: sign in in the browser, cancel the wait, sign out.
                SxButton { visible: row.server.state === "auth"; text: qsTr("Sign in"); iconName: "key"; variant: "primary"; implicitHeight: Theme.sizeControlSm; onClicked: Mcp.signIn(row.server.name) }
                SxButton { visible: row.server.state === "authorizing"; text: qsTr("Cancel"); implicitHeight: Theme.sizeControlSm; onClicked: Mcp.cancelSignIn(row.server.name) }
                SxButton { visible: row.server.signedIn === true && row.server.state === "ready"; text: qsTr("Sign out"); variant: "ghost"; implicitHeight: Theme.sizeControlSm; onClicked: Mcp.signOut(row.server.name) }
                SxIconButton {
                    visible: !row.asking && row.on && row.server.state !== "authorizing"
                    iconName: "rotate-ccw"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Restart")
                    onClicked: Mcp.restart(row.server.name)
                }
                SxIconButton {
                    visible: row.server.scope !== "plugin"
                    iconName: "pencil"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Edit")
                    onClicked: page.edit(row.server.scope, row.server.name)
                }
                SxIconButton {
                    visible: page.confirmRemove !== row.key && row.server.scope !== "plugin"
                    iconName: "trash"
                    size: Theme.sizeControlSm
                    iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Remove")
                    onClicked: page.confirmRemove = row.key
                }
                SxButton {
                    visible: page.confirmRemove === row.key
                    text: qsTr("Remove")
                    variant: "danger"
                    implicitHeight: Theme.sizeControlSm
                    onClicked: { page.confirmRemove = ""; const e = Mcp.remove(row.server.scope, row.server.name); if (e.length) Workspace.toastRequested(e, "danger") }
                }
                SxSwitch {
                    visible: row.server.scope !== "plugin"
                    checked: row.on
                    onToggled: { const e = Mcp.setDisabled(row.server.scope, row.server.name, !checked); if (e.length) Workspace.toastRequested(e, "danger") }
                    SxToolTip { visible: parent.hovered; text: parent.checked ? qsTr("Runs for the agent") : qsTr("Off") }
                }
            }
            // What runs (command or URL), the error, or the tools it offers.
            SxLabel {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.sizeIconMd + Theme.spaceSm
                readonly property bool failedAuth: row.server.state === "auth" && row.server.error.length > 0
                text: (row.server.state === "failed" || failedAuth) && row.server.error.length > 0 ? row.server.error
                    : row.server.state === "auth" ? qsTr("The server asks you to sign in. Skyrix opens your browser and keeps the tokens in the system's secure storage.")
                    : row.server.state === "authorizing" ? qsTr("Finish signing in in your browser.")
                    : row.server.state === "ready" && row.server.toolCount > 0 ? row.server.tools.join(" · ")
                    : row.server.summary
                mono: !(row.server.state === "failed" || row.server.state === "ready" || row.server.state === "auth" || row.server.state === "authorizing")
                color: row.server.state === "failed" || failedAuth ? Theme.danger : Theme.textMuted
                font.pixelSize: Theme.fontSizeXs
                elide: Text.ElideRight
                HoverHandler { id: detailHover }
                SxToolTip { visible: detailHover.hovered && parent.truncated; text: parent.text }
            }
        }
    }

    // Dev hooks (--open mcp:add, mcp:edit).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "add") page.edit("", "")
            else if (what === "edit" && page.servers.length > 0) page.edit(page.servers[0].scope, page.servers[0].name)
        }
    }
}
