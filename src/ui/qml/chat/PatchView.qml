import QtQuick
import Skyrix

// A file edit as code, opened below its row in the conversation: the lines it added on a
// green ground, the ones it removed on a red one, the lines around them as they are, with
// the file's line numbers and the colours of its language. A new file is all green. Long
// lines scroll sideways; a long edit scrolls inside the block (SxNestedWheel).
Rectangle {
    id: root
    property var patch: []
    property string path: ""
    readonly property var colors: ({
        text: "" + Theme.synText, keyword: "" + Theme.synKeyword, type: "" + Theme.synType,
        string: "" + Theme.synString, number: "" + Theme.synNumber, comment: "" + Theme.synComment,
        function: "" + Theme.synFunction, punctuation: "" + Theme.synPunct,
        added: "" + Theme.synAdded, removed: "" + Theme.synRemoved
    })
    readonly property var rows: Markdown.patchRows(patch, path, colors)
    // Numbers in a column for each side that has them (a new file has no old side; an edit
    // whose place in the file is unknown has none).
    readonly property var gutter: {
        let o = 0, n = 0, len = 0
        for (const r of rows) {
            o = Math.max(o, r.o)
            n = Math.max(n, r.n)
            len = Math.max(len, r.len)
        }
        return { old: o > 0 ? String(o).length : 0, now: n > 0 ? String(n).length : 0, longest: len }
    }
    readonly property real charW: metrics.advanceWidth("0")
    readonly property real lineH: Math.ceil(metrics.height * 1.35)
    readonly property real oldW: gutter.old > 0 ? gutter.old * charW + Theme.spaceMd : 0
    readonly property real newW: gutter.now > 0 ? gutter.now * charW + Theme.spaceMd : 0
    readonly property real markW: 2 * charW
    readonly property real codeX: oldW + newW + markW
    readonly property real lineW: Math.max(list.width, codeX + gutter.longest * charW + Theme.spaceLg)

    // A strip below the code for the sideways bar, when a line is too long.
    readonly property real barH: lineW > list.width + 1 ? Theme.spaceMd : 0
    implicitHeight: Math.min(rows.length * lineH + 2 * Theme.spaceXs + barH, 420)
    radius: Theme.radiusSm
    color: Theme.codeBg
    border.width: 1
    border.color: Theme.border
    clip: true

    FontMetrics {
        id: metrics
        font.family: Theme.fontMonoResolved
        font.pixelSize: Theme.fontSizeSm
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.topMargin: Theme.spaceXs
        anchors.bottomMargin: Theme.spaceXs + root.barH
        anchors.leftMargin: 1
        anchors.rightMargin: 1
        clip: true
        model: root.rows
        contentWidth: root.lineW
        flickableDirection: Flickable.HorizontalAndVerticalFlick
        boundsBehavior: Flickable.StopAtBounds
        interactive: false // moved by the wheel and the bars
        reuseItems: true
        SxNestedWheel { flickable: list }

        delegate: Item {
            id: line
            required property var modelData
            readonly property string k: modelData.k
            width: root.lineW
            height: root.lineH

            // The line's ground and the bar at its edge: green added, red removed.
            Rectangle {
                anchors.fill: parent
                visible: line.k === "+" || line.k === "-" || line.k === "file"
                color: line.k === "+" ? Qt.alpha(Theme.synAdded, 0.13)
                     : line.k === "-" ? Qt.alpha(Theme.synRemoved, 0.13)
                     : Theme.bgElevated
            }
            Rectangle {
                visible: line.k === "+" || line.k === "-"
                width: 2
                height: parent.height
                color: line.k === "+" ? Theme.synAdded : Theme.synRemoved
            }
            // Line numbers: the old file's, then the new one's.
            Text {
                visible: root.oldW > 0 && line.modelData.o > 0
                x: 0
                width: root.oldW - Theme.spaceSm
                height: parent.height
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                text: line.modelData.o
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
                color: Theme.textMuted
                opacity: 0.8
            }
            Text {
                visible: root.newW > 0 && line.modelData.n > 0
                x: root.oldW
                width: root.newW - Theme.spaceSm
                height: parent.height
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                text: line.modelData.n
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
                color: Theme.textMuted
                opacity: 0.8
            }
            Text {
                visible: line.k === "+" || line.k === "-"
                x: root.oldW + root.newW
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: line.k === "+" ? "+" : "−"
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeSm
                color: line.k === "+" ? Theme.synAdded : Theme.synRemoved
            }
            // The code, in the colours of its language.
            Text {
                visible: line.k === "+" || line.k === "-" || line.k === " "
                x: root.codeX
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                textFormat: Text.RichText
                text: line.modelData.html
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeSm
                color: Theme.synText
            }
            // Lines in between that the edit did not touch, or the end of a long one.
            Text {
                visible: line.k === "gap"
                x: root.codeX
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: line.modelData.text.length > 0
                      ? qsTr("%n more lines", "", Number(line.modelData.text))
                      : "⋯"
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textMuted
            }
            // A patch over several files: whose lines follow.
            Text {
                visible: line.k === "file"
                x: Theme.spaceSm
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: line.modelData.text
                font.family: Theme.fontMonoResolved
                font.pixelSize: Theme.fontSizeXs
                color: Theme.textSecondary
            }
        }
    }
    // Where in a long edit the view is; it can be dragged.
    SxScrollBar {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spaceXxs
        orientation: Qt.Vertical
        autoScroll: false
        visible: size < 1
        size: list.visibleArea.heightRatio
        position: list.visibleArea.yPosition
        active: hover.hovered
        onPositionChanged: if (pressed) list.contentY = Math.max(list.originY, Math.min(list.originY + list.contentHeight - list.height, list.originY + position * list.contentHeight))
    }
    // How far a long line goes; the thumb can be dragged (as can Shift + wheel).
    Rectangle {
        id: thumb
        readonly property real track: root.width - 2 * Theme.spaceSm
        readonly property real range: list.contentWidth - list.width
        visible: range > 1
        x: Theme.spaceSm + (range > 0 ? (track - width) * list.contentX / range : 0)
        y: parent.height - height - Theme.spaceXxs
        width: Math.max(32, track * list.width / Math.max(1, list.contentWidth))
        height: thumbArea.containsMouse || thumbArea.pressed ? 6 : 4
        radius: height / 2
        color: thumbArea.pressed ? Theme.textSecondary : Theme.textMuted
        opacity: thumbArea.containsMouse || thumbArea.pressed ? 0.7 : hover.hovered ? 0.45 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.motionNormal } }
        Behavior on height { NumberAnimation { duration: Theme.motionFast } }
        MouseArea {
            id: thumbArea
            anchors.fill: parent
            anchors.margins: -Theme.spaceXxs
            hoverEnabled: true
            preventStealing: true
            property real grab: 0
            onPressed: (m) => grab = mapToItem(root, m.x, 0).x - thumb.x
            onPositionChanged: (m) => {
                if (!pressed || thumb.track <= thumb.width) return
                const at = (mapToItem(root, m.x, 0).x - grab - Theme.spaceSm) / (thumb.track - thumb.width)
                list.contentX = Math.max(0, Math.min(1, at)) * thumb.range
            }
        }
    }
    HoverHandler { id: hover }
    // Copies the code as it is after the edit.
    SxIconButton {
        id: copy
        property bool copied: false
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: Theme.spaceXs
        anchors.rightMargin: Theme.spaceLg
        visible: hover.hovered
        size: Theme.sizeControlSm
        iconSize: Theme.sizeIconSm
        iconName: copied ? "check" : "copy"
        tooltip: copied ? qsTr("Copied") : qsTr("Copy")
        onClicked: {
            const lines = []
            for (const r of root.rows) if (r.k === "+" || r.k === " ") lines.push(r.text)
            Markdown.copy(lines.join("\n"))
            copied = true
            copiedTimer.restart()
        }
        Timer { id: copiedTimer; interval: 1500; onTriggered: copy.copied = false }
    }
}
