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
    property int formSerial: 0 // a new form: its name/value rows load again

    readonly property var servers: Mcp.servers
    readonly property bool hasProject: Mcp.projectConfigPath.length > 0
    readonly property int maxWidth: 720
    readonly property var groups: [
        { scope: "project", title: qsTr("This project"), hint: qsTr(".mcp.json in the project, shared with everyone who clones it") },
        { scope: "user", title: qsTr("Your servers"), hint: qsTr("In every project, only on this computer") },
        { scope: "plugin", title: qsTr("From plugins"), hint: qsTr("Come and go with their plugin (Settings → Plugins)") }
    ]
    // Well-known servers: a starting point the form fills in (the user still saves).
    readonly property var templates: [
        { name: "github", label: "GitHub", type: "http", url: "https://api.githubcopilot.com/mcp/",
          headers: "Authorization: Bearer ${GITHUB_TOKEN}", hint: qsTr("Issues, pull requests and code search") },
        { name: "playwright", label: "Playwright", type: "stdio", command: "npx", args: "@playwright/mcp@latest",
          hint: qsTr("Drives a real browser") },
        { name: "context7", label: "Context7", type: "http", url: "https://mcp.context7.com/mcp",
          hint: qsTr("Up-to-date library documentation") },
        { name: "fetch", label: "Fetch", type: "stdio", command: "uvx", args: "mcp-server-fetch",
          hint: qsTr("Reads web pages as Markdown") }
    ]

    function blank() {
        return { oldName: "", scope: hasProject ? "project" : "user", name: "", type: "stdio",
                 command: "", args: "", env: "", url: "", headers: "", disabled: false }
    }
    function edit(scope, name) {
        formError = ""
        editing = name.length > 0 ? Object.assign({ oldName: name }, Mcp.entry(scope, name)) : blank()
        formSerial += 1
    }
    function fromTemplate(t) {
        formError = ""
        editing = Object.assign(blank(), { name: t.name, type: t.type, command: t.command || "", args: t.args || "",
                                           url: t.url || "", headers: t.headers || "" })
        formSerial += 1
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
    function stateColor(s) {
        return s.state === "ready" ? Theme.success
             : s.state === "failed" ? Theme.danger
             : s.state === "pending" || s.state === "auth" || s.state === "authorizing" ? Theme.warning
             : Theme.textMuted
    }

    // --- List --------------------------------------------------------------------
    Flickable {
        anchors.fill: parent
        visible: page.editing === null
        contentHeight: list.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: SxScrollBar {}

        ColumnLayout {
            id: list
            width: Math.min(parent.width - Theme.sizeScrollGutter, page.maxWidth)
            spacing: Theme.spaceXl

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceMd
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs
                    SxLabel { text: qsTr("MCP servers"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
                    SxLabel {
                        Layout.fillWidth: true
                        text: qsTr("Give the agent more tools – GitHub, databases, browsers, documentation – through the Model Context Protocol.")
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                SxButton {
                    objectName: "settings:add"
                    Layout.alignment: Qt.AlignTop
                    text: qsTr("Add server")
                    iconName: "plus"
                    variant: "primary"
                    onClicked: page.edit("", "")
                }
            }

            Repeater {
                model: Mcp.configErrors
                delegate: Banner {
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                }
            }

            // Nothing configured anywhere: the templates are the way in.
            Card {
                visible: page.servers.length === 0
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spaceLg
                    spacing: Theme.spaceMd
                    RowLayout {
                        spacing: Theme.spaceMd
                        Rectangle {
                            implicitWidth: 36; implicitHeight: 36; radius: Theme.radiusLg
                            color: Theme.bgKeycap
                            border.width: 1
                            border.color: Theme.border
                            SxIcon { anchors.centerIn: parent; name: "plug"; size: Theme.sizeIconLg; color: Theme.textSecondary }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            SxLabel { text: qsTr("No servers yet"); font.weight: Theme.fontWeightMedium }
                            SxLabel {
                                Layout.fillWidth: true
                                text: qsTr("Start from a popular one, or add your own.")
                                secondary: true
                                font.pixelSize: Theme.fontSizeSm
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                        }
                    }
                    Templates { Layout.fillWidth: true }
                }
            }

            Repeater {
                model: page.groups
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    readonly property var items: page.servers.filter(s => s.scope === modelData.scope)
                    visible: page.servers.length > 0
                             && (modelData.scope === "user" || (modelData.scope === "plugin" ? items.length > 0 : page.hasProject))
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            SxLabel { text: group.modelData.title; font.weight: Theme.fontWeightSemibold }
                            SxLabel { Layout.fillWidth: true; text: group.modelData.hint; muted: true; font.pixelSize: Theme.fontSizeXs; elide: Text.ElideRight }
                        }
                        SxButton {
                            visible: group.modelData.scope !== "plugin"
                            Layout.alignment: Qt.AlignBottom
                            text: qsTr("Open file")
                            iconName: "file-code"
                            variant: "ghost"
                            onClicked: Mcp.openConfig(group.modelData.scope)
                        }
                    }
                    Card {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            SxLabel {
                                visible: group.items.length === 0
                                Layout.fillWidth: true
                                Layout.margins: Theme.spaceLg
                                text: group.modelData.scope === "project" ? qsTr("No servers in this project yet.") : qsTr("No servers yet.")
                                muted: true
                                font.pixelSize: Theme.fontSizeSm
                            }
                            Repeater {
                                model: group.items
                                delegate: ServerRow {
                                    required property var modelData
                                    required property int index
                                    server: modelData
                                    first: index === 0
                                    Layout.fillWidth: true
                                    objectName: "settings:server:" + modelData.name
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // --- Form --------------------------------------------------------------------
    Flickable {
        id: formFlick
        anchors.fill: parent
        visible: page.editing !== null
        contentHeight: form.implicitHeight + Theme.spaceLg
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: SxScrollBar {}

        ColumnLayout {
            id: form
            width: Math.min(parent.width - Theme.sizeScrollGutter, page.maxWidth)
            spacing: Theme.spaceLg
            readonly property var e: page.editing || ({})
            readonly property string type: e.type || "stdio"
            readonly property bool local: type === "stdio"
            readonly property bool adding: !e.oldName

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxIconButton {
                    Layout.alignment: Qt.AlignTop
                    iconName: "chevron-left"
                    size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Back to servers")
                    onClicked: page.editing = null
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXs
                    SxLabel {
                        Layout.fillWidth: true
                        text: form.adding ? qsTr("Add an MCP server") : qsTr("Edit %1").arg(form.e.oldName)
                        font.pixelSize: Theme.fontSizeXl
                        font.weight: Theme.fontWeightSemibold
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: qsTr("A server gives the agent new tools. Most start with a command such as npx or uvx; hosted ones need only a URL.")
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
            }

            // New server: the popular ones fill the form in.
            ColumnLayout {
                visible: form.adding
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SectionLabel { text: qsTr("Start from a template") }
                Templates { Layout.fillWidth: true }
            }

            // --- Server: name and where it is available.
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spaceLg
                    spacing: Theme.spaceLg
                    Field {
                        label: qsTr("Name")
                        note: qsTr("Short and lowercase; the agent sees it in the tools' names")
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
                        visible: form.adding // moving between files: remove and add again
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spaceSm
                            ChoiceTile {
                                visible: page.hasProject
                                iconName: "folder"
                                title: qsTr("This project")
                                text: qsTr("In .mcp.json, shared with the repository")
                                selected: form.e.scope === "project"
                                onClicked: page.editing = Object.assign({}, page.editing, { scope: "project" })
                            }
                            ChoiceTile {
                                iconName: "layers"
                                title: qsTr("All my projects")
                                text: qsTr("Only on this computer")
                                selected: form.e.scope !== "project"
                                onClicked: page.editing = Object.assign({}, page.editing, { scope: "user" })
                            }
                        }
                    }
                }
            }

            // --- Connection: how Skyrix reaches it.
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spaceLg
                    spacing: Theme.spaceLg
                    Field {
                        label: qsTr("Connection")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spaceSm
                            ChoiceTile {
                                iconName: "terminal"
                                title: qsTr("Local command")
                                text: qsTr("Runs a program on this computer")
                                selected: form.type === "stdio"
                                onClicked: page.editing = Object.assign({}, page.editing, { type: "stdio" })
                            }
                            ChoiceTile {
                                iconName: "globe"
                                title: qsTr("Remote (HTTP)")
                                text: qsTr("A hosted server's URL")
                                selected: form.type === "http"
                                onClicked: page.editing = Object.assign({}, page.editing, { type: "http" })
                            }
                            ChoiceTile {
                                iconName: "zap"
                                title: qsTr("SSE")
                                text: qsTr("Older remote servers")
                                selected: form.type === "sse"
                                onClicked: page.editing = Object.assign({}, page.editing, { type: "sse" })
                            }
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
                            placeholder: "-y\n@modelcontextprotocol/server-everything"
                            onEdited: (t) => page.editing.args = t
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
                }
            }

            // --- Environment (local) or headers (remote): name and value per row.
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spaceLg
                    spacing: Theme.spaceMd
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        SxLabel { text: form.local ? qsTr("Environment variables") : qsTr("Headers"); font.weight: Theme.fontWeightMedium }
                        SxLabel {
                            Layout.fillWidth: true
                            text: form.local ? qsTr("Passed to the command. ${VAR} reads a variable of your own environment, so secrets stay out of the file.")
                                             : qsTr("Sent with every request, e.g. Authorization. ${VAR} reads a variable of your own environment.")
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }
                    }
                    Pairs {
                        visible: form.local
                        Layout.fillWidth: true
                        source: form.e.env || ""
                        separator: "="
                        keyPlaceholder: "GITHUB_TOKEN"
                        valuePlaceholder: "${GITHUB_TOKEN}"
                        addText: qsTr("Add variable")
                        onEdited: (t) => page.editing.env = t
                    }
                    Pairs {
                        visible: !form.local
                        Layout.fillWidth: true
                        source: form.e.headers || ""
                        separator: ": "
                        keyPlaceholder: "Authorization"
                        valuePlaceholder: "Bearer ${API_TOKEN}"
                        addText: qsTr("Add header")
                        onEdited: (t) => page.editing.headers = t
                    }
                }
            }

            Banner {
                visible: page.formError.length > 0
                Layout.fillWidth: true
                text: page.formError
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxSwitch {
                    id: startSwitch
                    checked: !(form.e.disabled || false)
                    onToggled: page.editing.disabled = !checked
                }
                SxLabel {
                    Layout.fillWidth: true
                    text: qsTr("Start it right away")
                    secondary: true
                    elide: Text.ElideRight
                    TapHandler { onTapped: { startSwitch.toggle(); startSwitch.toggled() } }
                }
                SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: page.editing = null }
                SxButton {
                    text: form.adding ? qsTr("Add server") : qsTr("Save")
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

    // --- Parts -----------------------------------------------------------------------

    // A surface for a group of settings.
    component Card: Rectangle {
        default property alias content: cardCol.data
        implicitHeight: cardCol.implicitHeight
        radius: Theme.radiusLg
        color: Theme.bgSurface
        border.width: 1
        border.color: Theme.border
        ColumnLayout {
            id: cardCol
            width: parent.width
            spacing: 0
        }
    }

    component SectionLabel: SxLabel {
        font.pixelSize: Theme.fontSizeSm
        font.weight: Theme.fontWeightMedium
        secondary: true
    }

    // An error that needs reading: tinted, with its icon.
    component Banner: Rectangle {
        id: banner
        property string text
        implicitHeight: bannerRow.implicitHeight + 2 * Theme.spaceSm
        radius: Theme.radiusMd
        color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.10)
        border.width: 1
        border.color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.35)
        RowLayout {
            id: bannerRow
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.margins: Theme.spaceMd
            spacing: Theme.spaceSm
            SxIcon { Layout.alignment: Qt.AlignTop; name: "alert"; size: Theme.sizeIconSm; color: Theme.danger }
            SxLabel {
                Layout.fillWidth: true
                text: banner.text
                textFormat: Text.PlainText
                color: Theme.danger
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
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
        spacing: Theme.spaceSm
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxLabel { text: field.label; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium }
            SxLabel { Layout.fillWidth: true; visible: text.length > 0; text: field.note; font.pixelSize: Theme.fontSizeXs; muted: true; elide: Text.ElideRight }
        }
        RowLayout { id: holder; Layout.fillWidth: true }
    }

    // One of a few options, with an icon and a line on what it means.
    component ChoiceTile: T.AbstractButton {
        id: tile
        property string iconName
        property string title
        property bool selected: false
        Layout.fillWidth: true
        Layout.preferredWidth: 1 // tiles of a row share it evenly
        implicitHeight: tileCol.implicitHeight + 2 * Theme.spaceMd
        hoverEnabled: true
        Accessible.name: title
        Accessible.role: Accessible.RadioButton
        Accessible.checked: selected
        contentItem: Item {}
        background: Rectangle {
            radius: Theme.radiusMd
            color: tile.selected ? Theme.bgActive : tile.hovered ? Theme.bgHover : "transparent"
            border.width: tile.selected || tile.visualFocus ? 1.5 : 1
            border.color: tile.visualFocus ? Theme.focusRing : tile.selected ? Theme.textSecondary : Theme.border
            Behavior on color { ColorAnimation { duration: Theme.motionFast } }
        }
        ColumnLayout {
            id: tileCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spaceMd
            spacing: Theme.spaceXs
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxIcon { name: tile.iconName; size: Theme.sizeIconMd; color: tile.selected ? Theme.textPrimary : Theme.textSecondary }
                SxLabel {
                    Layout.fillWidth: true
                    text: tile.title
                    font.weight: Theme.fontWeightMedium
                    color: Theme.textPrimary
                    elide: Text.ElideRight
                }
                // The radio mark: a ring, filled when chosen.
                Rectangle {
                    implicitWidth: 14; implicitHeight: 14; radius: 7
                    color: "transparent"
                    border.width: tile.selected ? 4 : 1.5
                    border.color: tile.selected ? Theme.textPrimary : Theme.borderStrong
                    Behavior on border.width { NumberAnimation { duration: Theme.motionFast } }
                }
            }
            SxLabel {
                Layout.fillWidth: true
                text: tile.text
                muted: true
                font.pixelSize: Theme.fontSizeXs
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                maximumLineCount: 2
            }
        }
    }

    // The well-known servers as chips; one fills the form in.
    component Templates: Flow {
        spacing: Theme.spaceSm
        Repeater {
            model: page.templates
            delegate: T.AbstractButton {
                id: chip
                required property var modelData
                hoverEnabled: true
                implicitHeight: Theme.sizeControlMd
                implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceMd
                onClicked: page.fromTemplate(modelData)
                Accessible.name: modelData.label
                contentItem: Item {}
                background: Rectangle {
                    radius: Theme.radiusMd
                    color: chip.hovered ? Theme.bgHover : Theme.bgApp
                    border.width: 1
                    border.color: chip.hovered ? Theme.borderStrong : Theme.border
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
                Row {
                    id: chipRow
                    anchors.centerIn: parent
                    spacing: Theme.spaceSm
                    SxIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: chip.modelData.type === "stdio" ? "terminal" : "globe"
                        size: Theme.sizeIconSm
                        color: Theme.textMuted
                    }
                    SxLabel { anchors.verticalCenter: parent.verticalCenter; text: chip.modelData.label; font.weight: Theme.fontWeightMedium }
                }
                SxToolTip { visible: chip.hovered; text: chip.modelData.hint }
            }
        }
    }

    // A few lines of plain text (the command's arguments).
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

    // Name/value rows (environment variables, headers), stored as "NAME<sep>value" lines.
    component Pairs: ColumnLayout {
        id: pairs
        property string source
        property string separator: "="
        property string keyPlaceholder
        property string valuePlaceholder
        property string addText
        signal edited(string text)
        spacing: Theme.spaceSm

        ListModel { id: rows }
        // A new form (another server, a template): its lines become rows. Edits here go out
        // as text and do not come back (the form's object is changed in place).
        readonly property int serial: page.formSerial
        onSerialChanged: load()
        Component.onCompleted: load()
        function load() {
            rows.clear()
            const sep = separator.trim()
            for (const line of source.split("\n")) {
                if (line.trim().length === 0) continue
                const i = line.indexOf(sep)
                rows.append(i < 0 ? { k: line.trim(), v: "" }
                                  : { k: line.slice(0, i).trim(), v: line.slice(i + sep.length).trim() })
            }
        }
        function save() {
            let out = []
            for (let i = 0; i < rows.count; ++i) {
                const r = rows.get(i)
                if (r.k.trim().length > 0) out.push(r.k.trim() + separator + r.v)
            }
            edited(out.join("\n"))
        }

        Repeater {
            model: rows
            delegate: RowLayout {
                id: pairRow
                required property int index
                required property string k
                required property string v
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxTextField {
                    id: keyField
                    Layout.preferredWidth: 2
                    Layout.fillWidth: true
                    text: pairRow.k
                    placeholderText: pairs.keyPlaceholder
                    font.family: Theme.fontMonoResolved
                    onTextEdited: { rows.setProperty(pairRow.index, "k", text); pairs.save() }
                }
                SxTextField {
                    Layout.preferredWidth: 3
                    Layout.fillWidth: true
                    text: pairRow.v
                    placeholderText: pairs.valuePlaceholder
                    font.family: Theme.fontMonoResolved
                    onTextEdited: { rows.setProperty(pairRow.index, "v", text); pairs.save() }
                }
                SxIconButton {
                    iconName: "x"
                    size: Theme.sizeControlSm; iconSize: Theme.sizeIconSm
                    tooltip: qsTr("Remove")
                    onClicked: { rows.remove(pairRow.index); pairs.save() }
                }
                Component.onCompleted: if (pairRow.k.length === 0 && pairRow.index === rows.count - 1) keyField.forceActiveFocus()
            }
        }
        SxButton {
            text: pairs.addText
            iconName: "plus"
            variant: "ghost"
            onClicked: rows.append({ k: "", v: "" })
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

    // One server in its group's card: state, name, what it offers; actions on the right
    // (the quiet ones appear on hover, approval and sign-in always).
    component ServerRow: Item {
        id: row
        property var server
        property bool first: false
        readonly property string key: server.scope + "/" + server.name
        readonly property bool asking: server.state === "pending" || server.state === "denied"
        readonly property bool on: server.state !== "disabled"
        readonly property bool busy: server.state === "starting" || server.state === "authorizing"
        readonly property bool showTools: hover.hovered || page.confirmRemove === key
        implicitHeight: rowCol.implicitHeight + 2 * Theme.spaceMd
        HoverHandler { id: hover }

        Rectangle { visible: !row.first; width: parent.width; height: 1; color: Theme.border }

        ColumnLayout {
            id: rowCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.spaceLg
            anchors.rightMargin: Theme.spaceMd
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: Theme.sizeControlSm
                spacing: Theme.spaceSm
                // State: a dot in its colour (moving while it starts).
                Item {
                    implicitWidth: 10
                    implicitHeight: 10
                    SxSignalDot { anchors.centerIn: parent; visible: row.busy; size: 8 }
                    Rectangle {
                        anchors.centerIn: parent
                        visible: !row.busy
                        width: 8; height: 8; radius: 4
                        color: page.stateColor(row.server)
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
                SxButton { visible: row.showTools && row.server.signedIn === true && row.server.state === "ready"; text: qsTr("Sign out"); variant: "ghost"; implicitHeight: Theme.sizeControlSm; onClicked: Mcp.signOut(row.server.name) }
                // Quiet actions: their room is kept, so the row does not shift on hover.
                Row {
                    spacing: 2
                    opacity: row.showTools ? 1 : 0
                    enabled: row.showTools
                    Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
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
                Layout.leftMargin: 10 + Theme.spaceSm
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

    // Dev hooks (--open mcp:add, mcp:edit, mcp:template).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "add") page.edit("", "")
            else if (what === "template") page.fromTemplate(page.templates[0])
            else if (what === "edit" && page.servers.length > 0) page.edit(page.servers[0].scope, page.servers[0].name)
        }
    }
}
