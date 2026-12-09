import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Plugins: plugins in Claude Code's format, installed from git (a repository, a
// folder of one, or a marketplace to pick from). A plugin brings skills, commands, agents,
// hooks and MCP servers; switching it off takes all of them away.
Item {
    id: page
    property string confirmRemove: ""

    Component.onCompleted: Plugins.refresh()

    // "3 skills · 2 commands · 1 agent · hooks · 1 MCP server"
    function contents(p) {
        const parts = []
        if ((p.skills || []).length) parts.push(qsTr("%n skill(s)", "", p.skills.length))
        if ((p.commands || []).length) parts.push(qsTr("%n command(s)", "", p.commands.length))
        if ((p.agents || []).length) parts.push(qsTr("%n agent(s)", "", p.agents.length))
        if ((p.hooks || []).length) parts.push(qsTr("hooks"))
        if ((p.mcpServers || []).length) parts.push(qsTr("%n MCP server(s)", "", p.mcpServers.length))
        return parts.length ? parts.join("  ·  ") : qsTr("Nothing the agent can use")
    }
    function runsCommands(p) { return (p.hooks || []).length > 0 || (p.mcpServers || []).length > 0 }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spaceLg

        RowLayout {
            Layout.fillWidth: true
            SxLabel { Layout.fillWidth: true; text: qsTr("Plugins"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxButton { text: qsTr("Open folder"); iconName: "folder"; variant: "ghost"; onClicked: Plugins.reveal("") }
        }

        // Install from git.
        RowLayout {
            objectName: "settings:install"
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxTextField {
                id: link
                Layout.fillWidth: true
                iconName: "git-branch"
                placeholderText: qsTr("Paste a git URL or owner/repo of a plugin or marketplace")
                onAccepted: Plugins.previewLink(text)
                Keys.onEscapePressed: { text = ""; Plugins.clearPreview() }
            }
            SxButton {
                text: qsTr("Preview")
                enabled: link.text.trim().length > 0 && Plugins.previewState !== "loading"
                onClicked: Plugins.previewLink(link.text)
            }
        }

        // What the link holds, before anything is installed.
        Rectangle {
            Layout.fillWidth: true
            visible: Plugins.previewState.length > 0
            implicitHeight: previewCol.implicitHeight + 2 * Theme.spaceMd
            radius: Theme.radiusLg
            color: Theme.bgSurface
            border.width: 1
            border.color: Plugins.previewState === "error" ? Theme.danger : Theme.border

            ColumnLayout {
                id: previewCol
                anchors.fill: parent
                anchors.margins: Theme.spaceMd
                spacing: Theme.spaceSm

                RowLayout {
                    visible: Plugins.previewState === "loading"
                    spacing: Theme.spaceSm
                    SxSignalDot { running: parent.visible }
                    SxLabel { text: qsTr("Cloning the repository…"); secondary: true }
                }
                RowLayout {
                    visible: Plugins.previewState === "error"
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    SxLabel {
                        Layout.fillWidth: true
                        text: Plugins.preview.error || ""
                        color: Theme.danger
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxButton { text: qsTr("Close"); variant: "ghost"; onClicked: Plugins.clearPreview() }
                }

                // A marketplace: its plugins.
                RowLayout {
                    visible: Plugins.previewState === "choose"
                    Layout.fillWidth: true
                    SxLabel { Layout.fillWidth: true; text: qsTr("A marketplace: pick a plugin"); font.weight: Theme.fontWeightMedium }
                    SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: Plugins.clearPreview() }
                }
                ListView {
                    id: choiceList
                    visible: Plugins.previewState === "choose"
                    Layout.fillWidth: true
                    readonly property int rowH: Theme.sizeControlMd + Theme.spaceLg
                    Layout.preferredHeight: Math.min(count, 5.5) * rowH
                    model: visible ? Plugins.preview.choices : []
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentHeight > height
                    T.ScrollBar.vertical: SxScrollBar {}
                    delegate: Rectangle {
                        id: choice
                        required property var modelData
                        readonly property bool supported: modelData.unsupported.length === 0
                        width: choiceList.width - (choiceList.contentHeight > choiceList.height ? Theme.sizeScrollGutter : 0)
                        height: choiceList.rowH
                        radius: Theme.radiusMd
                        color: choiceHover.hovered && supported ? Theme.bgHover : "transparent"
                        HoverHandler { id: choiceHover; cursorShape: choice.supported ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        TapHandler { enabled: choice.supported; onTapped: Plugins.choose(choice.modelData.name) }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spaceSm
                            anchors.rightMargin: Theme.spaceSm
                            spacing: Theme.spaceSm
                            SxIcon { name: "layers"; size: Theme.sizeIconMd; color: choice.supported ? Theme.textSecondary : Theme.textMuted }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                SxLabel { text: choice.modelData.name; font.weight: Theme.fontWeightMedium; color: choice.supported ? Theme.textPrimary : Theme.textMuted }
                                SxLabel {
                                    Layout.fillWidth: true
                                    text: choice.supported ? choice.modelData.description
                                                           : qsTr("From a %1 source, which Skyrix cannot install yet").arg(choice.modelData.unsupported)
                                    muted: true
                                    font.pixelSize: Theme.fontSizeXs
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }

                // One plugin, ready to install.
                ColumnLayout {
                    visible: Plugins.previewState === "ready"
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        SxIcon { name: "layers"; size: Theme.sizeIconMd; color: Theme.textSecondary }
                        SxLabel { text: Plugins.preview.displayName || ""; font.weight: Theme.fontWeightSemibold }
                        Tag { visible: (Plugins.preview.version || "").length > 0; text: Plugins.preview.version || "" }
                        SxLabel { Layout.fillWidth: true; visible: (Plugins.preview.author || "").length > 0; text: qsTr("by %1").arg(Plugins.preview.author || ""); muted: true; font.pixelSize: Theme.fontSizeSm; elide: Text.ElideRight }
                        Item { Layout.fillWidth: (Plugins.preview.author || "").length === 0 }
                        SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: Plugins.clearPreview() }
                        SxButton { text: Plugins.preview.update ? qsTr("Update") : qsTr("Install"); variant: "primary"; onClicked: Plugins.install() }
                    }
                    SxLabel {
                        visible: (Plugins.preview.description || "").length > 0
                        Layout.fillWidth: true
                        text: Plugins.preview.description || ""
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel { Layout.fillWidth: true; text: page.contents(Plugins.preview); font.pixelSize: Theme.fontSizeSm; elide: Text.ElideRight }
                    // Every part by name, so nothing arrives unseen.
                    SxLabel {
                        Layout.fillWidth: true
                        text: [].concat(Plugins.preview.skills || [], Plugins.preview.commands || [],
                                        (Plugins.preview.agents || []).map(a => Plugins.preview.name + ":" + a),
                                        (Plugins.preview.mcpServers || []).map(s => "mcp " + s)).join("  ·  ")
                        visible: text.length > 0
                        mono: true
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        maximumLineCount: 4
                    }
                    RowLayout {
                        visible: page.runsCommands(Plugins.preview)
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        SxIcon { name: "alert"; size: Theme.sizeIconSm; color: Theme.warning; Layout.alignment: Qt.AlignTop; Layout.topMargin: 2 }
                        SxLabel {
                            Layout.fillWidth: true
                            text: qsTr("Its hooks and MCP servers run programs on your computer without asking. Install plugins you trust.")
                            color: Theme.warning
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }
                    }
                    SxLabel {
                        visible: (Plugins.preview.warnings || []).length > 0
                        Layout.fillWidth: true
                        text: (Plugins.preview.warnings || []).join("\n")
                        color: Theme.warning
                        font.pixelSize: Theme.fontSizeXs
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel { Layout.fillWidth: true; text: Plugins.preview.source || ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeXs; elide: Text.ElideMiddle }
                }
            }
        }

        // Installed plugins.
        Flickable {
            contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: listCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            T.ScrollBar.vertical: SxScrollBar {}
            Column {
                id: listCol
                width: parent.width
                spacing: Theme.spaceXs
                SxLabel { visible: Plugins.plugins.length > 0; text: qsTr("Installed"); muted: true; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium; bottomPadding: 2 }
                // Nothing yet: what a plugin is and where to get one.
                Rectangle {
                    visible: Plugins.plugins.length === 0
                    width: listCol.width
                    implicitHeight: emptyCol.implicitHeight + 2 * Theme.spaceLg
                    radius: Theme.radiusLg
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.border
                    Column {
                        id: emptyCol
                        x: Theme.spaceLg
                        y: Theme.spaceLg
                        width: parent.width - 2 * Theme.spaceLg
                        spacing: Theme.spaceXs
                        SxLabel { text: qsTr("No plugins yet"); font.weight: Theme.fontWeightMedium }
                        SxLabel {
                            width: parent.width
                            text: qsTr("A plugin bundles skills, slash commands, agents, hooks and MCP servers. Skyrix reads Claude Code's plugin format: paste the git URL of a plugin or a marketplace above.")
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                        }
                    }
                }
                Repeater {
                    model: Plugins.plugins
                    delegate: PluginRow { required property var modelData; plugin: modelData; width: listCol.width; objectName: "settings:plugin:" + modelData.name }
                }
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

    component PluginRow: Rectangle {
        id: row
        property var plugin
        readonly property bool broken: plugin.error.length > 0
        readonly property bool updating: Plugins.updating === plugin.name
        implicitHeight: rowCol.implicitHeight + 2 * Theme.spaceMd
        radius: Theme.radiusLg
        color: "transparent"
        border.width: 1
        border.color: Theme.border

        RowLayout {
            id: rowCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.spaceMd
            anchors.rightMargin: Theme.spaceSm
            spacing: Theme.spaceMd
            Item {
                implicitWidth: Theme.sizeIconMd
                implicitHeight: Theme.sizeIconMd
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 1
                SxSignalDot { anchors.centerIn: parent; visible: row.updating; running: visible; size: Theme.spaceXs + Theme.spaceXxs }
                SxIcon {
                    anchors.centerIn: parent
                    visible: !row.updating
                    name: "layers"
                    size: Theme.sizeIconMd
                    color: row.broken ? Theme.danger : row.plugin.enabled ? Theme.textSecondary : Theme.textMuted
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                RowLayout {
                    spacing: Theme.spaceSm
                    SxLabel { text: row.plugin.displayName; font.weight: Theme.fontWeightMedium; color: row.plugin.enabled ? Theme.textPrimary : Theme.textSecondary }
                    Tag { visible: row.plugin.version.length > 0; text: row.plugin.version }
                    SxLabel { visible: row.updating; text: qsTr("Updating…"); muted: true; font.pixelSize: Theme.fontSizeSm }
                }
                SxLabel {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: row.broken ? row.plugin.error : row.plugin.description
                    color: row.broken ? Theme.danger : Theme.textMuted
                    font.pixelSize: Theme.fontSizeSm
                    elide: Text.ElideRight
                }
                SxLabel {
                    Layout.fillWidth: true
                    visible: !row.broken
                    text: page.contents(row.plugin) + (row.plugin.warnings.length ? "  ·  " + qsTr("%n problem(s)", "", row.plugin.warnings.length) : "")
                    color: row.plugin.warnings.length ? Theme.warning : Theme.textMuted
                    font.pixelSize: Theme.fontSizeXs
                    elide: Text.ElideRight
                    HoverHandler { id: partsHover }
                    SxToolTip {
                        visible: partsHover.hovered
                        text: [].concat(row.plugin.skills, row.plugin.commands,
                                        row.plugin.agents.map(a => row.plugin.name + ":" + a),
                                        row.plugin.mcpServers.map(s => "mcp " + s), row.plugin.warnings).join("\n")
                    }
                }
            }
            SxIconButton {
                visible: row.plugin.source.length > 0
                enabled: Plugins.updating.length === 0
                iconName: "rotate-ccw"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Update from %1").arg(row.plugin.source)
                onClicked: Plugins.update(row.plugin.name)
            }
            SxIconButton {
                iconName: "folder"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Show in folder")
                onClicked: Plugins.reveal(row.plugin.name)
            }
            SxIconButton {
                visible: page.confirmRemove !== row.plugin.name
                iconName: "trash"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Remove")
                onClicked: page.confirmRemove = row.plugin.name
            }
            SxButton {
                visible: page.confirmRemove === row.plugin.name
                text: qsTr("Remove")
                variant: "danger"
                implicitHeight: Theme.sizeControlSm
                onClicked: { page.confirmRemove = ""; Plugins.remove(row.plugin.name) }
            }
            SxSwitch {
                checked: row.plugin.enabled
                enabled: !row.broken
                onToggled: Plugins.setEnabled(row.plugin.name, checked)
                SxToolTip { visible: parent.hovered; text: parent.checked ? qsTr("Its skills, commands, agents, hooks and servers are on") : qsTr("Off") }
            }
        }
    }

    Connections { target: Plugins; function onInstalled(name) { link.text = ""; Workspace.toastRequested(qsTr("“%1” is installed").arg(name), "success") } }
    Connections { target: Plugins; function onFailed(message) { Workspace.toastRequested(message, "danger") } }
}
