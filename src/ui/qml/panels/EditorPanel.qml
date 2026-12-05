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
    // "+" in the tabs: pick another file (the tree beside the editor answers).
    signal openFileRequested()
    signal tabPicked()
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
    function goToLine(line) {
        if (Editor.image || Editor.problem.length > 0) return
        root.preview = false
        const lines = area.text.split("\n")
        let pos = 0
        for (let i = 0; i < Math.min(line - 1, lines.length - 1); ++i) pos += lines[i].length + 1
        area.cursorPosition = pos
        area.forceActiveFocus()
        const r = area.positionToRectangle(pos)
        flick.contentY = Math.max(0, Math.min(r.y - flick.height / 3, flick.contentHeight - flick.height))
        flick.contentX = 0
    }

    // Open files as tabs, for the panel's header (the frame takes this item).
    readonly property Item header: SxPanelTabs {
        emptyTitle: qsTr("Editor")
        emptyIcon: "file"
        addTip: qsTr("Open file")
        onAddRequested: root.openFileRequested()
        model: Editor.documents
        delegate: SxPanelTab {
            required property var modelData
            required property int index
            iconName: modelData.iconName
            text: modelData.name
            current: index === Editor.current
            dirty: modelData.dirty
            onClicked: { Editor.current = index; root.tabPicked() }
            onCloseRequested: root.closeTab(index)
        }
    }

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
        // A search result: the line in view, the cursor on it.
        function onRevealLine(line) { Qt.callLater(() => root.goToLine(line)) }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        visible: Editor.documents.length > 0

        // Path, view switch, save
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlMd + Theme.spaceXs
            Layout.leftMargin: Theme.spaceMd
            Layout.rightMargin: Theme.spaceSm
            spacing: Theme.spaceSm
            // Where the file is (a file at the top of the project needs no path).
            SxLabel {
                Layout.fillWidth: true
                opacity: Editor.path.indexOf("/") >= 0 ? 1 : 0
                textFormat: Text.StyledText
                text: {
                    const parts = Editor.path.split("/")
                    const esc = (t) => t.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                    const dirs = parts.slice(0, -1).map(esc).join("<font color='" + Theme.borderStrong + "'>&nbsp;/&nbsp;</font>")
                    return (dirs.length > 0 ? "<font color='" + Theme.textMuted + "'>" + dirs + "</font><font color='" + Theme.borderStrong + "'>&nbsp;/&nbsp;</font>" : "")
                        + esc(parts[parts.length - 1])
                }
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSizeSm
                elide: Text.ElideLeft
            }
            SxSegmented {
                visible: Editor.markdown
                implicitHeight: Theme.sizeControlSm
                options: [{ id: "edit", label: qsTr("Edit") }, { id: "preview", label: qsTr("Preview") }]
                currentId: root.preview ? "preview" : "edit"
                onPicked: (id) => root.preview = id === "preview"
            }
            SxButton {
                visible: !Editor.readOnly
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

            // A picture: shown whole, never upscaled.
            Image {
                id: picture
                anchors.fill: parent
                anchors.margins: Theme.spaceLg
                visible: Editor.image
                source: Editor.image ? Editor.imageUrl : ""
                // Small pictures keep their own size; larger ones fit.
                fillMode: implicitWidth <= width && implicitHeight <= height ? Image.Pad : Image.PreserveAspectFit
                horizontalAlignment: Image.AlignHCenter
                verticalAlignment: Image.AlignVCenter
                asynchronous: true
                cache: false
                smooth: true
                mipmap: true
            }
            SxLabel {
                visible: Editor.image && picture.status === Image.Ready
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.spaceXs
                text: picture.implicitWidth + " × " + picture.implicitHeight
                mono: true
                muted: true
                font.pixelSize: Theme.fontSizeXs
            }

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

            // Editor. The text area is the flickable's own (TextArea.flickable): Qt then sizes
            // the content, scrolls with the wheel and keys, and draws whatever comes into view.
            // The width the text wraps at: the panel's, at once; a very long file (re-wrapping it
            // costs a frame or more) takes the new width when a drag settles.
            readonly property real textSpace: width - gutter.width
            function applyTextSpace() { flick.width = textSpace }
            onTextSpaceChanged: {
                // Set outside this change (the text's width feeds back into the line numbers).
                if (viewport.lineCount < 2000) { rewrap.stop(); Qt.callLater(applyTextSpace) }
                else rewrap.restart()
            }
            Timer { id: rewrap; interval: 120; onTriggered: flick.parent.applyTextSpace() }
            Flickable {
                id: flick
                x: gutter.width
                height: parent.height
                Component.onCompleted: width = parent.textSpace
                visible: Editor.problem.length === 0 && !root.showPreview && !Editor.image
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                bottomMargin: Theme.spaceXl
                T.ScrollBar.vertical: SxScrollBar {}
                // Keeps the cursor in view while typing or moving.
                function ensureVisible(r) {
                    if (contentX >= r.x - Theme.spaceSm) contentX = Math.max(0, r.x - Theme.spaceXl)
                    else if (contentX + width <= r.x + r.width + Theme.spaceSm) contentX = r.x + r.width - width + Theme.spaceXl
                    if (contentY >= r.y - area.topPadding) contentY = Math.max(0, r.y - area.topPadding)
                    else if (contentY + height <= r.y + r.height + Theme.spaceXl) contentY = Math.min(contentHeight - height, r.y + r.height + Theme.spaceXl - height)
                }

                T.TextArea.flickable: T.TextArea {
                    id: area
                    // Templates give no size of their own: the text's size is what scrolls.
                    // Lines wrap at the panel's width, like a web page: no sideways scrolling.
                    implicitWidth: flick.width
                    implicitHeight: contentHeight + topPadding + bottomPadding
                    textFormat: TextEdit.PlainText
                    topPadding: Theme.spaceSm
                    // Room below the last line is the flickable's (a text edit cuts its drawn
                    // area short by its own padding).
                    bottomPadding: 0
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceXl
                    readOnly: Editor.readOnly
                    wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                    selectByMouse: true
                    persistentSelection: true
                    font.family: Theme.fontMonoResolved
                    font.pixelSize: Theme.fontSizeSm
                    // Code reads as typed (no != → ≠), and shaping without ligatures is cheaper.
                    font.features: { "calt": 0, "liga": 0 }
                    color: Theme.textPrimary
                    selectionColor: Theme.bgActive
                    selectedTextColor: Theme.textPrimary
                    tabStopDistance: fontMetrics.averageCharacterWidth * 4
                    background: null
                    // Only typing in the file that is shown counts (a tab switch or a
                    // repaint by the highlighter also reports textChanged).
                    onTextChanged: if (!root.loading && root.loadedPath === Editor.path) Editor.edit(text)
                    onCursorRectangleChanged: if (activeFocus) flick.ensureVisible(cursorRectangle)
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
            TextViewport { id: viewport; text: area; flickable: flick }
            // Line numbers: only the lines in view, in a fixed column that follows the text.
            Item {
                id: gutter
                visible: flick.visible
                width: gutterMetrics.advanceWidth(String(Math.max(10, viewport.lineCount))) + Theme.spaceMd + Theme.spaceSm
                height: parent.height
                clip: true
                FontMetrics { id: gutterMetrics; font: area.font }
                Repeater {
                    model: viewport.lines
                    delegate: Text {
                        required property var modelData
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spaceSm
                        y: modelData.y + area.topPadding - flick.contentY
                        text: modelData.n
                        font: area.font
                        color: Theme.textMuted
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
