import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Skills: what the agent can load for the open project, installing from a
// skills.sh, GitHub or well-known site link (with a preview first), switching skills on and off, and
// browsing a skill's files.
Item {
    id: page
    property var opened: null // a skill shown with its files
    property string openedFile: "SKILL.md"
    // A short license name as is (MIT, Apache-2.0); a sentence ("Complete terms in
    // LICENSE.txt") means the terms ship as a file.
    function licenseLabel(l) {
        const t = l.trim()
        if (t.length === 0) return ""
        return t.length <= 24 && !/license\.|\bterms\b/i.test(t) ? t : qsTr("License file")
    }

    Component.onCompleted: Skills.refresh()

    readonly property var groups: [
        { scope: "project", title: qsTr("Project") },
        { scope: "user", title: qsTr("Installed") },
        { scope: "plugin", title: qsTr("From plugins") },
        { scope: "builtin", title: qsTr("Built-in") }
    ]

    // --- List --------------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spaceLg
        visible: page.opened === null

        RowLayout {
            Layout.fillWidth: true
            SxLabel { Layout.fillWidth: true; text: qsTr("Skills"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxButton { objectName: "settings:folder"; text: qsTr("Open folder"); iconName: "folder"; variant: "ghost"; onClicked: Skills.reveal(Skills.userDir) }
        }

        // Install from a link.
        RowLayout {
            objectName: "settings:install"
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxTextField {
                id: link
                Layout.fillWidth: true
                iconName: "plug"
                placeholderText: qsTr("Paste a link from skills.sh, GitHub or a site with skills")
                onAccepted: Skills.previewLink(text)
                Keys.onEscapePressed: { text = ""; Skills.clearPreview() }
            }
            SxButton {
                text: qsTr("Preview")
                enabled: link.text.trim().length > 0 && Skills.previewState !== "loading"
                onClicked: Skills.previewLink(link.text)
            }
        }

        // Preview of what the link points to.
        Rectangle {
            Layout.fillWidth: true
            visible: Skills.previewState.length > 0
            implicitHeight: previewCol.implicitHeight + 2 * Theme.spaceMd
            radius: Theme.radiusLg
            color: Theme.bgSurface
            border.width: 1
            border.color: Skills.previewState === "error" ? Theme.danger : Theme.border

            ColumnLayout {
                id: previewCol
                anchors.fill: parent
                anchors.margins: Theme.spaceMd
                spacing: Theme.spaceSm

                RowLayout {
                    visible: Skills.previewState === "loading"
                    spacing: Theme.spaceSm
                    SxSignalDot { running: parent.visible }
                    SxLabel { text: qsTr("Fetching the skill…"); secondary: true }
                }
                SxLabel {
                    visible: Skills.previewState === "error"
                    Layout.fillWidth: true
                    text: Skills.preview.error || ""
                    color: Theme.danger
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
                // Several skills in the repository.
                SxLabel { visible: Skills.previewState === "choose"; text: Skills.preview.site ? qsTr("This site has several skills") : qsTr("This repository has several skills"); font.weight: Theme.fontWeightMedium }
                // At most six rows; the rest scrolls. Each shows the folder it comes from.
                ListView {
                    id: choiceList
                    visible: Skills.previewState === "choose"
                    Layout.fillWidth: true
                    readonly property int rowH: Theme.sizeControlMd + 2
                    Layout.preferredHeight: Math.min(count, 6.5) * rowH
                    model: visible ? Skills.preview.choices : []
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentHeight > height
                    T.ScrollBar.vertical: SxScrollBar {}
                    delegate: SidebarRow {
                        required property var modelData
                        width: choiceList.width - (choiceList.contentHeight > choiceList.height ? Theme.sizeScrollGutter : 0)
                        height: choiceList.rowH
                        iconName: "sparkle"
                        text: modelData.name
                        onClicked: Skills.choose(modelData.path)
                        SxLabel {
                            anchors.right: parent.right
                            anchors.rightMargin: Theme.spaceMd
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width / 2)
                            visible: !Skills.preview.site // a site's skills have no folder to show
                            text: modelData.path.length > 0 ? modelData.path : "/"
                            mono: true
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                            elide: Text.ElideLeft
                        }
                    }
                }
                // Ready to install.
                ColumnLayout {
                    visible: Skills.previewState === "ready" || Skills.previewState === "installing"
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spaceSm
                        SxIcon { name: "sparkle"; size: Theme.sizeIconMd; color: Theme.textSecondary }
                        SxLabel { text: Skills.preview.name || ""; font.weight: Theme.fontWeightSemibold }
                        Tag { visible: text.length > 0; text: page.licenseLabel(Skills.preview.license || "") }
                        Item { Layout.fillWidth: true }
                        SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: { Skills.clearPreview(); link.text = "" } }
                        SxButton {
                            readonly property bool busy: Skills.previewState === "installing"
                            text: busy && Skills.progress.writing ? qsTr("Saving…")
                                 : busy ? qsTr("Installing %1 / %2").arg(Skills.progress.done || 0).arg(Skills.progress.total || 0)
                                 : Skills.preview.update ? qsTr("Update") : qsTr("Install")
                            variant: "primary"
                            enabled: !busy
                            font.features: { "tnum": 1 }
                            onClicked: Skills.install()
                        }
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: Skills.preview.description || ""
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: (Skills.preview.source || "") + "  ·  " + qsTr("%n file(s)", "", (Skills.preview.files || []).length)
                              + (Skills.preview.sizeKnown === false ? "" : "  ·  " + page.sizeText(Skills.preview.size || 0))
                        muted: true
                        mono: true
                        font.pixelSize: Theme.fontSizeXs
                    }
                    // The instructions the agent would follow, in full, before anything is installed.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(220, mdText.implicitHeight + 2 * Theme.spaceSm)
                        radius: Theme.radiusSm
                        color: Theme.codeBg
                        border.width: 1
                        border.color: Theme.border
                        Flickable {
                            anchors.fill: parent
                            anchors.margins: Theme.spaceSm
                            contentHeight: mdText.implicitHeight
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            SxLabel {
                                id: mdText
                                width: parent.width
                                text: Skills.preview.skillMd || ""
                                mono: true
                                font.pixelSize: Theme.fontSizeXs
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                                textFormat: Text.PlainText
                                secondary: true
                            }
                        }
                    }
                }
            }
        }

        // The skills, by where they come from.
        Flickable {
            contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: listCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: listCol
                width: parent.width
                spacing: Theme.spaceLg
                Repeater {
                    model: page.groups
                    delegate: Column {
                        id: grp
                        required property var modelData
                        readonly property var items: Skills.skills.filter(s => s.scope === grp.modelData.scope)
                        visible: items.length > 0
                        width: listCol.width
                        spacing: Theme.spaceXs
                        SxLabel { text: grp.modelData.title; muted: true; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium; bottomPadding: 2 }
                        Repeater {
                            model: grp.items
                            delegate: SkillRow { required property var modelData; skill: modelData; width: grp.width; objectName: "settings:skill:" + modelData.name }
                        }
                    }
                }
            }
        }
    }

    // --- One skill and its files -------------------------------------------------
    ColumnLayout {
        id: detail
        anchors.fill: parent
        clip: true // nothing of a long skill reaches past the dialog
        spacing: Theme.spaceMd
        visible: page.opened !== null
        readonly property var files: page.opened ? Skills.files(page.opened.dir) : []

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceXs
            SxIconButton {
                iconName: "chevron-right"
                rotation: 180
                size: Theme.sizeControlSm + 2
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Back to skills")
                onClicked: page.opened = null
            }
            SxLabel { text: page.opened ? page.opened.name : ""; font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            Item { Layout.fillWidth: true }
            SxButton { text: qsTr("Show in folder"); iconName: "external"; variant: "ghost"; onClicked: Skills.reveal(page.opened.dir) }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            spacing: Theme.spaceMd
            // The skill's files: scrolls on its own (a skill may have hundreds).
            ListView {
                id: fileList
                Layout.preferredWidth: 180
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                clip: true
                spacing: Theme.spaceXxs
                boundsBehavior: Flickable.StopAtBounds
                model: detail.files
                T.ScrollBar.vertical: SxScrollBar {}
                delegate: SidebarRow {
                    required property string modelData
                    width: fileList.width
                    iconName: modelData.endsWith("/") ? "folder" : "file"
                    text: modelData
                    active: page.openedFile === modelData
                    onClicked: page.openedFile = modelData
                    SxToolTip { visible: parent.hovered; text: parent.modelData }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                radius: Theme.radiusLg
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                Flickable {
                    id: fileFlick
                    contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
                    anchors.fill: parent
                    anchors.margins: Theme.spaceLg
                    contentHeight: viewer.height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    readonly property string content: page.opened ? Skills.readFile(page.opened.dir, page.openedFile) : ""
                    readonly property bool markdown: page.openedFile.toLowerCase().endsWith(".md")
                    Item {
                        id: viewer
                        width: parent.width
                        height: fileFlick.markdown ? mdView.implicitHeight : plain.implicitHeight
                        MarkdownView {
                            id: mdView
                            visible: fileFlick.markdown
                            width: parent.width
                            fontSize: Theme.fontSizeMd
                            // The frontmatter is shown as a code block, the rest rendered.
                            markdown: {
                                const c = fileFlick.content
                                const m = c.match(/^---\r?\n([\s\S]*?)\r?\n---\r?\n?/)
                                return m ? "```yaml\n" + m[1] + "\n```\n\n" + c.substring(m[0].length) : c
                            }
                        }
                        SxLabel {
                            id: plain
                            visible: !fileFlick.markdown
                            width: parent.width
                            text: fileFlick.content
                            mono: true
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: Text.Wrap
                            elide: Text.ElideNone
                            textFormat: Text.PlainText
                        }
                    }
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

    component SkillRow: Rectangle {
        id: row
        property var skill
        readonly property bool usable: skill.enabled && !skill.shadowed && skill.problem.length === 0
        implicitHeight: 56
        radius: Theme.radiusLg
        color: hover.hovered ? Theme.bgHover : "transparent"
        border.width: 1
        border.color: Theme.border
        HoverHandler { id: hover }
        TapHandler { onTapped: { page.openedFile = "SKILL.md"; page.opened = row.skill } }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.spaceMd
            anchors.rightMargin: Theme.spaceSm
            spacing: Theme.spaceMd
            SxIcon { name: "sparkle"; size: Theme.sizeIconMd; color: row.usable ? Theme.textSecondary : Theme.textMuted }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                RowLayout {
                    spacing: Theme.spaceSm
                    SxLabel { text: row.skill.name; font.weight: Theme.fontWeightMedium; color: row.usable ? Theme.textPrimary : Theme.textSecondary }
                    Tag { visible: row.skill.shadowed; text: qsTr("Overridden") }
                }
                SxLabel {
                    Layout.fillWidth: true
                    text: row.skill.problem.length > 0 ? row.skill.problem : row.skill.description
                    color: row.skill.problem.length > 0 ? Theme.warning : Theme.textMuted
                    font.pixelSize: Theme.fontSizeSm
                    elide: Text.ElideRight
                }
            }
            SxIconButton {
                visible: row.skill.scope === "user"
                iconName: "trash"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Remove")
                onClicked: Skills.remove(row.skill.dir)
            }
            SxSwitch {
                checked: row.skill.enabled
                enabled: !row.skill.shadowed && row.skill.problem.length === 0
                onToggled: Skills.setEnabled(row.skill.name, checked)
                SxToolTip { visible: parent.hovered; text: parent.checked ? qsTr("The agent can use it") : qsTr("Off") }
            }
        }
    }

    // Dev hooks (--open skills:preview / skills:open; the timer passes "preview" / "open").
    function sizeText(bytes) {
        return bytes >= 1048576 ? (bytes / 1048576).toFixed(1) + " MB"
             : bytes >= 1024 ? Math.round(bytes / 1024) + " KB" : bytes + " B"
    }
    // Installed: the link has done its job.
    Connections { target: Skills; function onInstalled(name) { link.text = "" } }
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "preview") Skills.showDemoPreview()
            else if (what === "open") {
                const s = Skills.skills.find(x => x.scope === "user") || Skills.skills[0]
                if (s) { page.openedFile = "SKILL.md"; page.opened = s }
            }
        }
    }
}
