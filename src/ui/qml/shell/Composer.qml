import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Prompt composer. Run settings (agent, model, thinking, permissions) sit in the
// bottom row; the signal line on the top edge lights up on focus and travels
// while the agent is working (`busy`).
Rectangle {
    id: root
    property bool busy: false
    property bool large: false
    property string placeholder: qsTr("Describe the change you want")
    signal submitted(string text)
    signal stopRequested()
    // Ctrl+Enter: send immediately, interrupting the agent. Empty text = oldest queued message.
    signal submitNowRequested(string text)
    readonly property bool hasText: input.text.trim().length > 0
    readonly property bool narrow: width < 640

    // While busy, Enter queues the message (the session decides); idle, it sends.
    function submit() {
        const text = input.text
        if (text.trim().length === 0) return
        input.text = "" // before emitting: the handler may replace this view
        Workspace.rememberPrompt(text)
        root.submitted(text)
    }
    function submitNow() {
        const text = input.text
        input.text = ""
        if (text.trim().length > 0) Workspace.rememberPrompt(text)
        root.submitNowRequested(text)
    }
    function handleReturn(event) {
        // The specific Return/Enter handlers run before Keys.onPressed: the open "@" list
        // takes the key here, or the message would be sent.
        if (root.mentionOpen) {
            root.acceptMention(root.mentionResults[Math.min(root.mentionIndex, root.mentionResults.length - 1)])
            event.accepted = true
            return
        }
        if (event.modifiers & Qt.ShiftModifier) { event.accepted = false; return }
        if (event.modifiers & Qt.ControlModifier) root.submitNow()
        else root.submit()
    }
    function focusInput() { input.forceActiveFocus() }

    // Up on the first line brings back earlier messages (Down goes forward again), like a
    // terminal; typing something new leaves the history.
    property int recall: -1 // index into Workspace.sentPrompts from the end, -1 = own text
    property string draft: ""
    function recallStep(step) {
        const list = Workspace.sentPrompts
        const next = recall + step
        if (next < -1 || next >= list.length) return false
        if (recall === -1) draft = input.text
        recall = next
        recalling = true
        setText(next === -1 ? draft : list[list.length - 1 - next])
        recalling = false
        return true
    }
    property bool recalling: false
    function onFirstLine() { return input.positionToRectangle(input.cursorPosition).y < input.positionToRectangle(0).y + 1 }
    function onLastLine() { return input.positionToRectangle(input.cursorPosition).y >= input.positionToRectangle(input.length).y - 1 }

    // --- "@" mentions and "/" commands ---------------------------------------------
    // The token being typed at the cursor ({start, query, kind: "@" | "/"}) or null.
    // "/" only at the start of the message: /compact and the skills.
    property var mention: null
    property int mentionIndex: 0
    property int mentionDismissedAt: -1 // Esc: no popup again until another "@" or "/"
    // Rows: {label, detail, icon, status, path, isDir, value}. fileCount: search again
    // when the scan of the project arrives.
    readonly property var mentionResults: {
        if (!mention) return []
        if (mention.kind === "/") return commandResults(mention.query)
        if (Files.root.length === 0 || Files.fileCount < 0) return []
        return Files.search(mention.query, 8).map(f => ({
            label: f.name + (f.isDir ? "/" : ""), detail: f.dir, icon: f.isDir ? "folder" : "file",
            status: f.status, path: f.path, isDir: f.isDir }))
    }
    function commandResults(query) {
        const q = query.toLowerCase()
        const all = [{ label: "/compact", detail: qsTr("Summarise the conversation to free context"), icon: "layers", value: "compact" }]
        const skills = Skills.skills.filter(s => s.enabled && !s.shadowed && s.problem.length === 0)
                                    .sort((a, b) => a.name.localeCompare(b.name))
        for (const c of Sessions.slashCommandList())
            all.push({ label: "/" + c.name, detail: c.description, icon: "command", value: c.name })
        for (const s of skills)
            if (!all.some(r => r.value === s.name))
                all.push({ label: "/" + s.name, detail: s.description, icon: "sparkle", value: s.name })
        const starts = all.filter(r => r.value.startsWith(q))
        const contains = all.filter(r => !r.value.startsWith(q) && (r.value.indexOf(q) >= 0 || r.detail.toLowerCase().indexOf(q) >= 0))
        return starts.concat(contains).slice(0, 8)
    }
    property bool mentionPressing: false // a row is being clicked: keep the list until the click lands
    readonly property bool mentionOpen: mention !== null && mentionResults.length > 0
                                        && (input.activeFocus || mentionPressing)
                                        && mention.start !== mentionDismissedAt
    function updateMention() {
        const t = input.text
        const pos = input.cursorPosition
        let i = pos - 1
        while (i >= 0 && t[i] !== "@" && !/\s/.test(t[i])) i--
        const at = i >= 0 && t[i] === "@" && (i === 0 || /[\s(\[{,;"']/.test(t[i - 1]))
        const slash = i < 0 && t[0] === "/" && pos > 0 && !/\s/.test(t.substring(0, pos))
        if (at || slash) {
            const start = at ? i : 0
            const q = t.substring(start + 1, pos)
            const kind = at ? "@" : "/"
            if (!mention || mention.start !== start || mention.query !== q || mention.kind !== kind) {
                if (kind === "/" && (!mention || mention.kind !== "/")) Skills.refresh()
                mention = { start: start, query: q, kind: kind }
                mentionIndex = 0
            }
        } else {
            mention = null
            mentionDismissedAt = -1
        }
    }
    function acceptMention(item) {
        if (!mention || !item) return
        if (mention.kind === "/") {
            const token = "/" + item.value + " "
            input.remove(0, input.cursorPosition)
            input.insert(0, token)
            input.cursorPosition = token.length
            mention = null
            return
        }
        const plain = !/[\s"]/.test(item.path)
        const token = "@" + (plain ? item.path : "\"" + item.path + "\"") + (item.isDir && plain ? "/" : " ")
        const start = mention.start
        input.remove(start, input.cursorPosition)
        input.insert(start, token)
        input.cursorPosition = start + token.length
        if (!item.isDir || !plain) mention = null // a folder: keep narrowing inside it
        else updateMention()
    }
    function setText(t) { input.text = t; input.cursorPosition = t.length }
    // Brings text back for editing without losing what is already typed.
    function editText(t) {
        setText(input.text.trim().length > 0 ? input.text.replace(/\s+$/, "") + "\n" + t : t)
        input.forceActiveFocus()
    }
    Connections {
        target: Workspace
        // Only the composer on screen (the new-session view and a session each have one).
        function onComposerInsertRequested(t) { if (root.visible) root.editText(t) }
    }

    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusXl
    color: Theme.bgSurface
    border.width: 1
    border.color: input.activeFocus ? Theme.borderStrong : Theme.border
    Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }

    SxSignalLine {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.radius
        anchors.rightMargin: root.radius
        anchors.topMargin: -1
        running: root.busy
        opacity: input.activeFocus || root.busy ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        anchors.leftMargin: Theme.spaceMd + 2
        spacing: Theme.spaceSm

        // Grows with the text up to a maximum, then scrolls (wheel, keys, the cursor stays
        // in view). Shift+Enter starts a new line.
        Flickable {
            id: inputFlick
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Math.max(input.implicitHeight, root.large ? Theme.sizeComposerMinLarge : Theme.sizeComposerMin),
                                             Theme.sizeComposerMax)
            contentWidth: width
            contentHeight: input.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            interactive: contentHeight > height
            T.ScrollBar.vertical: SxScrollBar {}

            // Keeps the cursor in view while typing or moving through long text.
            function ensureVisible(r) {
                if (contentY >= r.y) contentY = r.y
                else if (contentY + height <= r.y + r.height) contentY = r.y + r.height - height
            }

        T.TextArea {
            id: input
            width: inputFlick.width
            // Templates set no implicit size: the text's own height (the composer grows).
            implicitHeight: contentHeight + topPadding + bottomPadding
            height: Math.max(implicitHeight, inputFlick.height)
            onCursorRectangleChanged: inputFlick.ensureVisible(cursorRectangle)
            leftPadding: Theme.spaceXxs
            wrapMode: TextEdit.Wrap
            color: Theme.textPrimary
            selectionColor: Theme.accentMuted
            selectedTextColor: Theme.textPrimary
            placeholderText: root.placeholder
            placeholderTextColor: Theme.textMuted
            font.family: Theme.fontUiResolved
            font.pixelSize: Theme.fontSizeLg
            topPadding: Theme.spaceXs
            Keys.onPressed: (event) => {
                if (!root.mentionOpen) {
                    if (event.key === Qt.Key_Up && !(event.modifiers & Qt.ShiftModifier) && root.onFirstLine()
                            && (input.length === 0 || root.recall >= 0))
                        event.accepted = root.recallStep(1)
                    else if (event.key === Qt.Key_Down && !(event.modifiers & Qt.ShiftModifier) && root.recall >= 0 && root.onLastLine())
                        event.accepted = root.recallStep(-1)
                    else if (event.key === Qt.Key_Escape && root.busy && input.length === 0) {
                        root.stopRequested() // like other agents: Esc stops the run
                        event.accepted = true
                    }
                    return
                }
                const n = root.mentionResults.length
                if (event.key === Qt.Key_Down) root.mentionIndex = (root.mentionIndex + 1) % n
                else if (event.key === Qt.Key_Up) root.mentionIndex = (root.mentionIndex + n - 1) % n
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Tab)
                    root.acceptMention(root.mentionResults[Math.min(root.mentionIndex, n - 1)])
                else if (event.key === Qt.Key_Escape) root.mentionDismissedAt = root.mention.start
                else return
                event.accepted = true
            }
            Keys.onReturnPressed: (event) => root.handleReturn(event)
            Keys.onEnterPressed: (event) => root.handleReturn(event)
            onTextChanged: { root.updateMention(); if (!root.recalling) root.recall = -1 }
            onCursorPositionChanged: root.updateMention()
            MentionHighlighter {
                document: input.textDocument
                ranges: Files.root.length > 0 && Files.fileCount >= 0 ? Files.mentionsIn(input.text) : []
                color: Theme.accent
            }
            SxLabel {
                x: input.leftPadding
                y: input.topPadding
                text: input.placeholderText
                color: input.placeholderTextColor
                font: input.font
                visible: !input.length && !input.preeditText
            }
        }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceXxs

            SxIconButton { iconName: "paperclip"; tooltip: qsTr("Attach files or images"); size: Theme.sizeControlSm + 2; iconSize: Theme.sizeIconSm }
            Rectangle { implicitWidth: 1; implicitHeight: 14; color: Theme.border; Layout.leftMargin: Theme.spaceXs; Layout.rightMargin: Theme.spaceXs }

            SxModelPicker {
                compact: root.width < 460
                providers: Workspace.providers
                models: Workspace.models
                currentId: Workspace.model
                onPicked: (id) => Sessions.model = id
            }
            // Thinking as the model has it: its levels (the gauge fills up to the level), On/Off,
            // or only a mark when it always thinks; nothing when it does not.
            SxChoiceChip {
                visible: Workspace.efforts.length > 1
                compact: root.width < 520
                title: qsTr("Thinking")
                iconName: "gauge"
                options: Workspace.efforts
                currentId: Workspace.effort
                onPicked: (id) => Sessions.effort = id
            }
            // Nothing to choose: only whether the model thinks (lit) or not (dim).
            Item {
                id: thinkMark
                readonly property bool on: Workspace.thinking.kind !== "none"
                visible: Workspace.efforts.length <= 1
                implicitWidth: fixedRow.implicitWidth + 2 * Theme.spaceSm
                implicitHeight: Theme.sizeControlSm + 2
                Row {
                    id: fixedRow
                    anchors.centerIn: parent
                    spacing: Theme.spaceXs + 1
                    SxIcon {
                        name: thinkMark.on ? "gauge-high" : "gauge-off"
                        size: Theme.sizeIconSm
                        color: thinkMark.on ? Theme.textPrimary : Theme.textMuted
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    SxLabel {
                        visible: root.width >= 520
                        text: thinkMark.on ? qsTr("Thinking") : qsTr("No thinking")
                        font.pixelSize: Theme.fontSizeSm
                        color: thinkMark.on ? Theme.textPrimary : Theme.textMuted
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                HoverHandler { id: fixedHover }
                SxToolTip {
                    visible: fixedHover.hovered
                    text: thinkMark.on ? qsTr("This model always thinks before it answers")
                                       : qsTr("This model answers without thinking")
                }
            }
            SxChoiceChip {
                compact: root.narrow
                title: qsTr("Permissions")
                iconName: "shield"
                options: Workspace.permissions
                currentId: Workspace.permission
                onPicked: (id) => Sessions.permission = id
            }

            Item { Layout.fillWidth: true }

            // How full the context is; a click shows the numbers.
            ContextMeter {
                compactLabel: root.width >= 480
                Layout.rightMargin: Theme.spaceXs
            }

            SxButton {
                variant: "primary"
                round: true
                iconName: !root.busy ? "send" : root.hasText ? "layers" : "x"
                implicitWidth: Theme.sizeControlMd
                Accessible.name: !root.busy ? qsTr("Send") : root.hasText ? qsTr("Add to queue") : qsTr("Stop")
                enabled: root.busy || root.hasText
                onClicked: root.busy && !root.hasText ? root.stopRequested() : root.submit()
                SxToolTip {
                    visible: parent.hovered
                    text: !root.busy ? qsTr("Send (Enter)")
                        : root.hasText ? qsTr("Add to queue (Enter) · Send now (Ctrl+Enter)")
                        : qsTr("Stop the agent")
                }
            }
        }
    }

    // Files and folders for the "@" being typed. Keeps the focus in the text.
    T.Popup {
        id: mentionPopup
        parent: root
        visible: root.mentionOpen
        x: 0
        y: -height - Theme.spaceXs
        width: Math.min(root.width, 460)
        height: mentionList.implicitHeight + 2 * Theme.spaceXs
        implicitHeight: height
        padding: Theme.spaceXs
        focus: false
        closePolicy: T.Popup.NoAutoClose
        background: SxPopupBackground { radius: Theme.radiusLg }
        contentItem: Column {
            id: mentionList
            Repeater {
                model: root.mentionResults
                delegate: T.ItemDelegate {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool current: index === root.mentionIndex
                    width: mentionPopup.width - 2 * Theme.spaceXs
                    implicitHeight: Theme.sizeControlMd
                    leftPadding: Theme.spaceSm
                    rightPadding: Theme.spaceSm
                    topPadding: 0
                    bottomPadding: 0
                    hoverEnabled: true
                    focusPolicy: Qt.NoFocus
                    onHoveredChanged: if (hovered) root.mentionIndex = index
                    // Reset after the click has landed (released comes before clicked).
                    onPressed: root.mentionPressing = true
                    onReleased: Qt.callLater(() => root.mentionPressing = false)
                    onCanceled: root.mentionPressing = false
                    onClicked: { root.acceptMention(modelData); input.forceActiveFocus() }
                    contentItem: RowLayout {
                        spacing: Theme.spaceSm
                        SxIcon {
                            Layout.alignment: Qt.AlignVCenter
                            name: row.modelData.icon
                            size: 14
                            color: row.current ? Theme.textPrimary : Theme.textMuted
                        }
                        SxLabel {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.preferredWidth: Math.min(implicitWidth, row.width * 0.6)
                            text: row.modelData.label
                            color: Theme.textPrimary
                            elide: Text.ElideMiddle
                        }
                        SxLabel {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.fillWidth: true
                            text: row.modelData.detail
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                            elide: row.modelData.path ? Text.ElideMiddle : Text.ElideRight // paths keep both ends
                        }
                        SxLabel {
                            Layout.alignment: Qt.AlignVCenter
                            visible: (row.modelData.status || "").length > 0
                            text: row.modelData.status || ""
                            mono: true
                            font.pixelSize: Theme.fontSizeXs
                            font.weight: Theme.fontWeightMedium
                            color: row.modelData.status === "M" ? Theme.warning
                                 : row.modelData.status === "D" ? Theme.danger : Theme.success
                        }
                    }
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: row.current ? Theme.bgActive : "transparent"
                    }
                }
            }
        }
    }

    // Dev hook (--open popover:mention): a query typed in the composer.
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "slash") { input.forceActiveFocus(); root.setText("/"); return }
            if (what !== "mention") return
            input.forceActiveFocus()
            root.setText("Fix the colours in @design/tokens.json and look at @READ")
        }
    }
}
