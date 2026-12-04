import QtQuick
import Skyrix

// A year of activity, one square per day (GitHub style). Intensity uses the
// signal colour: activity in Skyrix is agent activity.
Item {
    id: root
    property var cells: []        // Stats.heatmap()
    property var months: []       // Stats.monthLabels()
    property int cell: 10
    property int gap: 3
    readonly property int step: cell + gap
    readonly property int labelW: 26

    implicitWidth: labelW + 53 * step
    implicitHeight: 16 + 7 * step + 22

    function fmt(n) {
        if (n >= 1e6) return (n / 1e6).toFixed(n >= 1e7 ? 0 : 1) + "M"
        if (n >= 1e3) return Math.round(n / 1e3) + "k"
        return "" + n
    }
    function colorFor(level) {
        if (level === 0) return Theme.bgActive
        return Theme.accent
    }
    function opacityFor(level) { return [1, 0.28, 0.5, 0.74, 1][level] }

    // Month labels
    Repeater {
        model: root.months
        delegate: SxLabel {
            required property var modelData
            x: root.labelW + modelData.column * root.step
            y: 0
            text: modelData.label
            muted: true
            font.pixelSize: Theme.fontSizeXs
        }
    }
    // Weekday labels (Mon, Wed, Fri)
    Repeater {
        model: [{ r: 0, t: qsTr("Mon") }, { r: 2, t: qsTr("Wed") }, { r: 4, t: qsTr("Fri") }]
        delegate: SxLabel {
            required property var modelData
            x: 0
            y: 16 + modelData.r * root.step - 2
            text: modelData.t
            muted: true
            font.pixelSize: Theme.fontSizeXs - 1
        }
    }

    Repeater {
        model: root.cells
        delegate: Rectangle {
            id: sq
            required property var modelData
            required property int index
            x: root.labelW + Math.floor(index / 7) * root.step
            y: 16 + (index % 7) * root.step
            width: root.cell
            height: root.cell
            radius: 2
            visible: !modelData.future
            color: root.colorFor(modelData.level)
            opacity: root.opacityFor(modelData.level)
            border.width: hover.hovered ? 1 : 0
            border.color: Theme.textPrimary
            HoverHandler { id: hover }
            SxToolTip {
                visible: hover.hovered
                delay: 150
                text: sq.modelData.tokens > 0
                      ? (sq.modelData.requests === 1 ? qsTr("%1 tokens in 1 request, %2") : qsTr("%1 tokens in %3 requests, %2")).arg(root.fmt(sq.modelData.tokens)).arg(sq.modelData.label).arg(sq.modelData.requests)
                      : qsTr("No activity, %1").arg(sq.modelData.label)
            }
        }
    }

    // Legend
    Row {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        spacing: 3
        SxLabel { text: qsTr("Less"); muted: true; font.pixelSize: Theme.fontSizeXs; rightPadding: 3 }
        Repeater {
            model: 5
            delegate: Rectangle {
                required property int index
                width: root.cell; height: root.cell; radius: 2
                anchors.verticalCenter: parent.verticalCenter
                color: root.colorFor(index)
                opacity: root.opacityFor(index)
            }
        }
        SxLabel { text: qsTr("More"); muted: true; font.pixelSize: Theme.fontSizeXs; leftPadding: 3 }
    }
}
