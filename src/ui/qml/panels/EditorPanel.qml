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
            // panel:files,editor:… passes "files,editor:…"
            const at = what.indexOf("editor")
            if (at < 0 && what !== "split") return
            if (at > 0) what = what.substring(at)
            // editor:file=<project-relative path>: any file (e.g. highlighting checks)
            Editor.open(what.indexOf("editor:file=") === 0 ? what.substring(12)
                        : what === "editor:code" ? "src/main.cpp" : "README.md")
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
    // A very long file goes in at the width it ends up with (the first file widens the panel)
    // and piece by piece (TextViewport.load): laying out thousands of wrapped lines at once,
    // twice, froze the UI for a moment.
    property bool pending: false
    readonly property int bigLines: 2000
    function loadText() {
        root.pending = false
        rewrap.stop()
        flick.parent.applyTextSpace()
        root.loading = true // until the whole text is in: no edit() for the pieces
        root.loadedPath = Editor.path
        viewport.load(Editor.text)
        area.cursorPosition = 0
        flick.contentX = 0
        flick.contentY = 0
    }
    Timer { id: settle; interval: 60; onTriggered: root.loadText() }
    Connections {
        target: viewport
        function onLoaded() { root.loading = false }
    }
    Connections {
        target: Editor
        function onTextReloaded() {
            let lines = 0
            const text = Editor.text // once: every read copies the whole file from C++
            for (let i = text.indexOf("\n"); i >= 0 && lines < root.bigLines; i = text.indexOf("\n", i + 1))
                ++lines
            if (lines < root.bigLines) { settle.stop(); root.loadText(); return }
            root.pending = true
            settle.restart()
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
                // A long file waiting for its first layout takes the width when the panel settles.
                if (root.pending) { settle.restart(); return }
                // Set outside this change (the text's width feeds back into the line numbers).
                if (viewport.lineCount < root.bigLines) { rewrap.stop(); Qt.callLater(applyTextSpace) }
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
                // The find bar sits above the first line instead of over it.
                topMargin: finder.visible ? finder.height + Theme.spaceXs : 0
                T.ScrollBar.vertical: SxScrollBar {}
                // Keeps the cursor in view while typing or moving.
                function ensureVisible(r) {
                    if (contentX >= r.x - Theme.spaceSm) contentX = Math.max(0, r.x - Theme.spaceXl)
                    else if (contentX + width <= r.x + r.width + Theme.spaceSm) contentX = r.x + r.width - width + Theme.spaceXl
                    if (contentY >= r.y - area.topPadding) contentY = Math.max(-topMargin, r.y - area.topPadding)
                    else if (contentY + height <= r.y + r.height + Theme.spaceXl)
                        contentY = Math.max(-topMargin, Math.min(contentHeight + bottomMargin - height, r.y + r.height + Theme.spaceXl - height))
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
                    // No typing while a long file is still coming in (or the previous one is shown).
                    readOnly: Editor.readOnly || root.pending || viewport.loading
                    wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
                    selectByMouse: true
                    persistentSelection: true
                    font.family: Theme.fontMonoResolved
                    font.pixelSize: Theme.fontSizeSm
                    // Code reads as typed (no != → ≠), and shaping without ligatures is cheaper.
                    font.features: { "calt": 0, "liga": 0 }
                    color: Theme.textPrimary
                    selectionColor: finder.visible ? Theme.accentMuted : Theme.bgActive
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
                        // Every match of the find bar (the current one is the selection).
                        marks: finder.visible && finder.mode !== "line" ? finder.hits : []
                        markLength: finder.query.length
                        markColor: Theme.bgActive
                        colors: ({
                            text: "" + Theme.synText, keyword: "" + Theme.synKeyword, type: "" + Theme.synType,
                            string: "" + Theme.synString, number: "" + Theme.synNumber, comment: "" + Theme.synComment,
                            function: "" + Theme.synFunction, punctuation: "" + Theme.synPunctuation,
                            added: "" + Theme.synAdded, removed: "" + Theme.synRemoved
                        })
                    }
                    Keys.onPressed: (event) => {
                        if (!(event.modifiers & Qt.ControlModifier)) {
                            if (event.key === Qt.Key_F3 && finder.query.length > 0) {
                                finder.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Escape && finder.visible) {
                                finder.close()
                                event.accepted = true
                            }
                            return
                        }
                        if (event.key === Qt.Key_S) Editor.save()
                        else if (event.key === Qt.Key_F) finder.show("find")
                        else if (event.key === Qt.Key_H && !Editor.readOnly) finder.show("replace")
                        else if (event.key === Qt.Key_G) finder.show("line")
                        else return
                        event.accepted = true
                    }
                }
            }
            TextViewport { id: viewport; text: area; flickable: flick }

            // Find (Ctrl+F), replace (Ctrl+H) and go to line (Ctrl+G), over the text's top
            // right. Enter / F3 next, Shift+Enter / Shift+F3 previous, Esc closes.
            Rectangle {
                id: finder
                property string mode: "find" // find | replace | line
                property string query: ""
                property bool matchCase: false
                property var hits: [] // start offsets
                property int current: -1
                visible: false
                z: 5
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: Theme.spaceLg
                anchors.topMargin: Theme.spaceXs
                width: Math.min(parent.width - 2 * Theme.spaceSm, 360)
                height: finderCol.implicitHeight + 2 * Theme.spaceXs
                radius: Theme.radiusMd
                color: Theme.bgElevated
                border.width: 1
                border.color: Theme.borderStrong

                function show(m) {
                    if (!flick.visible) return
                    mode = m
                    visible = true
                    if (m !== "line" && area.selectedText.length > 0 && area.selectedText.indexOf("\n") < 0)
                        findField.text = area.selectedText
                    findField.forceActiveFocus()
                    findField.selectAll()
                    if (m !== "line") search(false)
                }
                function close() { visible = false; area.forceActiveFocus() }
                // All matches; the current one is the first at or after the cursor.
                function search(keepCurrent) {
                    query = mode === "line" ? "" : findField.text
                    const out = []
                    if (query.length > 0) {
                        const hay = matchCase ? area.text : area.text.toLowerCase()
                        const needle = matchCase ? query : query.toLowerCase()
                        for (let i = hay.indexOf(needle); i >= 0 && out.length < 10000; i = hay.indexOf(needle, i + needle.length))
                            out.push(i)
                    }
                    hits = out
                    if (out.length === 0) { current = -1; return }
                    const from = keepCurrent && current >= 0 ? out[Math.min(current, out.length - 1)] : area.selectionStart
                    let c = out.findIndex(p => p >= from)
                    current = c < 0 ? 0 : c
                    reveal()
                }
                function reveal() {
                    if (current < 0) return
                    const at = hits[current]
                    area.select(at, at + query.length)
                    flick.ensureVisible(area.positionToRectangle(at))
                }
                function step(d) {
                    if (hits.length === 0) { search(false); return }
                    current = (current + d + hits.length) % hits.length
                    reveal()
                }
                function replaceOne() {
                    if (current < 0 || Editor.readOnly) return
                    const at = hits[current]
                    area.remove(at, at + query.length)
                    area.insert(at, replaceField.text)
                    area.cursorPosition = at + replaceField.text.length
                    search(false)
                }
                function replaceAll() {
                    if (hits.length === 0 || Editor.readOnly) return
                    for (let i = hits.length - 1; i >= 0; --i) {
                        area.remove(hits[i], hits[i] + query.length)
                        area.insert(hits[i], replaceField.text)
                    }
                    search(false)
                }
                Timer { id: refind; interval: 80; onTriggered: finder.search(true) }
                Connections {
                    target: area
                    function onTextChanged() { if (finder.visible && finder.mode !== "line") refind.restart() }
                }
                Connections {
                    target: Editor
                    function onCurrentChanged() { finder.visible = false }
                }

                Column {
                    id: finderCol
                    x: Theme.spaceXs
                    y: Theme.spaceXs
                    width: parent.width - 2 * Theme.spaceXs
                    spacing: Theme.spaceXs
                    RowLayout {
                        width: parent.width
                        spacing: Theme.spaceXxs
                        SxTextField {
                            id: findField
                            Layout.fillWidth: true
                            implicitHeight: Theme.sizeControlSm + 2
                            font.pixelSize: Theme.fontSizeSm
                            placeholderText: finder.mode === "line" ? qsTr("Go to line (1–%1)").arg(viewport.lineCount) : qsTr("Find")
                            inputMethodHints: finder.mode === "line" ? Qt.ImhDigitsOnly : Qt.ImhNone
                            onTextChanged: if (finder.mode !== "line") refind.restart()
                            Keys.onReturnPressed: (event) => {
                                if (finder.mode === "line") {
                                    const n = parseInt(text)
                                    if (n > 0) { root.goToLine(n); finder.visible = false }
                                } else {
                                    finder.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                                }
                            }
                            Keys.onEnterPressed: (event) => Keys.returnPressed(event)
                            Keys.onEscapePressed: finder.close()
                            Keys.onPressed: (event) => {
                                if (event.key === Qt.Key_F3) { finder.step(event.modifiers & Qt.ShiftModifier ? -1 : 1); event.accepted = true }
                                else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_H && !Editor.readOnly) { finder.mode = "replace"; event.accepted = true }
                            }
                        }
                        SxLabel {
                            visible: finder.mode !== "line"
                            Layout.leftMargin: Theme.spaceXs
                            Layout.rightMargin: Theme.spaceXxs
                            Layout.minimumWidth: implicitWidth
                            text: finder.query.length === 0 ? "" : finder.hits.length === 0 ? qsTr("No results")
                                : qsTr("%1 of %2").arg(finder.current + 1).arg(finder.hits.length)
                            color: finder.query.length > 0 && finder.hits.length === 0 ? Theme.danger : Theme.textMuted
                            font.pixelSize: Theme.fontSizeXs
                        }
                        SxIconButton {
                            visible: finder.mode !== "line"
                            iconName: "case"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            active: finder.matchCase
                            tooltip: qsTr("Match case")
                            onClicked: { finder.matchCase = !finder.matchCase; finder.search(false) }
                        }
                        SxIconButton {
                            visible: finder.mode !== "line"
                            iconName: "chevron-up"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Previous (Shift+Enter)")
                            onClicked: finder.step(-1)
                        }
                        SxIconButton {
                            visible: finder.mode !== "line"
                            iconName: "chevron-down"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Next (Enter)")
                            onClicked: finder.step(1)
                        }
                        SxIconButton {
                            iconName: "x"
                            size: Theme.sizeControlSm
                            iconSize: Theme.sizeIconSm
                            tooltip: qsTr("Close (Esc)")
                            onClicked: finder.close()
                        }
                    }
                    RowLayout {
                        visible: finder.mode === "replace"
                        width: parent.width
                        spacing: Theme.spaceXxs
                        SxTextField {
                            id: replaceField
                            Layout.fillWidth: true
                            implicitHeight: Theme.sizeControlSm + 2
                            font.pixelSize: Theme.fontSizeSm
                            placeholderText: qsTr("Replace")
                            Keys.onReturnPressed: finder.replaceOne()
                            Keys.onEnterPressed: finder.replaceOne()
                            Keys.onEscapePressed: finder.close()
                        }
                        SxButton { variant: "ghost"; implicitHeight: Theme.sizeControlSm; text: qsTr("Replace"); enabled: finder.current >= 0; onClicked: finder.replaceOne() }
                        SxButton { variant: "ghost"; implicitHeight: Theme.sizeControlSm; text: qsTr("All"); enabled: finder.hits.length > 0; onClicked: finder.replaceAll() }
                    }
                }
            }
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
