import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Dialogs
import Skyrix

// Prompt composer. Run settings (agent, model, thinking, permissions) sit in the
// bottom row; the signal line on the top edge lights up on focus and travels
// while the agent is working (`busy`).
Rectangle {
    id: root
    property bool busy: false
    property bool large: false
    property string placeholder: qsTr("Describe the change you want")
    signal submitted(string text, var attachments)
    signal stopRequested()
    // Ctrl+Enter: send immediately, interrupting the agent. Empty = oldest queued message.
    signal submitNowRequested(string text, var attachments)
    readonly property bool hasText: input.text.trim().length > 0
    readonly property bool narrow: width < 640

    // --- Attachments: pictures and files (dropped, picked with +, pasted) ----------
    // [{key, ticket, loading, path, name, kind: image | file, width, height}] in order.
    property var attachments: []
    property int attachmentKey: 0
    readonly property bool preparing: attachments.some(a => a.loading)
    readonly property var readyAttachments: attachments.filter(a => !a.loading)
    readonly property bool canSend: (hasText || readyAttachments.length > 0) && !preparing
    readonly property bool hasContent: hasText || attachments.length > 0
    function placeholders(ticket, n) {
        const list = attachments.slice()
        for (let i = 0; i < n; ++i)
            list.push({ key: ++attachmentKey, ticket: ticket, loading: true, name: "", kind: "image" })
        attachments = list
    }
    // Files from a drop, the + dialog or the clipboard: project text files become
    // @mentions at the cursor, everything else is attached.
    function addUrls(urls) {
        if (!urls || urls.length === 0) return
        const sorted = Attachments.sort(urls, Files.root)
        for (const m of sorted.mentions) {
            const plain = !/[\s"]/.test(m.path)
            const token = "@" + (plain ? m.path : "\"" + m.path + "\"") + (m.isDir && plain ? "/" : "") + " "
            // While dictating, before the spoken text: that part is still rewritten.
            const pos = voiceActive ? voiceAt : input.cursorPosition
            const before = pos > 0 && !/\s/.test(input.text[pos - 1]) ? " " : ""
            input.insert(pos, before + token)
            if (voiceActive) voiceAt += before.length + token.length
        }
        if (sorted.attach.length > 0)
            placeholders(Attachments.add(sorted.attach), sorted.attach.length)
        input.forceActiveFocus()
    }
    function removeAttachment(key) { attachments = attachments.filter(a => a.key !== key) }
    function takeAttachments() {
        const out = readyAttachments.map(a => ({ path: a.path, name: a.name, kind: a.kind, mediaType: a.mediaType,
                                                 width: a.width, height: a.height, bytes: a.bytes }))
        attachments = []
        return out
    }
    Connections {
        target: Attachments
        function onPrepared(ticket, items) {
            if (!root.attachments.some(a => a.ticket === ticket)) return // removed meanwhile
            const list = []
            let placed = false
            for (const a of root.attachments) {
                if (a.ticket !== ticket) { list.push(a); continue }
                if (placed) continue
                placed = true // where the placeholders were
                for (const it of items) {
                    if (list.some(x => !x.loading && x.path === it.path)) continue // the same picture twice
                    list.push(Object.assign({ key: ++root.attachmentKey, ticket: -1, loading: false }, it))
                }
            }
            root.attachments = list
        }
        function onFailed(ticket, errors) {
            if (!root.attachments.some(a => a.loading && a.ticket === ticket)) return // not ours
            root.attachments = root.attachments.filter(a => !(a.loading && a.ticket === ticket))
            Workspace.toastRequested(errors.join("\n"), "danger")
        }
    }

    // --- Voice input: the microphone records, the text lands at the cursor ----------
    // Voice is one for the app and belongs to the session it was started in
    // (Workspace.voiceKey): only that session's composer shows it and takes the text.
    readonly property bool voiceOwner: Workspace.voiceKey.length > 0 && Workspace.voiceKey === draftKey
                                       && !Workspace.voiceHeld
    readonly property bool listening: voiceOwner && Voice.state === "recording"
    readonly property bool transcribing: voiceOwner && Voice.state === "transcribing"
    readonly property bool voiceActive: listening || transcribing
    property var voiceLevels: []
    // The spoken text lives at the cursor from the start: grey while it may still change
    // (the live preview), normal once the recording is done. [voiceAt, voiceAt + voiceLen)
    property int voiceAt: 0
    property int voiceLen: 0
    readonly property var voiceRange: voiceActive && voiceLen > 0
                                      ? [{ start: voiceAt, length: voiceLen, color: String(Theme.textMuted) }] : []
    function toggleVoice() {
        if (listening) { Voice.stop(); return }
        if (transcribing) return
        voiceLevels = []
        voiceAt = input.cursorPosition
        voiceLen = 0
        // Another session's recording still being transcribed: the new one wins (as Voice
        // does); that session's grey preview goes.
        if (Workspace.voiceHeld) { Workspace.spliceHeldVoice(""); Workspace.releaseVoice() }
        Workspace.voiceKey = draftKey
        input.forceActiveFocus() // Ctrl+V (a screenshot) works while recording
        Voice.start()
        if (Voice.state === "idle") Workspace.releaseVoice() // the microphone did not start
    }

    // Away (Alt+Tab) and back while dictating: the recording goes on, and the composer has
    // the keys again (Enter finishes, Esc cancels) without a click.
    Connections {
        target: root.Window.window
        ignoreUnknownSignals: true
        function onActiveChanged() {
            if (root.Window.window && root.Window.window.active && root.voiceActive && root.visible)
                input.forceActiveFocus()
        }
    }

    // --- Per session: the text, the pictures and the voice stay with their session -------
    // The view sets the key: the session's id, or "draft:<project>" for a new session.
    property string draftKey: ""
    property string shownKey: ""
    property bool draftLoaded: false
    onDraftKeyChanged: showDraft()
    Component.onCompleted: showDraft()
    Component.onDestruction: leaveDraft()
    function leaveDraft() {
        if (!draftLoaded) return
        if (voiceOwner) {
            // Still recording: it ends here and is written out in the background.
            if (listening) Voice.stop()
            Workspace.holdVoice(shownKey, voiceAt, voiceLen)
        }
        Workspace.keepComposerDraft(shownKey, { text: input.text, cursor: input.cursorPosition,
                                                attachments: readyAttachments })
    }
    function showDraft() {
        if (draftLoaded && draftKey === shownKey) return
        leaveDraft()
        shownKey = draftKey
        draftLoaded = true
        const d = Workspace.composerDraft(draftKey)
        recall = -1
        draft = ""
        input.text = d ? d.text : ""
        input.cursorPosition = d ? Math.min(d.cursor, input.length) : 0
        attachments = d ? d.attachments : []
        // Back in the session whose recording is still being written out: it lands here.
        if (Workspace.voiceHeld && Workspace.voiceKey === draftKey) {
            voiceAt = Math.min(Workspace.voiceAt, input.length)
            voiceLen = Math.min(Workspace.voiceLen, input.length - voiceAt)
            voiceLevels = []
            Workspace.voiceHeld = false
        }
    }
    function cancelVoice() {
        if (!voiceActive) return
        Voice.cancel()
    }
    // Replaces what was said so far with `text` (a space before it when it follows a word).
    function putVoiceText(text) {
        input.remove(voiceAt, voiceAt + voiceLen)
        const at = Math.min(voiceAt, input.length)
        const before = text.length > 0 && at > 0 && !/\s/.test(input.text[at - 1]) ? " " : ""
        input.insert(at, before + text)
        voiceAt = at
        voiceLen = before.length + text.length
        input.cursorPosition = voiceAt + voiceLen
    }
    Connections {
        target: Voice
        function onPartial(text) { if (root.listening) root.putVoiceText(text) }
        function onTranscribed(text, language) {
            if (!root.voiceOwner) return
            root.putVoiceText(text)
            const end = root.voiceAt + root.voiceLen
            if (end < input.length && !/\s/.test(input.text[end])) input.insert(end, " ")
            input.cursorPosition = end
            root.voiceLen = 0
            input.forceActiveFocus()
        }
        function onFailed(message) {
            if (root.voiceOwner) Workspace.toastRequested(message, "danger")
        }
        function onStateChanged() {
            if (Voice.state !== "idle" || !root.voiceOwner) return
            // Cancelled (or nothing said): the grey draft goes away.
            if (root.voiceLen > 0) { input.remove(root.voiceAt, root.voiceAt + root.voiceLen); root.voiceLen = 0 }
            Workspace.releaseVoice()
        }
        // The waveform: the latest levels, newest on the right.
        function onLevelChanged() {
            if (!root.listening) return
            const next = root.voiceLevels.concat([Voice.level])
            root.voiceLevels = next.length > 48 ? next.slice(next.length - 48) : next
        }
    }
    // From the command palette: the composer in view.
    Connections {
        target: Commands
        function onTriggered(id) { if (id === "voice.toggle" && root.visible) root.toggleVoice() }
    }
    Shortcut {
        sequence: Commands.shortcuts["voice.toggle"] || ""
        enabled: input.activeFocus || root.voiceActive
        onActivated: root.toggleVoice()
    }

    // While busy, Enter queues the message (the session decides); idle, it sends.
    // Not sendable yet (e.g. no project chosen): Enter keeps the text and reports held().
    property bool hold: false
    signal held()
    function submit() {
        const text = input.text
        if (!root.canSend) return
        if (root.hold) { root.held(); return }
        input.text = "" // before emitting: the handler may replace this view
        if (text.trim().length > 0) Workspace.rememberPrompt(text)
        root.submitted(text, root.takeAttachments())
    }
    function submitNow() {
        const text = input.text
        if (root.preparing) return
        if (root.hold) { root.held(); return }
        input.text = ""
        if (text.trim().length > 0) Workspace.rememberPrompt(text)
        root.submitNowRequested(text, root.takeAttachments())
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
        const all = [{ label: "/compact", detail: qsTr("Summarise the conversation to free context"), icon: "layers", value: "compact" },
                     { label: "/sidechat", detail: qsTr("Ask on the side, with a model of your choice"), icon: "message", value: "sidechat" }]
        const skills = Skills.skills.filter(s => s.enabled && !s.shadowed && s.problem.length === 0)
                                    .sort((a, b) => a.name.localeCompare(b.name))
        for (const c of Sessions.slashCommandList())
            all.push({ label: "/" + c.name, detail: c.description, icon: c.scope === "mcp" ? "plug" : "command", value: c.name })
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
    // `noFocus`: the composer is not on screen, the keys stay where they are.
    function editText(t, noFocus) {
        setText(input.text.trim().length > 0 ? input.text.replace(/\s+$/, "") + "\n" + t : t)
        if (!noFocus) input.forceActiveFocus()
    }
    // A message taken back (queue edit, rewind): {text, attachments}. Its pictures and files
    // join what is already attached, each once.
    function editMessage(m, replace, noFocus) {
        if (!m) return
        if (replace) setText(m.text || "")
        else if ((m.text || "").length > 0) editText(m.text, noFocus)
        const list = replace ? [] : attachments.slice()
        for (const a of (m.attachments || [])) {
            if (list.some(x => !x.loading && x.path === a.path)) continue
            list.push(Object.assign({ key: ++attachmentKey, ticket: -1, loading: false }, a))
        }
        attachments = list
        if (!noFocus) input.forceActiveFocus()
    }
    Connections {
        target: Workspace
        // Text and pictures for this session's message (the browser's element picker): the
        // composer that shows that session takes them, also while it is hidden under a
        // watched subagent (its draft lives here then, not in Workspace); the focus only
        // when it is on screen.
        function onComposerAddRequested(key, text, attachments) {
            if (!root.draftLoaded || root.draftKey !== key || Workspace.composerTook) return
            Workspace.composerTook = true
            root.editMessage({ text: text, attachments: attachments }, false, !root.visible)
        }
    }

    implicitHeight: col.implicitHeight + 2 * Theme.spaceMd
    radius: Theme.radiusXl
    color: Theme.bgSurface
    border.width: 1
    border.color: input.activeFocus ? Theme.borderStrong : Theme.border
    Behavior on border.color { ColorAnimation { duration: Theme.motionFast } }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        anchors.leftMargin: Theme.spaceMd + 2
        spacing: Theme.spaceSm

        // Attached pictures (thumbnails) and files, each with × to take it back.
        Flow {
            id: strip
            visible: root.attachments.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Theme.spaceXxs
            spacing: Theme.spaceSm
            Repeater {
                model: root.attachments
                delegate: Item {
                    id: tile
                    required property var modelData
                    readonly property bool picture: modelData.kind === "image"
                    width: picture ? Theme.sizeAttachment : Math.min(fileRow.implicitWidth + 2 * Theme.spaceMd, 220)
                    height: Theme.sizeAttachment
                    HoverHandler { id: tileHover }

                    Rectangle {
                        id: frame
                        anchors.fill: parent
                        radius: Theme.radiusLg
                        color: Theme.bgActive
                        clip: true
                        // Still being read and scaled: a quiet pulse.
                        SequentialAnimation on opacity {
                            running: tile.modelData.loading && Theme.ambient
                            loops: Animation.Infinite
                            alwaysRunToEnd: true
                            NumberAnimation { from: 1; to: 0.55; duration: Theme.motionSlow * 3; easing.type: Easing.InOutSine }
                            NumberAnimation { from: 0.55; to: 1; duration: Theme.motionSlow * 3; easing.type: Easing.InOutSine }
                        }
                        SxRoundedImage {
                            id: thumb
                            visible: tile.picture && !tile.modelData.loading
                            anchors.fill: parent
                            source: visible ? Attachments.fileUrl(tile.modelData.path) : ""
                            background: Theme.bgSurface
                            // A click shows it over the whole window.
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: Workspace.imageRequested(thumb.source, tile.modelData.name || "") }
                        }
                        Row {
                            id: fileRow
                            visible: !tile.picture && !tile.modelData.loading
                            anchors.verticalCenter: parent.verticalCenter
                            x: Theme.spaceMd
                            spacing: Theme.spaceSm
                            SxIcon { name: "file-text"; size: Theme.sizeIconLg; color: Theme.textSecondary; anchors.verticalCenter: parent.verticalCenter }
                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                SxLabel {
                                    text: tile.modelData.name || ""
                                    font.pixelSize: Theme.fontSizeSm
                                    width: Math.min(implicitWidth, 220 - 2 * Theme.spaceMd - Theme.sizeIconLg - Theme.spaceSm)
                                    elide: Text.ElideMiddle
                                }
                                SxLabel {
                                    text: tile.modelData.bytes >= 1024 ? Math.round(tile.modelData.bytes / 1024) + " KB" : (tile.modelData.bytes || 0) + " B"
                                    muted: true
                                    font.pixelSize: Theme.fontSizeXs
                                }
                            }
                        }
                        SxIcon {
                            visible: tile.modelData.loading
                            anchors.centerIn: parent
                            name: "file-image"
                            size: Theme.sizeIconLg
                            color: Theme.textMuted
                        }
                    }
                    // Hairline (pictures draw their own).
                    Rectangle {
                        visible: !tile.picture || tile.modelData.loading
                        anchors.fill: parent
                        radius: Theme.radiusLg
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.border
                    }
                    SxToolTip {
                        visible: tileHover.hovered && !tile.modelData.loading
                        text: tile.picture ? qsTr("%1 · %2×%3").arg(tile.modelData.name).arg(tile.modelData.width).arg(tile.modelData.height)
                                           : tile.modelData.name || ""
                    }
                    // Take it back.
                    T.AbstractButton {
                        id: removeBtn
                        width: Theme.sizeControlSm - Theme.spaceXs
                        height: width
                        anchors.top: parent.top
                        anchors.right: parent.right
                        anchors.margins: -Theme.spaceXs
                        visible: tileHover.hovered || removeBtn.hovered || removeBtn.visualFocus
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTr("Remove %1").arg(tile.modelData.name || qsTr("attachment"))
                        onClicked: root.removeAttachment(tile.modelData.key)
                        background: Rectangle {
                            radius: width / 2
                            color: removeBtn.hovered ? Theme.textPrimary : Theme.bgElevated
                            border.width: 1
                            border.color: Theme.borderStrong
                        }
                        contentItem: Item {
                            SxIcon {
                                anchors.centerIn: parent
                                name: "x"
                                size: Theme.sizeIconSm - 4
                                color: removeBtn.hovered ? Theme.bgElevated : Theme.textPrimary
                            }
                        }
                    }
                }
            }
        }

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
            T.ScrollBar.vertical: SxScrollBar { autoScroll: false } // the wheel button pastes on Linux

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
                // Ctrl+V with a picture (a screenshot) or files copied in a file manager;
                // also while dictating, without waiting for the recording to end.
                if (event.matches(StandardKey.Paste)) {
                    if (Attachments.clipboardHasImage()) {
                        root.placeholders(Attachments.pasteImage(), 1)
                        event.accepted = true
                        return
                    }
                    const files = Attachments.clipboardFiles()
                    if (files.length > 0) {
                        root.addUrls(files)
                        event.accepted = true
                        return
                    }
                }
                // While dictating, the text is the voice's: Esc cancels, Enter finishes.
                if (root.voiceActive) {
                    if (event.key === Qt.Key_Escape) root.cancelVoice()
                    else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && root.listening) Voice.stop()
                    event.accepted = !(event.modifiers & Qt.ControlModifier) // Ctrl+M still toggles
                    return
                }
                // Backspace at the very start takes back the last attachment.
                if (event.key === Qt.Key_Backspace && input.cursorPosition === 0 && input.selectedText.length === 0
                        && root.attachments.length > 0 && !root.mentionOpen) {
                    root.removeAttachment(root.attachments[root.attachments.length - 1].key)
                    event.accepted = true
                    return
                }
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
                ranges: (Files.root.length > 0 && Files.fileCount >= 0 ? Files.mentionsIn(input.text) : []).concat(root.voiceRange)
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

            // Pictures and files: also by dropping them here or pasting (Ctrl+V).
            SxIconButton {
                iconName: "plus"
                tooltip: qsTr("Add images or files")
                size: Theme.sizeControlSm + 2
                iconSize: Theme.sizeIconMd
                onClicked: filePicker.open()
            }
            Rectangle { implicitWidth: 1; implicitHeight: 14; color: Theme.border; Layout.leftMargin: Theme.spaceXs; Layout.rightMargin: Theme.spaceXs }

            // Recording: cancel, the waveform, the time. Transcribing: what it waits for.
            VoiceStrip {
                visible: root.voiceActive
                Layout.fillWidth: true
            }

            SxModelPicker {
                visible: !root.voiceActive
                compact: root.width < 460
                providers: Workspace.providers
                models: Workspace.models
                currentId: Workspace.model
                onPicked: (id) => Sessions.model = id
            }
            // Thinking as the model has it: its levels (the gauge fills up to the level), On/Off,
            // or only a mark when it always thinks; nothing when it does not.
            SxChoiceChip {
                visible: Workspace.efforts.length > 1 && !root.voiceActive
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
                visible: Workspace.efforts.length <= 1 && !root.voiceActive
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
                visible: !root.voiceActive
                compact: root.narrow
                title: qsTr("Permissions")
                iconName: "shield"
                options: Workspace.permissions.filter(o => o.id !== "full" || Sessions.fullAutoAllowed)
                currentId: Workspace.permission
                onPicked: (id) => Sessions.permission = id
            }
            // A new session in a sandbox: its own git worktree; the folder changes only when
            // the user applies the agent's work.
            T.Button {
                id: sandboxChip
                visible: !root.voiceActive && Sessions.currentSessionId.length === 0 && Sessions.sandboxAvailable
                readonly property bool on: Sessions.sandbox
                implicitHeight: Theme.sizeControlSm + 2
                implicitWidth: sandboxRow.implicitWidth + 2 * Theme.spaceSm
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.role: Accessible.CheckBox
                Accessible.checked: on
                Accessible.name: qsTr("Sandbox")
                onClicked: Sessions.sandbox = !Sessions.sandbox
                contentItem: Item {
                    Row {
                        id: sandboxRow
                        anchors.centerIn: parent
                        spacing: Theme.spaceXs + 1
                        SxIcon {
                            name: "box"
                            size: Theme.sizeIconSm
                            color: sandboxChip.on ? Theme.accent : sandboxChip.hovered ? Theme.textPrimary : Theme.textMuted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxLabel {
                            visible: !root.narrow
                            text: qsTr("Sandbox")
                            font.pixelSize: Theme.fontSizeSm
                            color: sandboxChip.on ? Theme.accent : sandboxChip.hovered ? Theme.textPrimary : Theme.textSecondary
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: sandboxChip.on ? Theme.accentMuted : sandboxChip.hovered ? Theme.bgHover : "transparent"
                    border.width: sandboxChip.visualFocus ? 2 : 0
                    border.color: Theme.focusRing
                    Behavior on color { enabled: !Theme.reduceMotion; ColorAnimation { duration: Theme.motionFast } }
                }
                SxToolTip {
                    visible: sandboxChip.hovered
                    text: sandboxChip.on
                          ? qsTr("Sandbox on: the agent works in its own copy of the project (a git worktree). Your folder changes only when you apply its work.")
                          : qsTr("Work in a sandbox: the agent gets its own copy of the project, your folder stays untouched until you apply the changes.")
                }
            }

            Item { Layout.fillWidth: true; visible: !root.voiceActive }

            // How full the context is; a click shows the numbers.
            ContextMeter {
                visible: !root.voiceActive
                compactLabel: root.width >= 480
                Layout.rightMargin: Theme.spaceXs
            }

            // Voice input (Ctrl+M): records; a second click (or Enter) turns it into text.
            // Voice input (Ctrl+M): on, it turns green and the words appear as you speak;
            // off (a click or Enter), the text is final.
            T.ToolButton {
                id: micButton
                enabled: !root.transcribing
                implicitWidth: Theme.sizeControlMd
                implicitHeight: Theme.sizeControlMd
                hoverEnabled: true
                Accessible.name: root.listening ? qsTr("Stop voice input (Enter)") : qsTr("Voice input (Ctrl+M)")
                onClicked: root.toggleVoice()
                contentItem: Item {
                    SxIcon {
                        anchors.centerIn: parent
                        name: "mic"
                        size: Theme.sizeIconMd
                        color: root.listening ? Theme.accent : micButton.hovered ? Theme.textPrimary : Theme.textMuted
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusMd
                    color: root.listening ? Theme.accentMuted
                         : micButton.hovered ? Theme.bgHover : "transparent"
                    border.width: root.listening ? 1 : 0
                    border.color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.45)
                    Behavior on color { ColorAnimation { duration: Theme.motionFast } }
                }
                SxToolTip {
                    visible: micButton.hovered
                    text: root.listening ? qsTr("Stop voice input (Enter)") : qsTr("Voice input (Ctrl+M)")
                }
            }

            SxButton {
                visible: !root.voiceActive
                variant: "primary"
                round: true
                iconName: !root.busy ? "send" : root.hasContent ? "layers" : "x"
                implicitWidth: Theme.sizeControlMd
                Accessible.name: !root.busy ? qsTr("Send") : root.hasContent ? qsTr("Add to queue") : qsTr("Stop")
                // While a picture is still being prepared, sending waits for it.
                enabled: root.busy && !root.hasContent || root.canSend
                onClicked: root.busy && !root.hasContent ? root.stopRequested() : root.submit()
                SxToolTip {
                    visible: parent.hovered
                    text: root.preparing ? qsTr("Preparing attachments…")
                        : !root.busy ? qsTr("Send (Enter)")
                        : root.hasContent ? qsTr("Add to queue (Enter) · Send now (Ctrl+Enter)")
                        : qsTr("Stop the agent")
                }
            }
        }
    }

    FileDialog {
        id: filePicker
        title: qsTr("Add images or files")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Images and text files (*)"), qsTr("Images (*.png *.jpg *.jpeg *.gif *.webp *.bmp)")]
        onAccepted: root.addUrls(selectedFiles)
    }

    // Drop pictures and files from the file manager or the Files panel.
    DropArea {
        id: drop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: (drag) => {
            if (!drag.hasUrls) { drag.accepted = false; return }
            drag.accept(Qt.CopyAction) // never a move: the Files panel would move the file
        }
        onDropped: (dropEvent) => {
            if (!dropEvent.hasUrls) return
            dropEvent.accept(Qt.CopyAction)
            root.addUrls(dropEvent.urls)
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        visible: drop.containsDrag
        color: Theme.bgSurface
        opacity: 0.94
        border.width: 1
        border.color: Theme.accent
        Row {
            anchors.centerIn: parent
            spacing: Theme.spaceSm
            SxIcon { name: "plus"; size: Theme.sizeIconMd; color: Theme.textPrimary; anchors.verticalCenter: parent.verticalCenter }
            SxLabel { text: qsTr("Drop to attach"); font.weight: Theme.fontWeightMedium; anchors.verticalCenter: parent.verticalCenter }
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

    // Dev hooks (--open popover:mention, slash, voice, attach:<paths>).
    Connections {
        target: Workspace
        function onDevOpen(what) {
            if (what === "slash") { input.forceActiveFocus(); root.setText("/"); return }
            // --open popover:voice: records from the microphone (the waveform, then the text).
            if (what === "voice") { input.forceActiveFocus(); root.toggleVoice(); return }
            // --open "attach:<path>|<path>": as if dropped on the composer.
            if (what.indexOf("attach:") === 0) { root.addUrls(what.substring(7).split("|")); return }
            if (what !== "mention") return
            input.forceActiveFocus()
            root.setText("Fix the colours in @design/tokens.json and look at @READ")
        }
    }

    component VoiceStrip: RowLayout {
        spacing: Theme.spaceSm
        SxIconButton {
            iconName: "x"
            size: Theme.sizeControlSm + 2
            iconSize: Theme.sizeIconSm
            tooltip: qsTr("Cancel (Esc)")
            onClicked: root.cancelVoice()
        }
        // Listening: bars that follow the voice, newest on the right.
        Item {
            visible: root.listening
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.sizeControlSm
            clip: true
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Repeater {
                    model: 48
                    Rectangle {
                        required property int index
                        readonly property int at: root.voiceLevels.length - 48 + index
                        readonly property real value: at >= 0 ? root.voiceLevels[at] : 0
                        width: 2
                        height: Math.max(2, Math.round(value * (Theme.sizeControlSm - 4)))
                        radius: 1
                        anchors.verticalCenter: parent.verticalCenter
                        color: at >= 0 ? Theme.accent : Theme.border
                        opacity: at >= 0 ? 0.35 + 0.65 * Math.min(1, value * 1.6) : 1
                    }
                }
            }
        }
        Rectangle {
            visible: root.listening
            implicitWidth: 6
            implicitHeight: 6
            radius: 3
            color: Theme.danger
            SequentialAnimation on opacity {
                running: root.listening
                loops: Animation.Infinite
                NumberAnimation { to: 0.25; duration: 650; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1; duration: 650; easing.type: Easing.InOutSine }
            }
        }
        SxLabel {
            visible: root.listening
            text: Math.floor(Voice.seconds / 60) + ":" + String(Math.floor(Voice.seconds % 60)).padStart(2, "0")
            font.pixelSize: Theme.fontSizeSm
            font.features: { "tnum": 1 }
            secondary: true
        }
        // Transcribing (or the first use's model download).
        Row {
            visible: root.transcribing
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxProgressRing {
                anchors.verticalCenter: parent.verticalCenter
                size: Theme.sizeIconMd
                value: Voice.downloading ? Voice.downloadProgress : 0.3
                fillColor: Theme.textSecondary
                RotationAnimator on rotation {
                    running: (root.transcribing && !Voice.downloading) && Theme.ambient
                    from: 0; to: 360; duration: 900; loops: Animation.Infinite
                }
            }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: Voice.downloading
                      ? qsTr("Downloading the speech model… %1 %").arg(Math.round(Voice.downloadProgress * 100))
                      : qsTr("Transcribing…")
                font.pixelSize: Theme.fontSizeSm
                secondary: true
            }
        }
    }
}
