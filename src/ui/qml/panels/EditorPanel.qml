import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Side panel → Editor: project files as tabs (Editor, C++). Plain text editing with
// line numbers, Ctrl+S saves; Markdown can be read as a rendered preview.
Item {
    id: root
    readonly property string projectPath: Workspace.currentProject ? Workspace.currentProject.path : ""
    onProjectPathChanged: Editor.root = projectPath
    Component.onCompleted: Editor.root = projectPath
    property bool preview: false
    // Dev hook (--open panel:editor[:preview|:code]): a demo file.
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what.indexOf("editor") !== 0 && what !== "split") return
            Editor.open(what === "editor:code" ? "src/main.cpp" : "README.md")
            root.preview = what === "editor:preview"
        }
    }
    readonly property bool showPreview: Editor.markdown && preview

    // Text arrives from C++ only on open/switch/reload; typing goes back via edit().
    property bool loading: false
    property string loadedPath: ""
    Connections {
        target: Editor
        function onTextReloaded() {
            root.loading = true
            area.text = Editor.text
            root.loadedPath = Editor.path
            root.loading = false
            area.cursorPosition = 0
            flick.contentX = 0
            flick.contentY = 0
        }
        function onCurrentChanged() { root.preview = Editor.markdown && root.preview }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: Editor.documents.length > 0

        // Tabs
        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + 2
            contentWidth: tabRow.implicitWidth
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            Row {
                id: tabRow
                height: parent.height
                Repeater {
                    model: Editor.documents
                    delegate: T.AbstractButton {
                        id: tabBtn
                        required property var modelData
                        required property int index
                        readonly property bool selected: index === Editor.current
                        height: tabRow.height
                        implicitWidth: tabContent.implicitWidth + Theme.spaceMd + Theme.spaceXs
                        hoverEnabled: true
                        onClicked: Editor.current = index
                        Accessible.name: modelData.name
                        contentItem: Item {
                            Row {
                                id: tabContent
                                anchors.verticalCenter: parent.verticalCenter
                                x: Theme.spaceMd
                                spacing: Theme.spaceXs + 2
                                SxLabel {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: tabBtn.modelData.name
                                    font.pixelSize: Theme.fontSizeSm
                                    color: tabBtn.selected ? Theme.textPrimary : Theme.textSecondary
                                }
                                // Dirty dot, a close button on hover.
                                Item {
                                    width: 16; height: 16
                                    anchors.verticalCenter: parent.verticalCenter
                                    Rectangle {
                                        anchors.centerIn: parent
                                        visible: tabBtn.modelData.dirty && !(tabBtn.hovered || closeBtn.hovered)
                                        width: 6; height: 6; radius: 3
                                        color: Theme.textSecondary
                                    }
                                    T.AbstractButton {
                                        id: closeBtn
                                        anchors.fill: parent
                                        visible: tabBtn.hovered || hovered || tabBtn.selected && !tabBtn.modelData.dirty
                                        hoverEnabled: true
                                        onClicked: root.closeTab(tabBtn.index)
                                        contentItem: SxIcon { name: "x"; size: 12; color: closeBtn.hovered ? Theme.textPrimary : Theme.textMuted }
                                        background: Rectangle { radius: Theme.radiusXs; color: closeBtn.hovered ? Theme.bgHover : "transparent" }
                                        SxToolTip { visible: closeBtn.hovered; text: qsTr("Close") }
                                    }
                                }
                            }
                        }
                        background: Rectangle {
                            color: tabBtn.selected ? Theme.bgApp : tabBtn.hovered ? Theme.bgHover : Theme.bgSidebar
                            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width; height: 1
                                color: Theme.border
                                visible: !tabBtn.selected
                            }
                        }
                    }
                }
            }
        }

        // Path, view switch, save
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + Theme.spaceXs
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            SxLabel {
                Layout.fillWidth: true
                text: Editor.path
                mono: true
                muted: true
                font.pixelSize: Theme.fontSizeXs
                elide: Text.ElideMiddle
            }
            SxSegmented {
                visible: Editor.markdown
                implicitHeight: Theme.sizeControlSm
                options: [{ id: "edit", label: qsTr("Edit") }, { id: "preview", label: qsTr("Preview") }]
                currentId: root.preview ? "preview" : "edit"
                onPicked: (id) => root.preview = id === "preview"
            }
            SxButton {
                variant: "ghost"
                implicitHeight: Theme.sizeControlSm
                text: qsTr("Save")
                enabled: Editor.dirty
                onClicked: Editor.save()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }

        // Changed on disk while edited here.
        Rectangle {
            Layout.fillWidth: true
            visible: Editor.changedOnDisk
            implicitHeight: Theme.sizeControlMd + Theme.spaceSm
            color: Theme.bgSurface
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spaceMd
                anchors.rightMargin: Theme.spaceSm
                SxIcon { name: "alert"; size: 14; color: Theme.warning }
                SxLabel { Layout.fillWidth: true; text: qsTr("Changed on disk"); font.pixelSize: Theme.fontSizeSm }
                SxButton { variant: "ghost"; implicitHeight: Theme.sizeControlSm; text: qsTr("Reload"); onClicked: Editor.reload() }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Unreadable, binary or too large
            SxLabel {
                visible: Editor.problem.length > 0
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                muted: true
                text: Editor.problem
            }

            // Editor
            Flickable {
                id: flick
                anchors.fill: parent
                visible: Editor.problem.length === 0 && !root.showPreview
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: gutter.width + area.implicitWidth
                contentHeight: Math.max(area.implicitHeight, height)
                // Keeps the cursor in view while typing or moving.
                function ensureVisible(r) {
                    if (contentX >= r.x + gutter.width - Theme.spaceSm) contentX = Math.max(0, r.x + gutter.width - Theme.spaceXl)
                    else if (contentX + width <= r.x + gutter.width + r.width + Theme.spaceSm) contentX = r.x + gutter.width + r.width - width + Theme.spaceXl
                    if (contentY >= r.y) contentY = r.y
                    else if (contentY + height <= r.y + r.height) contentY = r.y + r.height - height
                }

                Rectangle {
                    id: gutter
                    width: numbers.implicitWidth + Theme.spaceMd + Theme.spaceSm
                    height: flick.contentHeight
                    color: Theme.bgApp
                    Text {
                        id: numbers
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spaceSm
                        y: area.topPadding
                        horizontalAlignment: Text.AlignRight
                        font: area.font
                        color: Theme.textMuted
                        text: {
                            const n = Math.max(1, area.lineCount)
                            let s = ""
                            for (let i = 1; i <= n; ++i) s += (i > 1 ? "\n" : "") + i
                            return s
                        }
                    }
                }
                T.TextArea {
                    id: area
                    x: gutter.width
                    width: Math.max(implicitWidth, flick.width - gutter.width)
                    height: Math.max(implicitHeight, flick.height)
                    topPadding: Theme.spaceSm
                    bottomPadding: Theme.spaceXl
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceXl
                    readOnly: Editor.readOnly
                    wrapMode: TextEdit.NoWrap
                    selectByMouse: true
                    persistentSelection: true
                    font.family: Theme.fontMonoResolved
                    font.pixelSize: Theme.fontSizeSm
                    color: Theme.textPrimary
                    selectionColor: Theme.bgActive
                    selectedTextColor: Theme.textPrimary
                    tabStopDistance: fontMetrics.averageCharacterWidth * 4
                    // Only typing in the file that is shown counts (a tab switch or a
                    // repaint by the highlighter also reports textChanged).
                    onTextChanged: if (!root.loading && root.loadedPath === Editor.path) Editor.edit(text)
                    onCursorRectangleChanged: flick.ensureVisible(cursorRectangle)
                    FontMetrics { id: fontMetrics; font: area.font }
                    CodeHighlighter {
                        document: area.textDocument
                        language: Editor.language
                        colors: ({
                            text: "" + Theme.synText, keyword: "" + Theme.synKeyword, type: "" + Theme.synType,
                            string: "" + Theme.synString, number: "" + Theme.synNumber, comment: "" + Theme.synComment,
                            function: "" + Theme.synFunction, punctuation: "" + Theme.synPunctuation,
                            added: "" + Theme.synAdded, removed: "" + Theme.synRemoved
                        })
                    }
                    Keys.onPressed: (event) => {
                        if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_S) {
                            Editor.save()
                            event.accepted = true
                        }
                    }
                }
            }

            // Markdown preview
            Flickable {
                anchors.fill: parent
                visible: root.showPreview
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: md.implicitHeight + 2 * Theme.spaceLg
                MarkdownView {
                    id: md
                    x: Theme.spaceLg
                    y: Theme.spaceLg
                    width: parent.width - 2 * Theme.spaceLg
                    fontSize: Theme.fontSizeMd
                    markdown: root.showPreview ? area.text : ""
                }
            }
        }
    }

    // Closing a tab with unsaved text asks first.
    function closeTab(i) {
        if (Editor.documents[i] && Editor.documents[i].dirty) {
            confirm.index = i
            confirm.open()
        } else {
            Editor.close(i)
        }
    }
    SxDialog {
        id: confirm
        property int index: -1
        title: qsTr("Close without saving?")
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: qsTr("Your changes to %1 will be lost.").arg(Editor.documents[confirm.index] ? Editor.documents[confirm.index].name : "")
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: confirm.close() },
            SxButton { text: qsTr("Close"); variant: "danger"; onClicked: { Editor.close(confirm.index); confirm.close() } }
        ]
    }

    Column {
        anchors.centerIn: parent
        visible: Editor.documents.length === 0
        width: Math.min(parent.width - 2 * Theme.spaceXl, 280)
        spacing: Theme.spaceSm
        SxIcon { anchors.horizontalCenter: parent.horizontalCenter; name: "file"; size: 20; color: Theme.textMuted }
        SxLabel { horizontalAlignment: Text.AlignHCenter; width: parent.width; topPadding: Theme.spaceXs; font.weight: Theme.fontWeightMedium; text: qsTr("No file open") }
    }
}
