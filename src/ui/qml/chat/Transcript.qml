import QtQuick
import QtQuick.Templates as T
import QtQuick.Layouts
import Skyrix

// Session transcript: user bubbles, assistant Markdown, collapsible thinking,
// tool rows, errors with Retry, notices. Sticks to the bottom while streaming
// unless the user scrolls up.
Flickable {
    id: root
    property var model: null
    property bool running: false
    property string status: ""
    property bool canRetry: false
    signal retryRequested()
    // The user confirmed going back to before message `seq`; `text` is that message.
    signal rewound(string text)

    property bool pinned: true
    contentHeight: msgs.implicitHeight + 2 * Theme.spaceXl
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    function scrollToEnd() { contentY = Math.max(0, contentHeight - height) }
    onContentHeightChanged: if (pinned) scrollToEnd()
    onHeightChanged: if (pinned) scrollToEnd()
    onMovementEnded: pinned = atYEnd
    onFlickEnded: pinned = atYEnd
    onModelChanged: { pinned = true; Qt.callLater(scrollToEnd) }

    Column {
        id: msgs
        y: Theme.spaceXl
        x: (root.width - width) / 2
        width: Math.min(root.width - 2 * Theme.spaceXl, Theme.sizeChatMaxWidth)
        spacing: Theme.spaceMd

        Repeater {
            id: rep
            model: root.model
            delegate: Loader {
                required property int index
                required property string kind
                required property string text
                required property bool streaming
                required property string title
                required property string meta
                required property string icon
                required property string command
                readonly property bool isLast: index === rep.count - 1
                width: msgs.width
                sourceComponent: kind === "user" ? userMsg
                               : kind === "assistant" ? agentMsg
                               : kind === "thinking" ? thinkingMsg
                               : kind === "tool" ? toolRow
                               : kind === "error" ? errorBox
                               : kind === "changes" ? changesCard
                               : kind === "compact" ? compactRow
                               : kind === "relay" ? relayMsg
                               : noticeRow
            }
        }

        // Live state of the running agent.
        Row {
            visible: root.running
            spacing: Theme.spaceSm
            height: Theme.sizeControlSm
            SxSignalDot { running: parent.visible; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.status
                secondary: true
            }
        }
    }

    Component {
        id: userMsg
        Item {
            id: u
            readonly property var d: parent
            // Attached @mentions: "path<TAB>lines<TAB>kind<TAB>note" per line.
            // Attached pictures and files: "path<TAB><TAB>image|attachment<TAB><TAB>name".
            readonly property var all: u.d && u.d.meta.length > 0
                ? u.d.meta.split("\n").map(l => { const f = l.split("\t"); return { path: f[0], lines: f[1] || "", kind: f[2] || "file", isDir: f[2] === "dir", note: f[3] || "", name: f[4] || "" } })
                : []
            readonly property var chips: all.filter(c => c.kind !== "image")
            readonly property var pictures: all.filter(c => c.kind === "image")
            readonly property bool hasText: u.d ? u.d.text.length > 0 : false
            // The text with the attached mentions in the accent colour.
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
            // Rewind: go back to before this message (files and conversation).
            SxIconButton {
                anchors.right: bubble.left
                anchors.rightMargin: Theme.spaceXs
                anchors.verticalCenter: u.hasText ? bubble.verticalCenter : pictureFlow.verticalCenter
                visible: (userHover.hovered || hovered) && !root.running && u.d && Number(u.d.title) > 0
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
                        height: u.pictures.length === 1 ? Theme.sizeMessageImage : Theme.sizeMessageImage * 0.6
                        width: Math.max(height * 0.5, Math.min(height * aspect, pictureFlow.width))
                        source: Attachments.fileUrl(modelData.path)
                        background: Theme.bgApp
                        HoverHandler { id: picHover }
                        SxToolTip { visible: picHover.hovered; text: pic.modelData.name }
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
                SxLabel {
                    id: txt
                    x: Theme.spaceMd + 1
                    y: Theme.spaceSm + 1
                    width: parent.width - 2 * (Theme.spaceMd + 1)
                    text: u.chips.length > 0 ? u.richText : (u.d ? u.d.text : "")
                    textFormat: u.chips.length > 0 ? Text.StyledText : Text.PlainText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font.pixelSize: Theme.fontSizeLg
                    color: Theme.textPrimary
                    // Several lines (a break, or longer than the bubble): from the text and the width,
                    // not lineCount, which itself depends on the line height.
                    lineHeight: text.indexOf("\n") >= 0 || text.indexOf("<br>") >= 0 || implicitWidth > width + 0.5 ? 1.35 : 1.0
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
        ChangesCard { turnSeq: parent ? Number(parent.title) : 0 }
    }

    Component {
        id: agentMsg
        MarkdownView {
            markdown: parent ? parent.text : ""
        }
    }

    Component {
        id: thinkingMsg
        Column {
            id: th
            readonly property var d: parent
            readonly property bool live: d ? d.streaming : false
            readonly property bool hasText: d ? d.text.length > 0 : false
            property bool open: false
            spacing: Theme.spaceXs

            MouseArea {
                width: head.implicitWidth
                height: Theme.sizeControlSm
                enabled: th.hasText
                cursorShape: th.hasText ? Qt.PointingHandCursor : Qt.ArrowCursor
                hoverEnabled: true
                onClicked: th.open = !th.open
                Row {
                    id: head
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spaceXs
                    SxIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: th.hasText ? (th.open ? "chevron-down" : "chevron-right") : "sparkle"
                        size: Theme.sizeIconSm
                        color: parent.parent.containsMouse ? Theme.textSecondary : Theme.textMuted
                    }
                    SxLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: th.live ? qsTr("Thinking…") : qsTr("Thought")
                        muted: !parent.parent.containsMouse
                        secondary: parent.parent.containsMouse
                    }
                }
            }
            Item {
                visible: th.open && th.hasText
                width: parent.width
                height: visible ? thinkText.implicitHeight : 0
                Rectangle {
                    x: Theme.sizeIconSm / 2 - 0.5
                    width: 1
                    height: parent.height
                    color: Theme.border
                }
                SxLabel {
                    id: thinkText
                    x: Theme.sizeIconSm + Theme.spaceXs
                    width: parent.width - x
                    text: th.d ? th.d.text : ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    lineHeight: 1.45
                }
            }
        }
    }

    Component {
        id: toolRow
        // One tool call: icon, target, status; click to see its output.
        Rectangle {
            id: t
            readonly property var d: parent
            readonly property bool live: d ? d.streaming : false
            readonly property bool hasOutput: d ? d.text.length > 0 : false
            readonly property bool failed: d ? ["error", "denied", "blocked", "timeout", "interrupted", "unknown tool"].indexOf(d.meta) >= 0
                                               || d.meta.indexOf("exit ") === 0 && d.meta !== "exit 0" : false
            property bool open: false
            implicitHeight: head.height + (open && hasOutput ? out.height + Theme.spaceSm : 0)
            radius: Theme.radiusSm
            color: "transparent"
            border.width: 1
            border.color: Theme.border
            clip: true

            MouseArea {
                id: head
                width: parent.width
                height: 34
                enabled: t.hasOutput
                hoverEnabled: true
                cursorShape: t.hasOutput ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: t.open = !t.open
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spaceMd
                    anchors.rightMargin: Theme.spaceMd
                    spacing: Theme.spaceSm
                    SxIcon { name: t.d && t.d.icon ? t.d.icon : "terminal"; size: Theme.sizeIconSm; color: Theme.textMuted }
                    SxLabel {
                        text: t.d ? t.d.title : ""
                        mono: !(t.d && t.d.icon === "message") // questions are prose
                        font.pixelSize: Theme.fontSizeSm
                        secondary: true
                        elide: Text.ElideMiddle
                        Layout.fillWidth: true
                    }
                    // A shell command: run it again in the terminal, by hand.
                    SxIconButton {
                        visible: t.d && t.d.command.length > 0 && !t.live && (head.containsMouse || hovered)
                        iconName: "play"
                        size: Theme.sizeControlSm - 2
                        iconSize: Theme.sizeIconSm - 1
                        tooltip: qsTr("Run in terminal")
                        onClicked: Workspace.runInTerminal(t.d.command)
                    }
                    SxSignalDot { visible: t.live; running: t.live }
                    SxLabel {
                        visible: !t.live
                        text: t.d ? t.d.meta : ""
                        mono: true
                        font.pixelSize: Theme.fontSizeSm
                        color: t.failed ? Theme.danger : Theme.textMuted
                    }
                    SxIcon {
                        visible: t.hasOutput
                        name: t.open ? "chevron-down" : "chevron-right"
                        size: Theme.sizeIconSm
                        color: head.containsMouse ? Theme.textSecondary : Theme.textMuted
                    }
                }
            }
            Rectangle {
                id: out
                visible: t.open && t.hasOutput
                x: Theme.spaceSm
                y: head.height
                width: parent.width - 2 * Theme.spaceSm
                height: Math.min(outText.implicitHeight + 2 * Theme.spaceSm, 280)
                radius: Theme.radiusXs
                color: Theme.codeBg
                Flickable {
                    anchors.fill: parent
                    anchors.margins: Theme.spaceSm
                    contentHeight: outText.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    SxLabel {
                        id: outText
                        width: parent.width
                        text: t.d ? t.d.text : ""
                        textFormat: Text.PlainText
                        mono: true
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.WrapAnywhere
                        elide: Text.ElideNone
                        secondary: true
                    }
                }
            }
        }
    }

    Component {
        id: errorBox
        Rectangle {
            id: e
            readonly property var d: parent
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
                    visible: e.canRetry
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
            readonly property var d: parent
            implicitHeight: Theme.sizeControlSm
            SxLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: parent.d ? parent.d.text : ""
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    // A message of the other agent of a main session / side chat pair: its own voice, a
    // signal rule on the left, where it came from on top.
    Component {
        id: relayMsg
        Item {
            id: rl
            readonly property var d: parent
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
                        text: rl.d && rl.d.icon === "side" ? qsTr("From the side chat") : qsTr("From the main agent")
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
            readonly property var d: parent
            property bool open: false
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
                    markdown: cp.d ? cp.d.text : ""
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
