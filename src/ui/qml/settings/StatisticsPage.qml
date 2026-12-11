import QtQuick
import QtCore
import QtQuick.Dialogs
import QtQuick.Layouts
import Skyrix

// Settings → Usage. Every model response is counted (tokens straight from
// the provider's usage report).
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    property int days: 30
    property string breakdown: "model" // model | source | project
    readonly property int rev: Stats.revision
    readonly property var summary: { rev; return Stats.summary(days) }
    readonly property var bars: { rev; return Stats.daily(days) }
    readonly property var rows: {
        rev
        return breakdown === "source" ? Stats.providers(days)
             : breakdown === "project" ? Stats.projects(days) : Stats.models(days)
    }
    readonly property var cells: { rev; return Stats.heatmap() }
    readonly property var months: { rev; return Stats.monthLabels() }
    readonly property var budget: { rev; Stats.budget; return Stats.budgetState() }
    readonly property bool empty: summary.requests === 0
    readonly property string periodUnit: {
        const unit = bars.length > 0 ? bars[0].unit : "day"
        return unit === "month" ? qsTr("Tokens per month") : unit === "week" ? qsTr("Tokens per week") : qsTr("Tokens per day")
    }

    function fmt(n) {
        if (n >= 1e9) return (n / 1e9).toFixed(1) + "B"
        if (n >= 1e6) return (n / 1e6).toFixed(n >= 1e8 ? 0 : 1) + "M"
        if (n >= 1e4) return Math.round(n / 1e3) + "k"
        return Number(n).toLocaleString(Qt.locale(), "f", 0)
    }
    function pct(x) { return Math.round(x * 100) + "%" }
    function money(x) { return "$" + Number(x).toFixed(2) }

    ColumnLayout {
        id: col
        width: page.width - Theme.sizeScrollGutter // the scroll bar keeps its own lane
        spacing: Theme.spaceLg

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Usage"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold; Layout.fillWidth: true }
            SxButton {
                objectName: "settings:export"
                text: qsTr("Export CSV")
                iconName: "download"
                variant: "ghost"
                enabled: !page.empty
                onClicked: { exportDialog.active = true; exportDialog.item.open() }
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
                                   : qsTr("%1 in, %2 out\n%3 from cache").arg(page.fmt(page.summary.input)).arg(page.fmt(page.summary.output)).arg(page.fmt(page.summary.cacheRead + page.summary.cacheWrite))
            }
            Tile {
                label: qsTr("Requests")
                value: page.fmt(page.summary.requests)
                detail: qsTr("%n active days this year", "", page.summary.activeDays || 0) + (page.summary.streak > 1 ? "\n" + qsTr("%n-day streak", "", page.summary.streak || 0) : "")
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

        // Tokens over the period
        Card {
            objectName: "settings:chart"
            ColumnLayout {
                width: parent.width
                spacing: Theme.spaceMd
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceMd
                    SxLabel { text: page.periodUnit; font.weight: Theme.fontWeightMedium; Layout.fillWidth: true }
                    Legend { label: qsTr("Input"); faded: true }
                    Legend { label: qsTr("Output") }
                }
                UsageChart {
                    Layout.fillWidth: true
                    bars: page.bars
                }
            }
        }

        // Monthly API budget
        Card {
            objectName: "settings:budget"
            readonly property color tone: page.budget.level >= 100 ? Theme.danger
                                        : page.budget.level >= 80 ? Theme.warning : Theme.textSecondary
            id: budgetCard
            ColumnLayout {
                width: parent.width
                spacing: Theme.spaceMd
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    Column {
                        Layout.fillWidth: true
                        spacing: 2
                        SxLabel { text: qsTr("Monthly API budget"); font.weight: Theme.fontWeightMedium }
                        SxLabel {
                            text: qsTr("API keys only, plans don't count")
                            muted: true
                            font.pixelSize: Theme.fontSizeXs
                        }
                    }
                    SxLabel { text: "$"; secondary: true }
                    SxTextField {
                        id: budgetField
                        objectName: "settings:budget-field"
                        implicitWidth: 104
                        placeholderText: qsTr("No limit")
                        horizontalAlignment: TextInput.AlignRight
                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                        validator: RegularExpressionValidator { regularExpression: /^\d{0,7}([.,]\d{0,2})?$/ }
                        text: Stats.budget > 0 ? Stats.budget.toFixed(2) : ""
                        onEditingFinished: {
                            const v = parseFloat(text.replace(",", "."))
                            Stats.budget = isNaN(v) ? 0 : v
                            text = Qt.binding(() => Stats.budget > 0 ? Stats.budget.toFixed(2) : "")
                        }
                    }
                }
                ColumnLayout {
                    visible: page.budget.budget > 0
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    RowLayout {
                        Layout.fillWidth: true
                        SxLabel {
                            Layout.fillWidth: true
                            text: qsTr("%1 of %2 in %3").arg(page.money(page.budget.spent)).arg(page.money(page.budget.budget)).arg(page.budget.month)
                                  + (page.budget.complete ? "" : " · " + qsTr("some requests had no price"))
                            font.pixelSize: Theme.fontSizeSm
                            font.features: { "tnum": 1 }
                        }
                        SxLabel {
                            text: page.pct(page.budget.fraction)
                            color: budgetCard.tone
                            font.pixelSize: Theme.fontSizeSm
                            font.weight: Theme.fontWeightMedium
                            font.features: { "tnum": 1 }
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 6
                        Rectangle { anchors.fill: parent; radius: 3; color: Theme.bgActive }
                        Rectangle {
                            width: parent.width * Math.min(1, page.budget.fraction)
                            height: parent.height
                            radius: 3
                            color: budgetCard.tone
                            Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                        }
                        Rectangle { // 80 % mark
                            x: parent.width * 0.8
                            width: 1
                            height: parent.height
                            color: Theme.bgApp
                        }
                    }
                }
            }
        }

        // Activity
        Card {
            objectName: "settings:activity"
            ColumnLayout {
                id: actCol
                width: parent.width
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
        Card {
            objectName: "settings:by-model"
            ColumnLayout {
                width: parent.width
                spacing: Theme.spaceXs
                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: Theme.spaceSm
                    spacing: Theme.spaceSm // as the rows: the headings sit over their numbers
                    SxSegmented {
                        objectName: "settings:breakdown"
                        options: [{ id: "model", label: qsTr("Model") }, { id: "source", label: qsTr("Source") },
                                  { id: "project", label: qsTr("Project") }]
                        currentId: page.breakdown
                        onPicked: (id) => page.breakdown = id
                    }
                    Item { Layout.fillWidth: true }
                    SxLabel { text: qsTr("Requests"); muted: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight }
                    SxLabel { text: qsTr("Cost"); muted: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight }
                    SxLabel { text: qsTr("Tokens"); muted: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight }
                    Item { Layout.preferredWidth: page.width < 700 ? 72 : 140 }
                }
                SxLabel {
                    visible: page.rows.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.spaceSm
                    Layout.bottomMargin: Theme.spaceSm
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    muted: true
                    text: qsTr("Nothing counted in this period.")
                }
                Repeater {
                    model: page.rows
                    delegate: RowLayout {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        spacing: Theme.spaceSm
                        ProviderLogo {
                            size: 20
                            logo: row.modelData.logo || ""
                            monogram: row.modelData.monogram || ""
                        }
                        // Name, then what it ran on (a model) or where it lives (a project).
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: Theme.spaceSm
                            SxLabel {
                                text: row.modelData.name
                                font.pixelSize: Theme.fontSizeSm
                                // Full name first; it shrinks (elided) only once the detail is gone.
                                // Fills, or a layout never shrinks it and a long name pushes
                                // the numbers out of the card.
                                Layout.fillWidth: true
                                Layout.preferredWidth: implicitWidth
                                Layout.maximumWidth: Math.ceil(implicitWidth)
                                Layout.minimumWidth: Math.min(implicitWidth, 64)
                                HoverHandler { id: nameHover }
                                SxToolTip { visible: nameHover.hovered && page.breakdown === "model"; text: row.modelData.key }
                            }
                            SxLabel {
                                text: row.modelData.providerName || ""
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 0
                            }
                        }
                        SxLabel { text: page.fmt(row.modelData.requests); secondary: true; font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight; font.features: { "tnum": 1 } }
                        SxLabel {
                            // Plans through official CLIs aren't billed per request.
                            text: row.modelData.cost > 0 ? page.money(row.modelData.cost) : "–"
                            secondary: true
                            font.pixelSize: Theme.fontSizeSm
                            Layout.preferredWidth: 72
                            horizontalAlignment: Text.AlignRight
                            font.features: { "tnum": 1 }
                        }
                        SxLabel { text: page.fmt(row.modelData.tokens); font.pixelSize: Theme.fontSizeSm; Layout.preferredWidth: 72; horizontalAlignment: Text.AlignRight; font.features: { "tnum": 1 } }
                        Item {
                            Layout.preferredWidth: page.width < 700 ? 72 : 140
                            Layout.preferredHeight: 6
                            Rectangle { anchors.fill: parent; radius: 3; color: Theme.bgActive }
                            Rectangle { width: parent.width * row.modelData.share; height: parent.height; radius: 3; color: Theme.textSecondary }
                        }
                    }
                }
            }
        }
    }

    // Native save dialog, created on first use (headless runs never instantiate one).
    Loader {
        id: exportDialog
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Export usage")
                fileMode: FileDialog.SaveFile
                defaultSuffix: "csv"
                nameFilters: [qsTr("CSV files (*.csv)")]
                currentFile: StandardPaths.writableLocation(StandardPaths.DocumentsLocation) + "/skyrix-usage-" + Qt.formatDate(new Date(), "yyyy-MM-dd") + ".csv"
                onAccepted: {
                    if (Stats.exportCsv(page.days, selectedFile))
                        Workspace.toastRequested(qsTr("Usage exported"), "success")
                    else
                        Workspace.toastRequested(qsTr("Couldn't write the file"), "danger")
                }
            }
        }
    }

    component Card: Rectangle {
        default property alias content: inner.data
        Layout.fillWidth: true
        implicitHeight: inner.childrenRect.height + 2 * Theme.spaceLg
        radius: Theme.radiusLg
        color: "transparent"
        border.width: 1
        border.color: Theme.border
        Item {
            id: inner
            anchors.fill: parent
            anchors.margins: Theme.spaceLg
        }
    }

    component Legend: Row {
        property string label
        property bool faded: false
        spacing: Theme.spaceXs + 2
        Rectangle { width: 8; height: 8; radius: 2; color: Theme.accent; opacity: parent.faded ? 0.35 : 1; anchors.verticalCenter: parent.verticalCenter }
        SxLabel { text: parent.label; secondary: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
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
