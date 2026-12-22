import QtQuick
import QtQuick.Layouts
import Skyrix

// Renders Markdown (GFM) as native Qt Quick blocks: headings, paragraphs with
// inline formatting, lists (nested, ordered, tasks), quotes, tables, rules and
// highlighted code blocks. Either set `markdown`, or pass parsed `blocks`.
Column {
    id: root
    property string markdown: ""
    property var blocks: parsedBlocks
    property real fontSize: Theme.fontSizeLg
    property color textColor: Theme.textPrimary
    // Narrow places (a panel, a report): headings only a step above the text.
    property bool compact: false

    readonly property var inlineStyle: ({
        codeFg: "" + Theme.textPrimary,
        codeBg: "" + Theme.codeInlineBg,
        link: "" + Theme.accent,
        mono: Theme.fontMonoResolved
    })
    readonly property var parsedBlocks: markdown.length > 0 ? Markdown.parse(markdown, inlineStyle) : []

    spacing: Theme.spaceMd

    // The gaps between blocks keep the text cursor too: while a message streams in, the
    // text moves under a still mouse, and the cursor would flip to an arrow at every gap.
    HoverHandler { cursorShape: Qt.IBeamCursor }

    // Delegates read their block by index and stay alive while the text streams in:
    // recreating them on every token made the mouse cursor flicker over the message
    // and dropped any selection.
    SlotModel { id: blockSlots; size: root.blocks ? root.blocks.length : 0 }

    Repeater {
        model: blockSlots
        delegate: Loader {
            id: blockLoader
            required property int index
            readonly property var block: root.blocks && index < root.blocks.length ? root.blocks[index] : ({})
            readonly property string kind: block ? block.type || "" : "" // no block while the view goes away
            width: root.width
            sourceComponent: {
                switch (kind) {
                case "h": return heading
                case "code": return code
                case "quote": return quote
                case "list": return list
                case "table": return table
                case "hr": return rule
                }
                return paragraph
            }
        }
    }

    component RichText: TextEdit {
        // Set `html`, not `text`: a string property only notifies when it really changes, so
        // finished blocks are not re-laid out (and lose their selection) on every new token.
        property string html
        text: html
        textFormat: TextEdit.RichText
        wrapMode: TextEdit.Wrap
        readOnly: true
        selectByMouse: true
        persistentSelection: false
        color: root.textColor
        selectionColor: Theme.accentMuted
        selectedTextColor: Theme.textPrimary
        font.family: Theme.fontUiResolved
        font.pixelSize: root.fontSize
        onLinkActivated: (link) => Qt.openUrlExternally(link)
        HoverHandler { cursorShape: parent.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.IBeamCursor }
    }

    Component {
        id: paragraph
        RichText {
            html: parent && parent.block ? parent.block.html || "" : ""
        }
    }

    Component {
        id: heading
        Item {
            readonly property var b: parent && parent.block ? parent.block : ({})
            implicitHeight: h.implicitHeight + (b.level <= 2 ? Theme.spaceXs : 0)
            RichText {
                id: h
                width: parent.width
                y: parent.b.level <= 2 ? Theme.spaceXs : 0
                html: parent.b.html || ""
                font.pixelSize: root.compact
                                ? (parent.b.level === 1 ? root.fontSize + 3 : parent.b.level === 2 ? root.fontSize + 2 : parent.b.level === 3 ? root.fontSize + 1 : root.fontSize)
                                : parent.b.level === 1 ? Theme.fontSize2xl : parent.b.level === 2 ? Theme.fontSizeXl + 1 : parent.b.level === 3 ? Theme.fontSizeXl - 1 : root.fontSize
                font.weight: Theme.fontWeightSemibold
            }
        }
    }

    Component {
        id: code
        CodeBlock {
            language: parent && parent.block ? parent.block.lang || "" : ""
            code: parent && parent.block ? parent.block.code || "" : ""
        }
    }

    Component {
        id: rule
        Item {
            implicitHeight: Theme.spaceSm * 2 + 1
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Theme.border }
        }
    }

    Component {
        id: quote
        Item {
            readonly property var b: parent && parent.block ? parent.block : ({})
            implicitHeight: inner.implicitHeight
            Rectangle { width: 2; height: parent.height; radius: 1; color: Theme.borderStrong }
            Loader {
                id: inner
                x: Theme.spaceMd + 2
                width: parent.width - x
                source: "MarkdownView.qml"
                onLoaded: { item.blocks = Qt.binding(() => parent.b.blocks); item.textColor = Theme.textSecondary; item.width = Qt.binding(() => inner.width) }
            }
        }
    }

    Component {
        id: list
        Column {
            id: lst
            readonly property var b: parent && parent.block ? parent.block : ({})
            spacing: Theme.spaceXs + 1
            SlotModel { id: itemSlots; size: lst.b.items ? lst.b.items.length : 0 }
            Repeater {
                model: itemSlots
                delegate: Item {
                    id: li
                    required property int index
                    readonly property var modelData: lst.b.items && index < lst.b.items.length ? lst.b.items[index]
                                                                                             : ({ html: "", task: -1, blocks: [] })
                    width: lst.width
                    implicitHeight: Math.max(marker.implicitHeight, body.implicitHeight)
                    readonly property real gutter: lst.b.ordered ? 26 : 18

                    Item {
                        id: marker
                        width: li.gutter
                        implicitHeight: root.fontSize * 1.5
                        // checkbox / number / bullet
                        Rectangle {
                            visible: li.modelData.task >= 0
                            width: 13; height: 13; radius: 3
                            y: (root.fontSize * 1.5 - height) / 2
                            color: li.modelData.task === 1 ? Theme.primaryFill : "transparent"
                            border.width: 1
                            border.color: li.modelData.task === 1 ? Theme.primaryFill : Theme.borderStrong
                            SxIcon { anchors.centerIn: parent; visible: li.modelData.task === 1; name: "check"; size: 11; color: Theme.primaryText }
                        }
                        SxLabel {
                            visible: li.modelData.task < 0 && lst.b.ordered
                            text: (lst.b.start + li.index) + "."
                            color: Theme.textSecondary
                            font.pixelSize: root.fontSize
                            font.features: { "tnum": 1 }
                            height: root.fontSize * 1.5
                        }
                        Rectangle {
                            visible: li.modelData.task < 0 && !lst.b.ordered
                            width: 5; height: 5; radius: 2.5
                            x: 4
                            y: (root.fontSize * 1.5 - height) / 2
                            color: Theme.textSecondary
                        }
                    }
                    Column {
                        id: body
                        x: li.gutter
                        width: li.width - li.gutter
                        spacing: Theme.spaceXs
                        RichText {
                            width: parent.width
                            html: li.modelData.html || ""
                            visible: text.length > 0
                            color: li.modelData.task === 1 ? Theme.textSecondary : root.textColor
                        }
                        Loader {
                            active: li.modelData.blocks.length > 0
                            width: parent.width
                            source: "MarkdownView.qml"
                            onLoaded: { item.blocks = Qt.binding(() => li.modelData.blocks); item.width = Qt.binding(() => width); item.spacing = Theme.spaceXs }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: table
        Flickable {
            id: tf
            readonly property var b: parent && parent.block ? parent.block : ({})
            readonly property int cols: b.header ? b.header.length : 0
            readonly property var allRows: {
                const out = [{ cells: b.header || [], header: true }]
                for (const r of (b.rows || [])) out.push({ cells: r, header: false })
                return out
            }
            readonly property real pad: Theme.spaceMd
            // Column widths from measured cell text, capped so long cells wrap.
            readonly property var colWidths: {
                const w = []
                for (let c = 0; c < cols; ++c) w.push(48)
                for (let i = 0; i < meas.count; ++i) {
                    const it = meas.itemAt(i)
                    if (!it) continue
                    const c = i % cols
                    w[c] = Math.max(w[c], Math.min(it.implicitWidth, 320))
                }
                const natural = w.map(x => Math.ceil(x) + 2 * pad)
                // Too wide for the column: narrow the wide columns (their cells wrap) so the
                // whole table stays in view; scroll only when even the minimums do not fit.
                const total = natural.reduce((a, x) => a + x, 0)
                if (width <= 0 || total <= width) return natural
                const minW = 56 + 2 * pad
                const room = natural.reduce((a, x) => a + Math.max(0, x - minW), 0)
                const f = room > 0 ? Math.min(1, (total - width) / room) : 0
                return natural.map(x => Math.floor(x - Math.max(0, x - minW) * f))
            }
            readonly property real tableWidth: colWidths.reduce((a, x) => a + x, 0)

            implicitHeight: frame.height
            contentWidth: frame.width
            contentHeight: frame.height
            flickableDirection: Flickable.HorizontalFlick
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            interactive: contentWidth > width

            // Hidden measuring texts, one per cell (row-major).
            Repeater {
                id: meas
                model: SlotModel { size: tf.allRows.length * tf.cols }
                delegate: Text {
                    required property int index
                    readonly property var row: tf.cols > 0 ? tf.allRows[Math.floor(index / tf.cols)] : undefined
                    readonly property var modelData: row ? { html: row.cells[index % tf.cols] || "", header: row.header }
                                                         : { html: "", header: false }
                    visible: false
                    textFormat: Text.RichText
                    text: modelData.html
                    font.family: Theme.fontUiResolved
                    font.pixelSize: root.fontSize - 1
                    font.weight: modelData.header ? Theme.fontWeightSemibold : Theme.fontWeightRegular
                }
            }

            Rectangle {
                id: frame
                width: Math.max(tf.tableWidth, tf.width)
                height: rowsCol.height
                radius: Theme.radiusLg
                color: "transparent"
                border.width: 1
                border.color: Theme.border
                clip: true

                Column {
                    id: rowsCol
                    width: parent.width
                    SlotModel { id: rowSlots; size: tf.allRows.length }
                    Repeater {
                        model: rowSlots
                        delegate: Item {
                            id: rowItem
                            required property int index
                            readonly property var modelData: index < tf.allRows.length ? tf.allRows[index] : ({ cells: [], header: false })
                            property real h: 34
                            width: rowsCol.width
                            height: h
                            function update() {
                                let m = 34
                                for (let i = 0; i < cellsRep.count; ++i) {
                                    const it = cellsRep.itemAt(i)
                                    if (it) m = Math.max(m, it.need)
                                }
                                h = m
                            }
                            Rectangle { anchors.fill: parent; color: Theme.bgSurface; visible: rowItem.modelData.header }
                            Rectangle {
                                anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border
                                visible: rowItem.index < tf.allRows.length - 1
                            }
                            Repeater {
                                id: cellsRep
                                model: tf.cols
                                delegate: Item {
                                    required property int index
                                    readonly property real need: cellText.implicitHeight + 2 * Theme.spaceSm
                                    onNeedChanged: rowItem.update()
                                    x: { let s = 0; for (let c = 0; c < index; ++c) s += tf.colWidths[c]; return s }
                                    width: index === tf.cols - 1 ? rowItem.width - x : tf.colWidths[index]
                                    height: rowItem.h
                                    TextEdit {
                                        id: cellText
                                        readonly property string html: rowItem.modelData.cells[index] || ""
                                        x: tf.pad
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: parent.width - 2 * tf.pad
                                        textFormat: TextEdit.RichText
                                        wrapMode: TextEdit.Wrap
                                        readOnly: true
                                        selectByMouse: true
                                        text: html
                                        color: Theme.textPrimary
                                        font.family: Theme.fontUiResolved
                                        font.pixelSize: root.fontSize - 1
                                        font.weight: rowItem.modelData.header ? Theme.fontWeightSemibold : Theme.fontWeightRegular
                                        horizontalAlignment: tf.b.align[index] === "right" ? TextEdit.AlignRight
                                                           : tf.b.align[index] === "center" ? TextEdit.AlignHCenter : TextEdit.AlignLeft
                                        onLinkActivated: (link) => Qt.openUrlExternally(link)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
