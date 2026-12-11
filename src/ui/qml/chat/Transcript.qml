import QtQuick
import QtQuick.Templates as T
import QtQuick.Layouts
import Skyrix

// Session transcript: user bubbles, assistant Markdown, collapsible thinking,
// tool rows, errors with Retry, notices. Sticks to the bottom while streaming
// unless the user scrolls up.
// Only the rows in view (and a little around it) exist: opening a long session builds a
// screenful, not the whole conversation, so switching sessions stays instant.
ListView {
    id: root
    // Rows kept made well beyond the view. With a small buffer a row of a very different
    // height at its edge changes the content height as it is made, which moves the view so
    // the row falls out again, and back: the view never finished laying out (the app hung on
    // opening some conversations).
    cacheBuffer: 4000
    property bool running: false
    property string status: ""
    // How long the model has owed an answer without sending anything (ms; 0 = it is
    // not the model's turn, e.g. a tool runs): said in the status line once it is long.
    property real quietFor: 0
    readonly property bool quiet: running && quietFor >= 20000
    function clock(ms) {
        const s = Math.floor(ms / 1000)
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
    }
    property bool canRetry: false
    // Someone else's conversation (a subagent being watched): no rewind, retry, reverts.
    property bool readOnly: false
    signal retryRequested()
    // The user confirmed going back to before message `seq`; `text` is that message.
    signal rewound(var message) // {text, attachments}

    property bool pinned: true
    readonly property real chatWidth: Math.min(width - 2 * Theme.spaceXl, Theme.sizeChatMaxWidth)
    readonly property real rowGap: Theme.spaceMd
    // Rows the user opened (thinking, output, a report): a row scrolled out of view is
    // destroyed and comes back with the state it had.
    property var openRows: ({})
    function wasOpen(index) { return openRows[index] === true }
    function remember(index, open) {
        if (open) openRows[index] = true
        else delete openRows[index]
    }

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    // A mouse drag selects text: the view itself is not dragged, so a selection over several
    // lines does not turn into scrolling. The wheel, the touchpad, a finger, the scroll bar
    // and autoscroll move it (below).
    interactive: false
    currentIndex: -1
    keyNavigationEnabled: false
    highlightFollowsCurrentItem: false

    property bool sticking: false
    function scrollToEnd() {
        if (sticking) return
        sticking = true
        positionViewAtEnd()
        sticking = false
    }
    // Lines an edit added and removed, "+12" in green and "−3" in red; "" for other text.
    function diffText(added, removed) {
        let out = []
        if (added > 0) out.push("<font color=\"" + Theme.success + "\">+" + added + "</font>")
        if (removed > 0) out.push("<font color=\"" + Theme.danger + "\">−" + removed + "</font>")
        return out.join(" ")
    }
    function diffOf(meta) {
        const m = /^\+(\d+) [−-](\d+)$/.exec(meta || "")
        return m ? diffText(Number(m[1]), Number(m[2])) : ""
    }
    onContentHeightChanged: if (pinned) scrollToEnd()
    onHeightChanged: if (pinned) scrollToEnd()
    onMovementEnded: pinned = atYEnd
    onFlickEnded: pinned = atYEnd
    onModelChanged: { openRows = ({}); pinned = true; scrollToEnd(); appear.restart() }
    // Another conversation fades in instead of replacing the last one in a single frame.
    NumberAnimation {
        id: appear
        target: root
        property: "opacity"
        from: 0
        to: 1
        duration: Theme.motionFast
        easing.type: Easing.OutCubic
    }
    // A bar to grab and drag; while held it lets go of the end, and sticks again if let go there.
    // Not attached (T.ScrollBar.vertical): an attached bar writes contentY back whenever its
    // size changes, and rows of different heights then change the size again while the view
    // lays them out, so some conversations never finished loading (the app hung). This one
    // only shows where the view is and moves it while it is dragged.
    SxScrollBar {
        id: vbar
        objectName: "transcriptScrollBar"
        parent: root
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        orientation: Qt.Vertical
        autoScroll: false // the transcript's own below, which also keeps `pinned` right
        size: root.visibleArea.heightRatio
        position: root.visibleArea.yPosition
        active: hovered || pressed || wheelGlide.running || root.autoScroller.active
        onPositionChanged: if (pressed) root.scrollTo(root.originY + position * root.contentHeight)
        onPressedChanged: root.pinned = pressed ? false : root.atYEnd
    }
    // Autoscroll with the wheel button; it lets go of the end while it runs and sticks again
    // if it stops there.
    readonly property SxAutoScroll autoScroller: SxAutoScroll {
        parent: root
        flickable: root
        onStarted: root.pinned = false
        onFinished: root.pinned = root.atYEnd
    }

    // Scrolling without dragging the view (it is not interactive, see above).
    readonly property real maxContentY: originY + Math.max(0, contentHeight - height)
    function scrollTo(y) {
        contentY = Math.max(originY, Math.min(maxContentY, y))
    }
    NumberAnimation {
        id: wheelGlide
        target: root
        property: "contentY"
        duration: Theme.motionFast
        easing.type: Easing.OutCubic
    }
    function scrollChatBy(dy, precise) {
        if (dy === 0) return
        const from = wheelGlide.running ? wheelGlide.to : root.contentY
        const to = Math.max(root.originY, Math.min(root.maxContentY, from + dy))
        wheelGlide.stop()
        if (precise) root.contentY = to
        else { wheelGlide.from = root.contentY; wheelGlide.to = to; wheelGlide.start() }
        root.pinned = to >= root.maxContentY - 1
    }
    // One wheel gesture scrolls one thing (SxNestedWheel): the conversation, or an opened
    // block that scrolls on its own (a thought, a command's output, code, a diff). The
    // gesture's owner is latched until the wheel rests for a moment.
    readonly property bool sxWheelRoot: true
    property QtObject wheelOwner: null
    function latchWheel(owner) {
        wheelOwner = owner
        wheelRest.restart()
    }
    // A step of a gesture: to its owner (the conversation when it started over it).
    function wheelScroll(dx, dy, precise) {
        // No owner yet, or a block that no longer scrolls (it shrank, it was closed).
        if (!wheelOwner || (wheelOwner !== root && !wheelOwner.enabled)) wheelOwner = root
        wheelRest.restart()
        if (wheelOwner !== root && wheelOwner.scrollBy(dx, dy, precise)) return
        if (wheelOwner !== root) return // a block at its end keeps the gesture
        scrollChatBy(dy, precise)
    }
    Timer {
        id: wheelRest
        interval: 500
        onTriggered: root.wheelOwner = null
    }
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedModifiers: Qt.NoModifier
        onWheel: (event) => {
            if (root.autoScroller.active) return
            // A touchpad reports pixels: follow them exactly; a wheel notch glides.
            const precise = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
            const notch = Qt.styleHints.wheelScrollLines * Theme.fontSizeLg * 2 / 120
            const dx = precise ? -event.pixelDelta.x : -event.angleDelta.x * notch
            const dy = precise ? -event.pixelDelta.y : -event.angleDelta.y * notch
            if (dx === 0 && dy === 0) return
            root.wheelScroll(dx, dy, precise)
        }
    }
    // A finger still drags the conversation.
    DragHandler {
        id: touchDrag
        acceptedDevices: PointerDevice.TouchScreen
        target: null
        xAxis.enabled: false
        property real startY: 0
        onActiveChanged: {
            if (active) { wheelGlide.stop(); startY = root.contentY; root.pinned = false }
            else root.pinned = root.atYEnd
        }
        onTranslationChanged: if (active) root.scrollTo(startY - translation.y)
    }

    // Copy a whole message, or what is selected in it (right-click on a message).
    SxMenu {
        id: messageMenu
        property string selection
        property string whole
        function ask(item, x, y, whole) {
            const focused = root.Window.activeFocusItem
            selection = focused && focused.selectedText !== undefined ? focused.selectedText : ""
            messageMenu.whole = whole
            popup(item, x, y)
        }
        SxMenuItem {
            text: qsTr("Copy")
            iconName: "copy"
            shortcutText: "Ctrl+C"
            enabled: messageMenu.selection.length > 0
            onTriggered: Markdown.copy(messageMenu.selection)
        }
        SxMenuItem {
            text: qsTr("Copy message")
            iconName: "copy"
            onTriggered: Markdown.copy(messageMenu.whole)
        }
    }

    // Right-click on a picture in a message: open it, or copy it for another app.
    SxMenu {
        id: imageMenu
        property Item target: null
        property Item copying: null
        function ask(item, at) {
            target = item
            popup(item, at.x, at.y)
        }
        SxMenuItem {
            text: qsTr("Open")
            iconName: "eye"
            onTriggered: if (imageMenu.target) Workspace.imageRequested(imageMenu.target.source, imageMenu.target.modelData.name)
        }
        SxMenuItem {
            text: qsTr("Copy image")
            iconName: "copy"
            onTriggered: {
                if (!imageMenu.target) return
                imageMenu.copying = imageMenu.target
                Attachments.copyImage(imageMenu.target.source)
            }
        }
    }
    Connections {
        target: Attachments
        function onImageCopied(ok) {
            if (imageMenu.copying && ok) imageMenu.copying.flashCopied()
            imageMenu.copying = null
        }
    }

    // Hover action beside a message: copies all of it and shows a check for a moment.
    component CopyMessageButton: SxIconButton {
        id: copyBtn
        property string message
        property bool copied: false
        iconName: copied ? "check" : "copy"
        size: Theme.sizeControlSm
        iconSize: Theme.sizeIconSm
        tooltip: copied ? qsTr("Copied") : qsTr("Copy message")
        onClicked: { Markdown.copy(message); copied = true; copiedReset.restart() }
        Timer { id: copiedReset; interval: 1500; onTriggered: copyBtn.copied = false }
    }

    header: Item { width: root.width; height: Theme.spaceXl }

    // Live state of the running agent, then the bottom margin.
    footer: Item {
        width: root.width
        height: (root.running ? root.rowGap + Theme.sizeControlSm : 0) + Theme.spaceXl
        Row {
            x: (root.width - root.chatWidth) / 2
            y: root.rowGap
            visible: root.running
            spacing: Theme.spaceSm
            height: Theme.sizeControlSm
            SxSignalDot { running: parent.visible; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, root.chatWidth - x)
                text: root.quiet ? qsTr("%1 · no response for %2").arg(root.status)
                                                                  .arg(root.clock(root.quietFor))
                                 : root.status
                maximumLineCount: 1
                color: root.quietFor >= 60000 && root.quiet ? Theme.warning : Theme.textSecondary
            }
        }
    }

    delegate: Item {
        id: row
        required property int index
        // Its row in the whole conversation (`index` counts only the rows that show).
        required property int sourceRow
        required property string kind
        required property string text
        required property bool streaming
        required property string title
        required property string meta
        required property string icon
        required property string command
        required property string label
        required property bool code
        required property bool failed
        required property bool joinPrev
        required property bool joinNext
        required property bool groupFirst
        required property bool groupHidden
        required property bool groupOpen
        required property string summary
        required property int added
        required property int removed
        required property int groupFailed
        required property string link
        required property var patch
        readonly property bool isLast: index === root.count - 1
        // A row of a folded run of work; a watched subagent's changes are its session's.
        readonly property bool shown: !groupHidden && !(root.readOnly && kind === "changes")
        // The gap above, as between the children of a column (a hidden row takes none).
        readonly property real gap: index > 0 ? root.rowGap : 0
        // Full width: the view puts its rows at x 0 again when it lays them out, so the
        // column is centred inside the row, not by moving the row.
        width: root.width
        height: shown ? gap + body.height : 0
        visible: shown
        Loader {
            id: body
            // The row's data for the loaded item (`parent.row`).
            readonly property var row: row
            x: Math.round((root.width - root.chatWidth) / 2)
            y: row.gap
            width: root.chatWidth
            active: row.shown // a folded row costs nothing until its run opens
            sourceComponent: row.kind === "user" ? userMsg
                           : row.kind === "assistant" ? agentMsg
                           : row.kind === "thinking" ? thinkingMsg
                           : row.kind === "tool" ? toolRow
                           : row.kind === "error" ? errorBox
                           : row.kind === "changes" ? changesCard
                           : row.kind === "compact" ? compactRow
                           : row.kind === "relay" ? (row.icon === "agent" ? reportMsg : relayMsg)
                           : noticeRow
        }
    }

    Component {
        id: userMsg
        Item {
            id: u
            readonly property var d: parent ? parent.row : null
            // Attached @mentions: "path<TAB>lines<TAB>kind<TAB>note" per line.
            // Attached pictures and files: "path<TAB><TAB>image|attachment<TAB><TAB>name".
            readonly property var all: u.d && u.d.meta.length > 0
                ? u.d.meta.split("\n").map(l => { const f = l.split("\t"); return { path: f[0], lines: f[1] || "", kind: f[2] || "file", isDir: f[2] === "dir", note: f[3] || "", name: f[4] || "" } })
                : []
            readonly property var chips: all.filter(c => c.kind !== "image")
            readonly property var pictures: all.filter(c => c.kind === "image")
            readonly property bool hasText: u.d ? u.d.text.length > 0 : false
            // The text with the attached mentions in the accent colour (rich text, so it can
            // be selected like the agent's messages and still carry the line spacing).
            readonly property string richText: {
                if (!u.d) return ""
                const esc = (t) => t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
                let out = esc(u.d.text)
                for (const c of u.chips.filter(c => c.kind !== "attachment")) {
                    const plain = "@" + c.path, quoted = "@\"" + c.path + "\""
                    const range = c.lines.length > 0 ? ":" + c.lines : ""
                    for (const tok of [quoted + range, plain + range]) {
                        const t = esc(tok)
                        out = out.split(t).join("<font color=\"" + Theme.accent + "\">" + t + "</font>")
                    }
                }
                return out.replace(/\n/g, "<br>")
            }
            implicitHeight: (pictures.length > 0 ? pictureFlow.height + (hasText ? Theme.spaceXs : 0) : 0)
                            + (hasText ? bubble.height : 0) + (chips.length > 0 ? chipFlow.height + Theme.spaceXs : 0)
            HoverHandler { id: userHover }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (point) => {
                    // On a picture: its own menu (Open, Copy image).
                    const inPics = pictureFlow.mapFromItem(u, point.position.x, point.position.y)
                    const pic = pictureFlow.visible ? pictureFlow.childAt(inPics.x, inPics.y) : null
                    if (pic && pic.modelData !== undefined) imageMenu.ask(pic, pic.mapFromItem(u, point.position.x, point.position.y))
                    else messageMenu.ask(u, point.position.x, point.position.y, u.d ? u.d.text : "")
                }
            }
            readonly property bool actionsShown: userHover.hovered || rewindBtn.hovered || copyUserBtn.hovered
            // Copy the whole message, left of the bubble (left of Rewind when that shows).
            CopyMessageButton {
                id: copyUserBtn
                anchors.right: rewindBtn.visible ? rewindBtn.left : bubble.left
                anchors.rightMargin: rewindBtn.visible ? 0 : Theme.spaceXs
                anchors.verticalCenter: rewindBtn.verticalCenter
                visible: u.hasText && (u.actionsShown || copied)
                message: u.d ? u.d.text : ""
            }
            // Rewind: go back to before this message (files and conversation).
            SxIconButton {
                id: rewindBtn
                anchors.right: bubble.left
                anchors.rightMargin: Theme.spaceXs
                anchors.verticalCenter: u.hasText ? bubble.verticalCenter : pictureFlow.verticalCenter
                visible: u.actionsShown && !root.running && !root.readOnly && u.d && Number(u.d.title) > 0
                iconName: "rotate-ccw"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: qsTr("Rewind to here")
                onClicked: rewindDialog.ask(Number(u.d.title))
            }
            // The user's turn: a quiet tonal bubble, no frame, the corner by the edge it
            // comes from tighter. Line spacing only for several lines, so one short line
            // sits in the middle of a compact pill.
            // Pictures above the text, right-aligned like the bubble.
            Flow {
                id: pictureFlow
                visible: u.pictures.length > 0
                anchors.right: parent.right
                width: parent.width * 0.75
                height: visible ? implicitHeight : 0
                layoutDirection: Qt.RightToLeft
                spacing: Theme.spaceXs
                Repeater {
                    model: u.pictures.slice().reverse()
                    delegate: SxRoundedImage {
                        id: pic
                        required property var modelData
                        readonly property real aspect: sourceSize.height > 0 ? sourceSize.width / sourceSize.height : 1
                        // A small preview beside the text, never half the screen; a click shows it whole.
                        readonly property real baseHeight: u.pictures.length === 1 ? Theme.sizeMessageImage : Theme.sizeMessageImage * 0.7
                        readonly property real maxWidth: Math.min(Theme.sizeMessageImageMaxWidth, pictureFlow.width)
                        width: Math.max(baseHeight * 0.5, Math.min(baseHeight * aspect, maxWidth))
                        // A wide screenshot gets lower instead of being cut to a strip.
                        height: Math.max(Theme.sizeMessageImage * 0.4, Math.min(baseHeight, width / aspect))
                        source: Attachments.fileUrl(modelData.path)
                        background: Theme.bgApp
                        HoverHandler { id: picHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Workspace.imageRequested(pic.source, pic.modelData.name) }
                        SxToolTip { visible: picHover.hovered && !imageMenu.opened; text: pic.modelData.name }
                        // Copied: a check on the picture for a moment.
                        property bool copied: false
                        Timer { id: copiedTimer; interval: 1200; onTriggered: pic.copied = false }
                        function flashCopied() { copied = true; copiedTimer.restart() }
                        Rectangle {
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.spaceXs
                            width: Theme.sizeControlSm
                            height: width
                            radius: width / 2
                            color: Theme.bgElevated
                            border.width: 1
                            border.color: Theme.border
                            opacity: pic.copied ? 1 : 0
                            Behavior on opacity { enabled: !Theme.reduceMotion; NumberAnimation { duration: Theme.motionFast } }
                            SxIcon { anchors.centerIn: parent; name: "check"; size: Theme.sizeIconSm; color: Theme.textPrimary }
                        }
                    }
                }
            }
            Rectangle {
                id: bubble
                visible: u.hasText
                anchors.top: pictureFlow.visible ? pictureFlow.bottom : parent.top
                anchors.topMargin: pictureFlow.visible ? Theme.spaceXs : 0
                anchors.right: parent.right
                // At least as wide as one line is tall: a single character is a round pill.
                width: Math.max(Math.ceil(lineMetrics.height) + 2 * (Theme.spaceSm + 1), Math.min(parent.width * 0.75, Math.ceil(txt.implicitWidth) + 2 * Theme.spaceMd + 2))
                FontMetrics { id: lineMetrics; font: txt.font }
                height: Math.ceil(txt.implicitHeight) + 2 * (Theme.spaceSm + 1)
                radius: Theme.radiusXl
                bottomRightRadius: Theme.radiusSm
                color: Theme.bgHover
                border.width: Theme.mode === "highContrast" ? 1 : 0
                border.color: Theme.border
                // Selectable like the agent's messages (drag, double-click, Ctrl+C).
                TextEdit {
                    id: txt
                    // Several lines (a break, or longer than the bubble): from the text and the width,
                    // not lineCount, which itself depends on the line height.
                    readonly property bool multiLine: (u.d && u.d.text.indexOf("\n") >= 0) || implicitWidth > width + 0.5
                    x: Theme.spaceMd + 1
                    y: Theme.spaceSm + 1
                    width: parent.width - 2 * (Theme.spaceMd + 1)
                    text: "<div style=\"white-space:pre-wrap;" + (multiLine ? " line-height:120%;" : "") + "\">"
                          + u.richText + "</div>"
                    textFormat: TextEdit.RichText
                    wrapMode: TextEdit.Wrap
                    readOnly: true
                    selectByMouse: true
                    persistentSelection: false
                    renderType: TextEdit.NativeRendering
                    font.family: Theme.fontUiResolved
                    font.pixelSize: Theme.fontSizeLg
                    color: Theme.textPrimary
                    selectionColor: Theme.accentMuted
                    selectedTextColor: Theme.textPrimary
                    HoverHandler { cursorShape: Qt.IBeamCursor }
                }
            }
            Flow {
                id: chipFlow
                visible: u.chips.length > 0
                anchors.top: u.hasText ? bubble.bottom : pictureFlow.bottom
                anchors.topMargin: Theme.spaceXs
                anchors.right: parent.right
                width: parent.width * 0.8
                layoutDirection: Qt.RightToLeft
                spacing: Theme.spaceXs
                Repeater {
                    model: u.chips.slice().reverse() // right to left: keep the order of the text
                    delegate: T.AbstractButton {
                        id: chip
                        required property var modelData
                        readonly property bool copy: modelData.kind === "attachment" // a file's copy, not a project file
                        readonly property string name: copy && modelData.name.length > 0 ? modelData.name
                                                     : modelData.path.substring(modelData.path.lastIndexOf("/") + 1)
                        implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceSm
                        implicitHeight: Theme.sizeControlSm
                        hoverEnabled: true
                        enabled: !modelData.isDir && !copy
                        onClicked: Workspace.openFile(modelData.path)
                        contentItem: Item {
                            Row {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: Theme.spaceXs + 1
                                SxIcon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: chip.modelData.isDir ? "folder" : chip.copy ? "file-text" : "file"
                                    size: 12
                                    color: Theme.textMuted
                                }
                                SxLabel {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: chip.name + (chip.modelData.lines.length > 0 ? ":" + chip.modelData.lines : "")
                                    font.pixelSize: Theme.fontSizeSm
                                    color: chip.hovered ? Theme.textPrimary : chip.modelData.note.length > 0 ? Theme.textMuted : Theme.textSecondary
                                }
                            }
                        }
                        background: Rectangle {
                            radius: Theme.radiusSm
                            color: chip.hovered ? Theme.bgHover : "transparent"
                            border.width: 1
                            border.color: Theme.border
                        }
                        SxToolTip {
                            visible: chip.hovered
                            text: (chip.copy ? chip.name : chip.modelData.path) + (chip.modelData.note.length > 0 ? " — " + chip.modelData.note : "")
                        }
                    }
                }
            }
        }
    }

    Component {
        id: changesCard
        ChangesCard { turnSeq: parent && parent.row ? Number(parent.row.title) : 0 }
    }

    Component {
        id: agentMsg
        Item {
            id: a
            readonly property var d: parent ? parent.row : null
            readonly property string text: d ? d.text : ""
            implicitHeight: md.implicitHeight
            HoverHandler { id: agentHover }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: (point) => messageMenu.ask(a, point.position.x, point.position.y, a.text)
            }
            MarkdownView {
                id: md
                width: parent.width
                markdown: a.text
            }
            // Copy the whole message (its Markdown), in the margin left of its first line;
            // not while it is still being written.
            CopyMessageButton {
                // As far out as the margin allows (a narrow window has little of it).
                x: -Math.min(width + Theme.spaceXs, a.parent ? a.parent.x : width)
                y: Math.max(0, Math.round((Theme.fontSizeLg * 1.5 - height) / 2))
                visible: a.d && !a.d.streaming && a.text.length > 0 && (agentHover.hovered || hovered || copied)
                message: a.text
            }
        }
    }

    // The agent's work between its messages (thinking, tool calls) reads as one thread:
    // a hairline through small nodes, like the sessions hanging off a project in the
    // sidebar. Each row says what was done in words, then what it was done to; a running
    // call is the signal dot on the thread. No boxes: output opens below, on the thread.
    component WorkRail: Item {
        id: rail
        property bool joinPrev: false
        property bool joinNext: false
        property string iconName: ""
        property color iconColor: Theme.textMuted
        property bool live: false
        property real reach: height // where the thread ends below (the next row's top)
        readonly property real node: Theme.sizeControlMd / 2 // centre of the node
        readonly property real lineX: Math.floor(width / 2)
        readonly property real gap: Theme.sizeIconSm / 2 + Theme.spaceXxs + 1
        width: Theme.sizeControlSm
        Rectangle {
            visible: rail.joinPrev
            x: rail.lineX
            width: 1
            height: Math.max(0, rail.node - rail.gap)
            color: Theme.borderStrong
        }
        Rectangle {
            visible: rail.joinNext
            x: rail.lineX
            y: rail.node + rail.gap
            width: 1
            height: Math.max(0, rail.reach - y)
            color: Theme.borderStrong
        }
        SxIcon {
            visible: !rail.live
            x: Math.round((rail.width - size) / 2)
            y: Math.round(rail.node - size / 2)
            name: rail.iconName
            size: Theme.sizeIconSm
            color: rail.iconColor
        }
        SxSignalDot {
            visible: rail.live
            running: rail.live
            size: 8
            x: Math.round((rail.width - size) / 2)
            y: Math.round(rail.node - size / 2)
        }
    }

    // Output of a call / text of a thought, opened below its row, on the thread.
    component WorkDetail: Rectangle {
        id: detail
        property string text
        property bool code: true
        property bool markdown: false // a subagent's finished report: headings, bold, lists
        // Still streaming (thinking): the end stays in view until the user scrolls up, and
        // the button below brings it back and follows again.
        property bool follow: false
        property bool stuck: true
        property bool endButton: false
        readonly property real bodyHeight: markdown ? detailMd.implicitHeight : detailText.implicitHeight
        radius: Theme.radiusSm
        color: code ? Theme.codeBg : "transparent"
        implicitHeight: Math.min(bodyHeight + (code ? 2 * Theme.spaceSm : 0), 280)
        Flickable {
            id: detailFlick
            anchors.fill: parent
            anchors.margins: parent.code ? Theme.spaceSm : 0
            contentHeight: detail.bodyHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            readonly property real endY: Math.max(0, contentHeight - height)
            readonly property bool atEnd: contentY >= endY - 2
            property bool placing: false
            function toEnd() {
                placing = true
                contentY = Math.max(0, contentHeight - height)
                placing = false
            }
            onContentHeightChanged: if (detail.follow && detail.stuck) toEnd()
            onHeightChanged: if (detail.follow && detail.stuck) toEnd()
            // Only the user moves it otherwise: up lets go of the end, back down holds it.
            onContentYChanged: if (!placing) detail.stuck = atEnd
            SxNestedWheel { flickable: detailFlick }
            SxLabel {
                id: detailText
                visible: !detail.markdown
                width: parent.width - Theme.spaceMd // room for the scroll bar
                text: detail.markdown ? "" : detail.text
                textFormat: Text.PlainText
                mono: detail.code
                font.pixelSize: detail.code ? Theme.fontSizeSm : Theme.fontSizeMd
                wrapMode: detail.code ? Text.WrapAnywhere : Text.Wrap
                elide: Text.ElideNone
                lineHeight: detail.code ? 1.0 : 1.45
                muted: !detail.code
                secondary: detail.code
            }
            MarkdownView {
                id: detailMd
                visible: detail.markdown
                width: parent.width - Theme.spaceMd
                markdown: detail.markdown ? detail.text : ""
                fontSize: Theme.fontSizeMd
                textColor: Theme.textSecondary
            }
        }
        // Text scrolled past an edge fades out there instead of being cut.
        Rectangle {
            x: detailFlick.x
            y: detailFlick.y
            width: detailFlick.width
            height: Theme.spaceLg
            visible: detailFlick.contentY > 1
            gradient: Gradient {
                GradientStop { position: 0; color: detail.code ? Theme.codeBg : Theme.bgApp }
                GradientStop { position: 1; color: Qt.alpha(detail.code ? Theme.codeBg : Theme.bgApp, 0) }
            }
        }
        Rectangle {
            x: detailFlick.x
            y: detailFlick.y + detailFlick.height - height
            width: detailFlick.width
            height: Theme.spaceLg
            visible: detailFlick.endY > 0 && !detailFlick.atEnd
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.alpha(detail.code ? Theme.codeBg : Theme.bgApp, 0) }
                GradientStop { position: 1; color: detail.code ? Theme.codeBg : Theme.bgApp }
            }
        }
        // Where in the block the view is; it can be dragged. Not attached to the Flickable:
        // it would write contentY back and let go of the end while the text streams.
        SxScrollBar {
            parent: detail
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spaceXxs
            // Ends above the "to the end" button when it shows.
            anchors.bottomMargin: toEndButton.visible ? toEndButton.height + 2 * Theme.spaceXs : Theme.spaceXxs
            orientation: Qt.Vertical
            autoScroll: false
            size: detailFlick.visibleArea.heightRatio
            position: detailFlick.visibleArea.yPosition
            active: hovered || pressed || (root.wheelOwner !== null && root.wheelOwner.flickable === detailFlick)
            onPositionChanged: if (pressed) detailFlick.contentY = Math.max(0, Math.min(detailFlick.endY, position * detailFlick.contentHeight))
        }
        // Back to the end (and following it again while it streams).
        Rectangle {
            id: toEndButton
            objectName: "detailToEnd"
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spaceXs
            width: Theme.sizeControlSm
            height: Theme.sizeControlSm
            radius: Theme.radiusSm
            color: Theme.bgElevated
            border.width: 1
            border.color: Theme.border
            visible: opacity > 0
            opacity: detail.endButton && detailFlick.endY > 0 && !detailFlick.atEnd ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
            SxIconButton {
                anchors.fill: parent
                iconName: "chevron-down"
                size: Theme.sizeControlSm
                iconSize: Theme.sizeIconSm
                tooltip: detail.follow ? qsTr("Jump to the end and follow") : qsTr("Jump to the end")
                onClicked: { detail.stuck = true; detailFlick.toEnd() }
            }
        }
    }

    // The summary line of a folded run of work ("Read 3 files, ran 2 commands  +12 −3"):
    // once a message follows the run it folds into this line; a click opens it again.
    component RunHead: MouseArea {
        id: rh
        property var d: null
        readonly property bool open: d ? d.groupOpen : false
        height: Theme.sizeControlMd
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.model.toggleGroup(rh.d.sourceRow)
        Rectangle {
            anchors.fill: parent
            radius: Theme.radiusSm
            color: rh.containsMouse ? Theme.bgHover : "transparent"
        }
        WorkRail {
            height: parent.height
            joinNext: rh.open
            iconName: rh.open ? "chevron-down" : "chevron-right"
            iconColor: rh.containsMouse ? Theme.textSecondary : Theme.textMuted
        }
        Row {
            x: Theme.sizeControlSm + Theme.spaceXs
            width: parent.width - x - Theme.spaceSm
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spaceSm
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, parent.width - rhDiff.width - rhFailed.width - 2 * parent.spacing)
                text: rh.d ? rh.d.summary : ""
                color: rh.containsMouse ? Theme.textPrimary : Theme.textSecondary
                elide: Text.ElideRight
            }
            SxLabel {
                id: rhDiff
                anchors.verticalCenter: parent.verticalCenter
                visible: text.length > 0
                width: visible ? implicitWidth : 0
                text: rh.d ? root.diffText(rh.d.added, rh.d.removed) : ""
                textFormat: Text.StyledText
                font.pixelSize: Theme.fontSizeSm
                font.features: { "tnum": 1 }
            }
            SxLabel {
                id: rhFailed
                anchors.verticalCenter: parent.verticalCenter
                visible: rh.d ? rh.d.groupFailed > 0 : false
                width: visible ? implicitWidth : 0
                text: !rh.d ? "" : qsTr("%n failed", "", rh.d.groupFailed || 0)
                font.pixelSize: Theme.fontSizeSm
                color: Theme.danger
            }
        }
    }

    Component {
        id: thinkingMsg
        Item {
            id: th
            readonly property var d: parent ? parent.row : null
            readonly property bool live: d ? d.streaming : false
            readonly property bool hasText: d ? d.text.length > 0 : false
            property bool open: false
            Component.onCompleted: if (th.d) th.open = root.wasOpen(th.d.sourceRow)
            onOpenChanged: if (th.d) root.remember(th.d.sourceRow, th.open)
            readonly property real bodyHeight: thHead.height + (open && hasText ? (thDetail.active ? thDetail.height : 0) + Theme.spaceXs : 0)
            readonly property bool hasHead: d ? d.groupFirst : false
            readonly property bool collapsed: hasHead && !d.groupOpen
            readonly property real headH: hasHead ? Theme.sizeControlMd : 0
            readonly property real fullHeight: headH + (collapsed ? 0 : bodyHeight)
            // Joined to the next row of work: no gap, the thread runs on.
            implicitHeight: fullHeight - (d && d.joinNext && !collapsed ? root.rowGap : 0)

            // Folded run: its summary on top, the rows below it while open.
            RunHead { d: th.d; visible: th.hasHead; width: parent.width }
            Item {
                y: th.headH
                width: parent.width
                height: th.bodyHeight
                visible: !th.collapsed
                WorkRail {
                    height: th.bodyHeight
                    joinPrev: th.d ? th.d.joinPrev || th.hasHead : false
                    joinNext: th.d ? th.d.joinNext : false
                    iconName: "sparkle"
                    iconColor: thHead.containsMouse ? Theme.textSecondary : Theme.textMuted
                }
                MouseArea {
                    id: thHead
                    width: parent.width
                    z: -1 // under the rail: the hover spans the whole row
                    height: Theme.sizeControlMd
                    enabled: th.hasText
                    hoverEnabled: true
                    cursorShape: th.hasText ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: th.open = !th.open
                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusSm
                        color: thHead.containsMouse ? Theme.bgHover : "transparent"
                    }
                    SxLabel {
                        x: Theme.sizeControlSm + Theme.spaceXs
                        anchors.verticalCenter: parent.verticalCenter
                        text: th.live ? qsTr("Thinking…") : qsTr("Thought")
                        color: thHead.containsMouse ? Theme.textSecondary : Theme.textMuted
                    }
                    SxIcon {
                        visible: th.hasText && (thHead.containsMouse || th.open)
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spaceSm
                        anchors.verticalCenter: parent.verticalCenter
                        name: th.open ? "chevron-down" : "chevron-right"
                        size: Theme.sizeIconSm
                        color: Theme.textMuted
                    }
                }
                // Made only once it is opened: a long thought laid out behind every closed row
                // would make each switch to the conversation wait for all of them.
                Loader {
                    id: thDetail
                    active: th.open && th.hasText
                    visible: active
                    x: Theme.sizeControlSm + Theme.spaceXs
                    y: thHead.height + Theme.spaceXs
                    width: parent.width - x
                    sourceComponent: WorkDetail {
                        code: false
                        follow: th.live
                        endButton: true
                        text: th.d ? th.d.text : ""
                    }
                }
            }
        }
    }

    Component {
        id: toolRow
        // One tool call: what was done (label), to what (target), and only the status that
        // says something (+12 −3, 184 lines, exit 1); click opens its output.
        Item {
            id: t
            readonly property var d: parent ? parent.row : null
            readonly property bool live: d ? d.streaming : false
            // A file edit opens as its code, anything else as its output.
            readonly property bool hasPatch: d && d.patch ? d.patch.length > 0 : false
            readonly property bool hasOutput: d ? d.text.length > 0 || hasPatch : false
            readonly property real outHeight: hasPatch ? patch.height : out.active ? out.height : 0
            readonly property bool failed: d ? d.failed || (d.meta.indexOf("exit ") === 0 && d.meta !== "exit 0") : false
            // "done" (older sessions) and "exit 0" are the normal case: nothing to say.
            readonly property string status: d && d.meta !== "done" && d.meta !== "exit 0" ? d.meta : ""
            readonly property bool sentence: d ? d.label.length === 0 : false
            property bool open: false
            Component.onCompleted: if (t.d) t.open = root.wasOpen(t.d.sourceRow)
            onOpenChanged: if (t.d) root.remember(t.d.sourceRow, t.open)
            readonly property real bodyHeight: head.height + (open && hasOutput ? outHeight + Theme.spaceXs : 0)
            readonly property bool hasHead: d ? d.groupFirst : false
            readonly property bool collapsed: hasHead && !d.groupOpen
            readonly property real headH: hasHead ? Theme.sizeControlMd : 0
            readonly property real fullHeight: headH + (collapsed ? 0 : bodyHeight)
            implicitHeight: fullHeight - (d && d.joinNext && !collapsed ? root.rowGap : 0)

            // Folded run: its summary on top, the rows below it while open.
            RunHead { d: t.d; visible: t.hasHead; width: parent.width }
            Item {
                y: t.headH
                width: parent.width
                height: t.bodyHeight
                visible: !t.collapsed
                WorkRail {
                    height: t.bodyHeight
                    joinPrev: t.d ? t.d.joinPrev || t.hasHead : false
                    joinNext: t.d ? t.d.joinNext : false
                    live: t.live
                    iconName: t.d && t.d.icon ? t.d.icon : "terminal"
                    iconColor: t.failed ? Theme.danger : head.containsMouse ? Theme.textSecondary : Theme.textMuted
                }
                MouseArea {
                    id: head
                    width: parent.width
                    z: -1 // under the rail: the hover spans the whole row
                    height: Theme.sizeControlMd
                    enabled: t.hasOutput
                    hoverEnabled: true
                    cursorShape: t.hasOutput ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: t.open = !t.open
                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusSm
                        color: head.containsMouse && t.hasOutput ? Theme.bgHover : "transparent"
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.sizeControlSm + Theme.spaceXs
                        anchors.rightMargin: Theme.spaceSm
                        spacing: Theme.spaceSm
                        SxLabel {
                            // The action in words; a tool whose title is a sentence shows only that.
                            text: t.d ? (t.sentence ? t.d.title : t.d.label) : ""
                            color: t.live ? Theme.textPrimary : Theme.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: t.sentence
                            Layout.maximumWidth: t.sentence ? -1 : head.width * 0.45
                        }
                        SxLabel {
                            visible: !t.sentence && text.length > 0
                            text: t.d ? t.d.title : ""
                            mono: t.d ? t.d.code : false
                            font.pixelSize: t.d && t.d.code ? Theme.fontSizeSm : Theme.fontSizeMd
                            color: Theme.textMuted
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                        Item { visible: !t.sentence && (!t.d || t.d.title.length === 0); Layout.fillWidth: true }
                        // A subagent's call: watch what it does, live or afterwards.
                        SxIconButton {
                            objectName: "watchAgentButton"
                            visible: t.d && t.d.link.length > 0 && !root.readOnly
                            opacity: t.live || head.containsMouse || hovered ? 1 : 0
                            enabled: opacity > 0
                            iconName: "eye"
                            size: Theme.sizeControlSm - 2
                            iconSize: Theme.sizeIconSm - 1
                            tooltip: t.live ? qsTr("Watch the subagent") : qsTr("Open the subagent's conversation")
                            onClicked: Sessions.watchAgent(t.d.link)
                        }
                        // A shell command: run it again in the terminal, by hand.
                        SxIconButton {
                            visible: t.d && t.d.command.length > 0 && !t.live
                            opacity: head.containsMouse || hovered ? 1 : 0
                            enabled: opacity > 0
                            iconName: "play"
                            size: Theme.sizeControlSm - 2
                            iconSize: Theme.sizeIconSm - 1
                            tooltip: qsTr("Run in terminal")
                            onClicked: Workspace.runInTerminal(t.d.command)
                        }
                        SxLabel {
                            visible: !t.live && t.status.length > 0
                            readonly property string diff: root.diffOf(t.status)
                            text: diff.length > 0 ? diff : t.status
                            textFormat: diff.length > 0 ? Text.StyledText : Text.PlainText
                            font.pixelSize: Theme.fontSizeSm
                            font.features: { "tnum": 1 }
                            color: t.failed ? Theme.danger : Theme.textMuted
                        }
                        SxIcon {
                            visible: t.hasOutput
                            opacity: head.containsMouse || t.open ? 1 : 0
                            name: t.open ? "chevron-down" : "chevron-right"
                            size: Theme.sizeIconSm
                            color: Theme.textMuted
                        }
                    }
                }
                // Made only once it is opened (as a thought's text above).
                Loader {
                    id: out
                    active: t.open && t.hasOutput && !t.hasPatch
                    visible: active
                    x: Theme.sizeControlSm + Theme.spaceXs
                    y: head.height + Theme.spaceXs
                    width: parent.width - x
                    sourceComponent: WorkDetail {
                        code: !(t.d && t.d.icon === "bot") // a subagent's report is prose
                        markdown: !code && !t.live // its steps while it works, then the report
                        // A running command's output comes in live: it keeps to the newest line,
                        // like a terminal, until scrolled up (the button goes back to the end).
                        follow: t.live
                        endButton: true
                        text: t.d ? t.d.text : ""
                    }
                }
                Loader {
                    id: patch
                    active: t.open && t.hasPatch
                    x: out.x
                    y: out.y
                    width: out.width
                    height: item ? item.implicitHeight : 0
                    sourceComponent: PatchView {
                        patch: t.d ? t.d.patch : []
                        path: t.d ? t.d.title : ""
                    }
                }
            }
        }
    }

    Component {
        id: errorBox
        Rectangle {
            id: e
            readonly property var d: parent ? parent.row : null
            readonly property bool canRetry: d ? d.isLast && root.canRetry : false
            implicitHeight: row.implicitHeight + 2 * Theme.spaceMd
            radius: Theme.radiusMd
            color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.07)
            border.width: 1
            border.color: Qt.rgba(Theme.danger.r, Theme.danger.g, Theme.danger.b, 0.35)
            RowLayout {
                id: row
                anchors.fill: parent
                anchors.margins: Theme.spaceMd
                spacing: Theme.spaceMd
                SxIcon {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 1
                    name: "alert"
                    size: Theme.sizeIconMd
                    color: Theme.danger
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceXxs
                    SxLabel {
                        Layout.fillWidth: true
                        text: e.d ? e.d.title : ""
                        font.weight: Theme.fontWeightMedium
                    }
                    MarkdownView {
                        Layout.fillWidth: true
                        markdown: e.d ? e.d.text : ""
                        fontSize: Theme.fontSizeMd
                        textColor: Theme.textSecondary
                    }
                }
                SxButton {
                    Layout.alignment: Qt.AlignTop
                    visible: e.canRetry && !root.readOnly
                    text: qsTr("Retry")
                    iconName: "refresh"
                    onClicked: root.retryRequested()
                }
            }
        }
    }

    Component {
        id: noticeRow
        Item {
            id: nr
            readonly property var d: parent ? parent.row : null
            readonly property string full: nr.d ? nr.d.text : ""
            // A background task that ended: its icon, what happened, the task in one line.
            readonly property bool task: nr.d ? nr.d.icon === "background" : false
            readonly property bool failed: nr.d ? nr.d.failed : false
            // A task is a step of the agent's work: on the thread, and folded with the run.
            readonly property bool hasHead: nr.task && nr.d.groupFirst
            readonly property bool collapsed: hasHead && !nr.d.groupOpen
            readonly property real headH: hasHead ? Theme.sizeControlMd : 0
            readonly property real lineH: nr.task ? Theme.sizeControlMd : Theme.sizeControlSm
            readonly property real fullHeight: headH + (collapsed ? 0 : lineH)
            implicitHeight: fullHeight - (nr.task && nr.d.joinNext && !collapsed ? root.rowGap : 0)
            RunHead { d: nr.d; visible: nr.hasHead; width: parent.width }
            // Always one line in its row height: a longer notice is cut and shown whole on hover.
            // A task's icon is a node of the work thread, its text where a tool row's starts.
            Item {
                id: noticeBody
                y: nr.headH
                width: parent.width
                height: nr.lineH
                visible: !nr.collapsed
                WorkRail {
                    visible: nr.task
                    height: parent.height
                    joinPrev: nr.task && (nr.d.joinPrev || nr.hasHead)
                    joinNext: nr.task && nr.d.joinNext
                    iconName: nr.failed ? "alert" : "activity"
                    iconColor: nr.failed ? Theme.danger : Theme.textMuted
                }
                Row {
                    id: noticeLine
                    x: nr.task ? Theme.sizeControlSm + Theme.spaceXs : 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: nr.width - x
                    spacing: Theme.spaceSm
                    SxLabel {
                        id: noticeLabel
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, noticeLine.width)
                        // A task: what it is, then how it ended in one word; the command after.
                        text: nr.task ? qsTr("Background task") : nr.full.split("\n")[0]
                        maximumLineCount: 1
                        color: nr.task ? Theme.textSecondary : Theme.textMuted
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxLabel {
                        visible: nr.task
                        anchors.verticalCenter: parent.verticalCenter
                        text: nr.failed ? qsTr("failed") : qsTr("succeeded")
                        color: nr.failed ? Theme.danger : Theme.success
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxLabel {
                        id: noticeTask
                        visible: nr.task && text.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(0, Math.min(implicitWidth, noticeLine.width - x))
                        text: nr.task ? nr.d.meta : ""
                        maximumLineCount: 1
                        mono: true
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                        elide: Text.ElideMiddle
                    }
                }
                HoverHandler {
                    id: noticeHover
                    enabled: noticeLabel.truncated || noticeTask.truncated || nr.full.includes("\n")
                }
                SxToolTip { visible: noticeHover.hovered; text: nr.full.length > 600 ? nr.full.slice(0, 600) + "…" : nr.full }
            }
        }
    }

    // A background subagent's report as the main agent got it: one quiet line (who, the
    // task, how it ended); the report opens below as Markdown.
    Component {
        id: reportMsg
        Column {
            id: rp
            readonly property var d: parent ? parent.row : null
            // "Subagent a1 (explore, "Task") finished:" and the report, as the model reads it.
            readonly property var parts: {
                const t = rp.d ? rp.d.text : ""
                const m = /^Subagent (\S+) \((.+?), "(.*)"\) (\w+):\n\n([\s\S]*)$/.exec(t)
                return m ? { handle: m[1], agent: m[2], title: m[3], state: m[4], body: m[5] }
                         : { handle: "", agent: "", title: qsTr("Subagent report"), state: "", body: t }
            }
            readonly property bool good: parts.state === "finished" || parts.state === ""
            property bool open: false
            Component.onCompleted: if (rp.d) rp.open = root.wasOpen(rp.d.sourceRow)
            onOpenChanged: if (rp.d) root.remember(rp.d.sourceRow, rp.open)
            spacing: Theme.spaceXs
            MouseArea {
                id: rpHead
                width: parent.width
                height: Theme.sizeControlMd
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: rp.open = !rp.open
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusSm
                    color: rpHead.containsMouse ? Theme.bgHover : "transparent"
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spaceXs
                    anchors.rightMargin: Theme.spaceSm
                    spacing: Theme.spaceSm
                    SxIcon {
                        Layout.alignment: Qt.AlignVCenter
                        name: rp.good ? "bot" : "x"
                        size: Theme.sizeIconSm
                        color: rp.good ? Theme.textMuted : Theme.danger
                    }
                    SxLabel {
                        Layout.alignment: Qt.AlignVCenter
                        text: rp.good ? qsTr("Report") : rp.parts.state === "stopped" ? qsTr("Stopped") : qsTr("Ended early")
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Theme.fontWeightMedium
                    }
                    SxLabel {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.fillWidth: true
                        text: rp.parts.title
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontSizeSm
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        Layout.alignment: Qt.AlignVCenter
                        visible: rp.parts.handle.length > 0
                        text: rp.parts.handle + " · " + rp.parts.agent
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxIcon {
                        Layout.alignment: Qt.AlignVCenter
                        name: rp.open ? "chevron-down" : "chevron-right"
                        size: Theme.sizeIconSm
                        color: Theme.textMuted
                    }
                }
            }
            Item {
                visible: rp.open
                width: parent.width
                height: rpBody.implicitHeight + Theme.spaceSm
                Rectangle {
                    x: Math.floor(Theme.spaceXs + Theme.sizeIconSm / 2)
                    width: 1
                    height: parent.height - Theme.spaceSm
                    color: Theme.borderStrong
                }
                MarkdownView {
                    id: rpBody
                    x: Theme.spaceXs + Theme.sizeIconSm + Theme.spaceSm
                    width: parent.width - x
                    markdown: rp.open ? rp.parts.body : ""
                    compact: true
                    fontSize: Theme.fontSizeMd
                    textColor: Theme.textSecondary
                }
            }
        }
    }

    // A message of the other agent of a main session / side chat pair: its own voice, a
    // signal rule on the left, where it came from on top.
    Component {
        id: relayMsg
        Item {
            id: rl
            readonly property var d: parent ? parent.row : null
            implicitHeight: rlBody.implicitHeight + 2 * Theme.spaceXs
            Rectangle {
                width: 2
                height: parent.height
                radius: 1
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Theme.signalStart }
                    GradientStop { position: 1.0; color: Theme.signalEnd }
                }
            }
            Column {
                id: rlBody
                x: Theme.spaceMd
                y: Theme.spaceXs
                width: parent.width - x
                spacing: Theme.spaceXs
                Row {
                    spacing: Theme.spaceXs
                    SxIcon { anchors.verticalCenter: parent.verticalCenter; name: "message"; size: Theme.sizeIconSm; color: Theme.textMuted }
                    SxLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: !rl.d ? "" : rl.d.icon === "side" ? qsTr("From the side chat") : rl.d.icon === "agent" ? qsTr("From a subagent") : rl.d.icon === "hook" ? qsTr("From a Stop hook") : qsTr("From the main agent")
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        font.weight: Theme.fontWeightMedium
                    }
                }
                SxLabel {
                    width: parent.width
                    text: rl.d ? rl.d.text : ""
                    secondary: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    textFormat: Text.PlainText
                }
            }
        }
    }

    // Earlier conversation summarised: a hairline with a label; the summary opens below.
    Component {
        id: compactRow
        Column {
            id: cp
            readonly property var d: parent ? parent.row : null
            property bool open: false
            Component.onCompleted: if (cp.d) cp.open = root.wasOpen(cp.d.sourceRow)
            onOpenChanged: if (cp.d) root.remember(cp.d.sourceRow, cp.open)
            spacing: Theme.spaceSm
            // Dev hook (--open session:s-tokens:compact): the summary open.
            Connections {
                target: Workspace
                function onDevOpen(what) { if (what === "compact") cp.open = true }
            }
            Item {
                width: parent.width
                height: Theme.sizeControlSm
                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Theme.border }
                MouseArea {
                    id: cpHead
                    anchors.centerIn: parent
                    width: cpRow.implicitWidth + 2 * Theme.spaceSm
                    height: parent.height
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: cp.open = !cp.open
                    Rectangle { anchors.fill: parent; color: Theme.bgApp }
                    Row {
                        id: cpRow
                        anchors.centerIn: parent
                        spacing: Theme.spaceXs
                        SxIcon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: cp.open ? "chevron-down" : "chevron-right"
                            size: Theme.sizeIconSm
                            color: cpHead.containsMouse ? Theme.textSecondary : Theme.textMuted
                        }
                        SxLabel {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Conversation compacted")
                            font.pixelSize: Theme.fontSizeSm
                            color: cpHead.containsMouse ? Theme.textSecondary : Theme.textMuted
                        }
                    }
                }
            }
            Rectangle {
                visible: cp.open
                width: parent.width
                height: visible ? summaryView.implicitHeight + 2 * Theme.spaceMd : 0
                radius: Theme.radiusLg
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                MarkdownView {
                    id: summaryView
                    x: Theme.spaceLg
                    y: Theme.spaceMd
                    width: parent.width - 2 * Theme.spaceLg
                    markdown: cp.open && cp.d ? cp.d.text : "" // parsed once it is opened
                }
            }
        }
    }

    SxDialog {
        id: rewindDialog
        property int seq: 0
        function ask(s) { seq = s; open() }
        title: qsTr("Rewind to this message?")
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: qsTr("Files the agent changed from this message on are restored, and the conversation after it is removed. The message goes back into the composer so you can edit and resend it. Changes made by shell commands are not undone.")
        }
        footerActions: [
            SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: rewindDialog.close() },
            SxButton {
                text: qsTr("Rewind")
                variant: "danger"
                onClicked: { rewindDialog.close(); root.rewound(Sessions.rewind(rewindDialog.seq)) }
            }
        ]
    }
}
