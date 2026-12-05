import QtQuick
import Skyrix

// Tokens per day (or week / month) as stacked bars: input below, output on top.
// Signal colour like the activity grid: usage in Skyrix is agent activity.
Item {
    id: root
    property var bars: [] // Stats.daily(days)
    readonly property int axisW: 40
    readonly property int tickH: 20
    readonly property int count: bars.length
    readonly property real slot: count > 0 ? plot.width / count : 0
    readonly property real gap: slot >= 14 ? 3 : slot >= 6 ? 2 : 1
    // Axis maximum rounded up to 1, 2 or 5 × 10^k.
    readonly property real axisMax: {
        let m = 0
        for (let i = 0; i < count; ++i) m = Math.max(m, bars[i].tokens)
        if (m <= 0) return 1
        const p = Math.pow(10, Math.floor(Math.log10(m)))
        for (const f of [1, 2, 5, 10]) if (f * p >= m) return f * p
        return 10 * p
    }
    property int hovered: -1

    implicitHeight: 168

    function fmt(n) {
        if (n >= 1e9) return (n / 1e9).toFixed(n >= 1e10 ? 0 : 1) + "B"
        if (n >= 1e6) return (n / 1e6).toFixed(n >= 1e7 ? 0 : 1) + "M"
        if (n >= 1e3) return Math.round(n / 1e3) + "k"
        return "" + Math.round(n)
    }
    function money(x) { return "$" + x.toFixed(x >= 100 ? 0 : 2) }

    // Grid: top, middle, zero.
    Repeater {
        model: 3
        delegate: Item {
            required property int index
            readonly property real yy: plot.y + plot.height * index / 2
            x: 0
            y: yy - 7
            width: root.width
            height: 14
            SxLabel {
                width: root.axisW - Theme.spaceSm
                horizontalAlignment: Text.AlignRight
                anchors.verticalCenter: parent.verticalCenter
                text: root.fmt(root.axisMax * (2 - parent.index) / 2)
                muted: true
                font.pixelSize: Theme.fontSizeXs
                font.features: { "tnum": 1 }
            }
            Rectangle {
                x: root.axisW
                width: root.width - root.axisW
                height: 1
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.border
            }
        }
    }

    Item {
        id: plot
        x: root.axisW
        y: 7
        width: root.width - root.axisW
        height: root.height - root.tickH - 7

        Repeater {
            model: root.bars
            delegate: Item {
                id: bar
                required property var modelData
                required property int index
                x: index * root.slot
                width: root.slot
                height: plot.height
                readonly property real hIn: plot.height * modelData.input / root.axisMax
                readonly property real hOut: plot.height * modelData.output / root.axisMax

                Rectangle { // hover column
                    anchors.fill: parent
                    color: Theme.bgHover
                    opacity: root.hovered === bar.index ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: Theme.motionFast } }
                }
                Rectangle {
                    x: root.gap / 2
                    width: Math.max(1, bar.width - root.gap)
                    y: parent.height - height
                    height: bar.hIn > 0 ? Math.max(1, bar.hIn) : 0
                    color: Theme.accent
                    opacity: 0.35
                }
                Rectangle {
                    x: root.gap / 2
                    width: Math.max(1, bar.width - root.gap)
                    y: parent.height - (bar.hIn > 0 ? Math.max(1, bar.hIn) : 0) - height
                    height: bar.hOut > 0 ? Math.max(1, bar.hOut) : 0
                    color: Theme.accent
                }
                HoverHandler {
                    onHoveredChanged: if (hovered) root.hovered = bar.index
                                      else if (root.hovered === bar.index) root.hovered = -1
                }
                SxToolTip {
                    visible: root.hovered === bar.index
                    delay: 120
                    text: bar.modelData.label + "\n"
                          + (bar.modelData.tokens > 0
                             ? qsTr("%1 in · %2 out").arg(root.fmt(bar.modelData.input)).arg(root.fmt(bar.modelData.output))
                               + "\n" + (bar.modelData.requests === 1 ? qsTr("1 request") : qsTr("%1 requests").arg(bar.modelData.requests))
                               + (bar.modelData.cost > 0 ? " · " + root.money(bar.modelData.cost) : "")
                             : qsTr("No requests"))
                }
            }
        }
    }

    // Ticks under the bars: about seven, never overlapping.
    Repeater {
        model: root.bars
        delegate: SxLabel {
            required property var modelData
            required property int index
            readonly property int every: Math.max(1, Math.ceil(root.count / Math.max(1, Math.floor(plot.width / 72))))
            visible: (root.count - 1 - index) % every === 0
            x: Math.max(root.axisW, Math.min(root.width - width, plot.x + (index + 0.5) * root.slot - width / 2))
            y: root.height - root.tickH + 5
            text: modelData.tick
            muted: true
            font.pixelSize: Theme.fontSizeXs
        }
    }
}
