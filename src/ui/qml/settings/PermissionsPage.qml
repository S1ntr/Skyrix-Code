import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Permissions: the user's own rules, in every session, before the permission
// mode. Two lists: what is always blocked (wins over everything, Full auto included) and
// what always runs without asking. A rule is a kind of action and a pattern ("*" = any
// text). Saved as soon as a pattern is written; a new row waits until it has one.
Item {
    id: page
    // Rules as edited: [{action, tool, pattern, draft}]; drafts are not saved yet.
    property var rules: []
    function load() { rules = Sessions.permissionRules.map(r => Object.assign({ draft: false }, r)) }
    Component.onCompleted: load()
    function save(list) {
        rules = list
        Sessions.permissionRules = list.filter(r => !r.draft || r.pattern.length > 0)
                                       .map(r => ({ action: r.action, tool: r.tool, pattern: r.pattern }))
    }
    function update(i, change) {
        const list = rules.slice()
        list[i] = Object.assign({}, list[i], change)
        if (list[i].pattern.length > 0) list[i].draft = false
        save(list)
    }
    function remove(i) { const list = rules.slice(); list.splice(i, 1); save(list) }
    function add(action) { rules = rules.concat([{ action: action, tool: "shell", pattern: "", draft: true }]) }

    readonly property var kinds: [
        { id: "shell", label: qsTr("Command"),     hint: "npm test*" },
        { id: "edit",  label: qsTr("File edit"),   hint: "src/*" },
        { id: "read",  label: qsTr("File read"),   hint: ".env*" },
        { id: "web",   label: qsTr("Website"),     hint: "*.example.com" },
        { id: "mcp",   label: qsTr("MCP tool"),    hint: "*github*" },
        { id: "*",     label: qsTr("Any tool"),    hint: "*" }
    ]
    function kind(id) { return kinds.find(k => k.id === id) || { id: id, label: id, hint: "*" } }

    Flickable {
        contentWidth: width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
        anchors.fill: parent
        contentHeight: body.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: SxScrollBar {}

        ColumnLayout {
            id: body
            width: parent.width
            spacing: Theme.spaceLg

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                SxLabel { text: qsTr("Permissions"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
                SxLabel {
                    Layout.fillWidth: true
                    text: qsTr("Your rules for every session, applied before the permission mode. In a pattern, * stands for any text.")
                    secondary: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            Repeater {
                model: [
                    { action: "deny",  title: qsTr("Always block"), note: qsTr("Wins over everything, Full auto included."), tone: Theme.danger },
                    { action: "allow", title: qsTr("Always allow"), note: qsTr("Runs without asking. Plan mode still only reads."), tone: Theme.success }
                ]
                delegate: Rectangle {
                    id: section
                    required property var modelData
                    readonly property var mine: page.rules.map((r, i) => ({ rule: r, index: i }))
                                                          .filter(e => e.rule.action === modelData.action)
                    Layout.fillWidth: true
                    implicitHeight: sectionCol.implicitHeight + 2 * Theme.spaceMd
                    radius: Theme.radiusMd
                    color: Theme.bgSurface
                    border.width: 1
                    border.color: Theme.border

                    ColumnLayout {
                        id: sectionCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.spaceMd
                        spacing: Theme.spaceSm

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spaceSm
                            Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4; color: section.modelData.tone }
                            SxLabel { text: section.modelData.title; font.weight: Theme.fontWeightMedium }
                            SxLabel { Layout.fillWidth: true; text: section.modelData.note; muted: true; font.pixelSize: Theme.fontSizeSm; elide: Text.ElideRight }
                            SxButton {
                                objectName: "permissions:add-" + section.modelData.action
                                text: qsTr("Add rule")
                                iconName: "plus"
                                variant: "ghost"
                                implicitHeight: Theme.sizeControlSm
                                onClicked: page.add(section.modelData.action)
                            }
                        }

                        SxLabel {
                            visible: section.mine.length === 0
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.spaceLg
                            text: section.modelData.action === "deny" ? qsTr("Nothing is blocked beyond the permission mode.")
                                                                     : qsTr("Nothing runs without the permission mode's say.")
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                        }

                        Repeater {
                            model: section.mine
                            delegate: RowLayout {
                                id: ruleRow
                                required property var modelData
                                readonly property var rule: modelData.rule
                                readonly property int at: modelData.index
                                Layout.fillWidth: true
                                spacing: Theme.spaceSm

                                // What kind of action the rule is about.
                                T.Button {
                                    id: kindButton
                                    implicitHeight: Theme.sizeControlMd
                                    implicitWidth: 128
                                    hoverEnabled: true
                                    onClicked: kindMenu.popup(kindButton, 0, kindButton.height + Theme.spaceXxs)
                                    contentItem: RowLayout {
                                        spacing: Theme.spaceXs
                                        SxLabel { Layout.fillWidth: true; leftPadding: Theme.spaceSm; text: page.kind(ruleRow.rule.tool).label; font.pixelSize: Theme.fontSizeSm }
                                        SxIcon { Layout.rightMargin: Theme.spaceSm; name: "chevron-down"; size: 12; color: Theme.textMuted }
                                    }
                                    background: Rectangle {
                                        radius: Theme.radiusSm
                                        color: kindButton.hovered ? Theme.bgHover : "transparent"
                                        border.width: 1
                                        border.color: Theme.border
                                    }
                                    SxMenu {
                                        id: kindMenu
                                        Repeater {
                                            model: page.kinds
                                            delegate: SxMenuItem {
                                                required property var modelData
                                                text: modelData.label
                                                onTriggered: page.update(ruleRow.at, { tool: modelData.id })
                                            }
                                        }
                                    }
                                }
                                SxTextField {
                                    Layout.fillWidth: true
                                    text: ruleRow.rule.pattern
                                    placeholderText: page.kind(ruleRow.rule.tool).hint
                                    font.family: Theme.fontMonoResolved
                                    onEditingFinished: if (text.trim() !== ruleRow.rule.pattern) page.update(ruleRow.at, { pattern: text.trim() })
                                    Component.onCompleted: if (ruleRow.rule.draft) forceActiveFocus()
                                }
                                SxIconButton {
                                    iconName: "x"
                                    size: Theme.sizeControlSm
                                    iconSize: Theme.sizeIconSm
                                    tooltip: qsTr("Remove rule")
                                    onClicked: page.remove(ruleRow.at)
                                }
                            }
                        }
                    }
                }
            }

            SxLabel {
                Layout.fillWidth: true
                text: qsTr("Claude plan sessions get the rules Claude Code can express: commands by their beginning (npm test*), file paths and whole site names.")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }
    }
}
