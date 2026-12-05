import QtQuick
import QtQuick.Layouts
import Skyrix

// Settings → Statistics. Every model response is counted (tokens straight from
// the provider's usage report).
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    property int days: 30
    readonly property int rev: Stats.revision
    readonly property var summary: { rev; return Stats.summary(days) }
    readonly property var byModel: { rev; return Stats.models(days) }
    readonly property var byProvider: { rev; return Stats.providers(days) }
    readonly property var cells: { rev; return Stats.heatmap() }
    readonly property var months: { rev; return Stats.monthLabels() }
    readonly property bool empty: summary.requests === 0

    function fmt(n) {
        if (n >= 1e9) return (n / 1e9).toFixed(1) + "B"
        if (n >= 1e6) return (n / 1e6).toFixed(n >= 1e8 ? 0 : 1) + "M"
        if (n >= 1e4) return Math.round(n / 1e3) + "k"
        return Number(n).toLocaleString(Qt.locale(), "f", 0)
    }
    function pct(x) { return Math.round(x * 100) + "%" }

    ColumnLayout {
        id: col
        width: page.width
        spacing: Theme.spaceLg

        RowLayout {
            Layout.fillWidth: true
            Column {
                Layout.fillWidth: true
                spacing: Theme.spaceXs
                SxLabel { text: qsTr("Usage"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            }
            SxSegmented {
                objectName: "settings:period"
                options: [{ id: "7", label: qsTr("7 days") }, { id: "30", label: qsTr("30 days") },
                          { id: "365", label: qsTr("Year") }, { id: "0", label: qsTr("All time") }]
                currentId: "" + page.days
                onPicked: (id) => page.days = parseInt(id)
            }
        }

        // Tiles
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 780 ? 2 : 4 // names need room: two per row in a smaller window
            columnSpacing: Theme.spaceSm
            rowSpacing: Theme.spaceSm

            Tile {
                label: qsTr("Tokens")
                value: page.fmt(page.summary.tokens)
                detail: page.empty ? qsTr("No requests yet")
                                   : qsTr("%1 in, %2 out
%3 from cache").arg(page.fmt(page.summary.input)).arg(page.fmt(page.summary.output)).arg(page.fmt(page.summary.cacheRead + page.summary.cacheWrite))
            }
            Tile {
                label: qsTr("Requests")
                value: page.fmt(page.summary.requests)
                detail: (page.summary.activeDays === 1 ? qsTr("1 active day this year") : qsTr("%1 active days this year").arg(page.summary.activeDays)) + (page.summary.streak > 1 ? "
" + qsTr("%1-day streak").arg(page.summary.streak) : "")
            }
            Tile {
                label: qsTr("Most used model")
                value: page.summary.topModelName || "–"
                isName: true
                detail: page.empty ? "" : qsTr("%1 of tokens").arg(page.pct(page.summary.topModelShare))
                logo: page.summary.topModelLogo || ""
                monogram: page.summary.topModelMonogram || ""
            }
            Tile {
                label: qsTr("Most used provider")
                value: page.summary.topProviderName || "–"
                isName: true
                detail: page.empty ? "" : qsTr("%1 of tokens").arg(page.pct(page.summary.topProviderShare))
                logo: page.summary.topProviderLogo || ""
                monogram: page.summary.topProviderMonogram || ""
            }
        }

        // Activity
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: actCol.implicitHeight + 2 * Theme.spaceLg
            radius: Theme.radiusLg
            color: "transparent"
            border.width: 1
            border.color: Theme.border
            objectName: "settings:activity"
            ColumnLayout {
                id: actCol
                anchors.fill: parent
                anchors.margins: Theme.spaceLg
                spacing: Theme.spaceMd
                RowLayout {
                    Layout.fillWidth: true
                    SxLabel { text: qsTr("Activity"); font.weight: Theme.fontWeightMedium; Layout.fillWidth: true }
                    SxLabel { text: qsTr("Last 12 months"); muted: true; font.pixelSize: Theme.fontSizeSm }
                }
                ActivityHeatmap {
                    Layout.alignment: Qt.AlignHCenter
                    cells: page.cells
                    months: page.months
                    cell: Math.max(7, Math.min(11, Math.floor((actCol.width - 26) / 53) - 3))
                }
            }
        }

        // Breakdown
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: bdCol.implicitHeight + 2 * Theme.spaceLg
            radius: Theme.radiusLg
            color: "transparent"
            border.width: 1
            border.color: Theme.border
            objectName: "settings:by-model"
            ColumnLayout {
                id: bdCol
                anchors.fill: parent
                anchors.margins: Theme.spaceLg
                spacing: Theme.spaceXs
                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: Theme.spaceXs
                    SxLabel { text: qsTr("By model"); font.weight: Theme.fontWeightMedium; Layout.fillWidth: true }
                    SxLabel { text: qsTr("Requests"); muted: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight }
                    SxLabel { text: qsTr("Tokens"); muted: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight }
                    Item { Layout.preferredWidth: 140 }
                }
                SxLabel {
                    visible: page.byModel.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.spaceSm
                    Layout.bottomMargin: Theme.spaceSm
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    text: qsTr("Nothing counted in this period. Every message you send to a model shows up here with its input, output and cached tokens.")
                }
                Repeater {
                    model: page.byModel
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        spacing: Theme.spaceSm
                        ProviderLogo {
                            size: 20
                            logo: modelData.logo
                            monogram: modelData.monogram
                        }
                        // Name, then the source it ran on (the same model can come from several).
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spaceSm
                            SxLabel {
                                text: modelData.name
                                font.pixelSize: Theme.fontSizeSm
                                Layout.maximumWidth: implicitWidth
                                Layout.fillWidth: true
                                HoverHandler { id: nameHover }
                                SxToolTip { visible: nameHover.hovered; text: modelData.key }
                            }
                            SxLabel {
                                text: modelData.providerName
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                Layout.fillWidth: true
                            }
                        }
                        SxLabel { text: page.fmt(modelData.requests); secondary: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight; font.features: { "tnum": 1 } }
                        SxLabel { text: page.fmt(modelData.tokens); font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight; font.features: { "tnum": 1 } }
                        Item {
                            Layout.preferredWidth: 140
                            Layout.preferredHeight: 6
                            Rectangle { anchors.fill: parent; radius: 3; color: Theme.bgActive }
                            Rectangle { width: parent.width * modelData.share; height: parent.height; radius: 3; color: Theme.textSecondary }
                        }
                    }
                }
            }
        }

    }

    component Tile: Rectangle {
        id: tile
        property string label
        property string value
        property string detail
        property bool isName: false // a name, not a number: smaller, so it fits half-width windows
        property string logo: ""
        property string monogram: ""
        Layout.fillWidth: true
        Layout.fillHeight: true // tiles of a row line up
        Layout.preferredWidth: 1
        implicitHeight: Math.max(100, tileCol.implicitHeight + 2 * Theme.spaceMd)
        radius: Theme.radiusLg
        color: Theme.bgSurface
        border.width: 1
        border.color: Theme.border
        Column {
            id: tileCol
            anchors.fill: parent
            anchors.margins: Theme.spaceMd
            spacing: Theme.spaceXs
            SxLabel { text: tile.label; muted: true; font.pixelSize: Theme.fontSizeSm }
            Row {
                width: parent.width
                spacing: Theme.spaceSm
                ProviderLogo { visible: tile.logo.length > 0 || tile.monogram.length > 0; size: 22; logo: tile.logo; monogram: tile.monogram; anchors.verticalCenter: parent.verticalCenter }
                SxLabel {
                    id: valueLabel
                    width: parent.width - (tile.logo.length > 0 || tile.monogram.length > 0 ? 22 + parent.spacing : 0)
                    height: 30
                    verticalAlignment: Text.AlignVCenter
                    text: tile.value
                    font.pixelSize: tile.isName ? Theme.fontSizeLg : Theme.fontSize2xl
                    font.weight: Theme.fontWeightSemibold
                    font.features: { "tnum": 1 }
                    HoverHandler { id: valueHover }
                    SxToolTip { visible: valueHover.hovered && valueLabel.truncated; text: tile.value }
                }
            }
            SxLabel { width: parent.width; text: tile.detail; secondary: true; font.pixelSize: Theme.fontSizeXs; wrapMode: Text.Wrap; elide: Text.ElideNone; maximumLineCount: 2; lineHeight: 1.15 }
        }
    }
}
