import QtQuick
import QtQuick.Layouts
import Skyrix

// Info panel → Context: how full the window is and, where the agent reports it
// (Claude Code), what fills it. In Skyrix's own terms: one capacity line (used, free,
// kept for compacting), the parts ranked as bars in graphite with the conversation in
// the signal colour, and the groups behind them as chips. Only reported numbers.
ColumnLayout {
    id: root
    property var info: Sessions.contextInfo
    // Its own "Context" title; off where a section head above already names it.
    property bool showTitle: true
    readonly property var detail: info.detail || ({})
    readonly property bool hasDetail: detail.categories !== undefined
    readonly property real window: hasDetail && detail.window > 0 ? detail.window : (info.window || 0)
    readonly property real used: hasDetail ? detail.total : (info.tokens !== undefined ? info.tokens : -1)
    readonly property real compactAt: hasDetail ? detail.compactAt : (info.autoCompactAt || 0)
    readonly property bool sent: used >= 0
    // Counted here from the conversation: the source has not reported it yet.
    readonly property bool estimated: !hasDetail && info.estimated === true
    function approx(text) { return estimated && text.charAt(0) !== "<" ? "≈" + text : text }
    readonly property bool known: sent && window > 0
    readonly property real fraction: known ? Math.min(1, used / window) : 0
    // Of the bar, never more than all of it: another session's numbers arrive one after the
    // other, and an old reserve over a window not known (0) made millions of dots.
    function share(tokens) { return window > 0 ? Math.max(0, Math.min(1, tokens / window)) : 0 }
    readonly property var parts: hasDetail ? detail.categories.filter(c => c.kind === "used" && c.tokens > 0)
                                                .sort((a, b) => b.tokens - a.tokens) : []
    readonly property real largest: parts.length > 0 ? parts[0].tokens : 1
    readonly property real reserved: sum("buffer")
    readonly property real onDemand: sum("deferred")
    readonly property real free: Math.max(0, window - used - reserved)
    readonly property color tone: fraction >= 0.95 ? Theme.danger : fraction >= 0.8 ? Theme.warning : Theme.accent
    property string openGroup: "" // memory | mcp | skills | agents
    property real now: Date.now()

    function sum(kind) {
        if (!hasDetail) return 0
        return detail.categories.filter(c => c.kind === kind).reduce((s, c) => s + c.tokens, 0)
    }
    function count(n) {
        return n >= 1e6 ? (n / 1e6).toFixed(n >= 1e7 ? 0 : 1).replace(/\.0$/, "") + "M"
             : n >= 1e3 ? (n / 1e3).toFixed(n >= 1e5 ? 0 : 1).replace(/\.0$/, "") + "k"
             : String(Math.round(n))
    }
    function pct(f) { return f <= 0 ? "0%" : f < 0.01 ? "<1%" : Math.round(f * 100) + "%" }
    function ago(t) {
        if (!t) return ""
        const s = Math.max(0, (root.now - new Date(t).getTime()) / 1000)
        return s < 45 ? qsTr("just now") : s < 3600 ? qsTr("%1 min ago").arg(Math.round(s / 60)) : Qt.formatTime(new Date(t), "HH:mm")
    }

    spacing: 0
    // Asks again whenever it is shown or the context moved (the manager skips repeats).
    onVisibleChanged: if (visible) Sessions.refreshContextDetail()
    Component.onCompleted: if (visible) Sessions.refreshContextDetail()
    Connections {
        target: Sessions
        function onContextChanged() { if (root.visible) Sessions.refreshContextDetail() }
    }
    Timer { interval: 30000; repeat: true; running: root.visible && root.hasDetail; onTriggered: root.now = Date.now() }

    // Title and the model it describes.
    RowLayout {
        visible: root.showTitle
        Layout.fillWidth: true
        spacing: Theme.spaceSm
        SxLabel { text: qsTr("Context"); secondary: true; Layout.fillWidth: true }
        SxLabel {
            text: root.info.modelName || ""
            muted: true
            font.pixelSize: Theme.fontSizeXs
            elide: Text.ElideRight
        }
    }

    // The figure, and the three amounts that make up the window.
    RowLayout {
        visible: root.sent
        Layout.fillWidth: true
        Layout.topMargin: root.showTitle ? Theme.spaceSm : 0
        spacing: Theme.spaceLg
        SxLabel {
            Layout.alignment: Qt.AlignBottom
            text: root.approx(root.known ? root.pct(root.fraction) : root.count(root.used))
            font.pixelSize: Theme.fontSizeXl + 8
            font.weight: Theme.fontWeightSemibold
            font.features: { "tnum": 1 }
            color: root.fraction >= 0.8 ? root.tone : Theme.textPrimary
        }
        component Figure: ColumnLayout {
            property string label
            property string value
            spacing: 0
            Layout.alignment: Qt.AlignBottom
            SxLabel { text: parent.value; font.pixelSize: Theme.fontSizeSm; font.weight: Theme.fontWeightMedium; font.features: { "tnum": 1 } }
            SxLabel { text: parent.label; muted: true; font.pixelSize: Theme.fontSizeXs }
        }
        Figure { visible: root.known; label: qsTr("used"); value: root.approx(root.count(root.used)) }
        Figure { visible: root.known; label: qsTr("free"); value: root.count(root.free) }
        Figure { visible: root.known; label: qsTr("window"); value: root.count(root.window) }
        Item { Layout.fillWidth: true }
    }

    // Capacity: used in the signal colour, kept for compacting dotted, free empty;
    // a notch where the agent compacts by itself.
    Item {
        visible: root.known
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceMd
        implicitHeight: 10
        Rectangle {
            id: capacity
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            height: 4
            radius: 2
            color: Theme.bgActive
            Rectangle {
                width: Math.max(root.fraction > 0 ? 4 : 0, capacity.width * root.fraction)
                height: parent.height
                radius: 2
                color: root.tone
                Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
            }
            Row {
                id: reserve
                visible: root.reserved > 0
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: capacity.width * root.share(root.reserved)
                spacing: 3
                clip: true
                Repeater {
                    model: Math.floor(reserve.width / 5)
                    delegate: Rectangle { width: 2; height: 2; radius: 1; color: Theme.textMuted }
                }
            }
        }
        Rectangle {
            visible: root.compactAt > 0
            x: Math.round(parent.width * root.share(root.compactAt)) - 1
            width: 2
            height: parent.height
            radius: 1
            color: Theme.textSecondary
        }
    }
    SxLabel {
        visible: root.known && root.compactAt > 0
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceXs
        text: root.reserved > 0
              ? qsTr("Compacts at %1 · %2 kept for it").arg(root.count(root.compactAt)).arg(root.count(root.reserved))
              : qsTr("Compacts at %1").arg(root.count(root.compactAt))
        muted: true
        font.pixelSize: Theme.fontSizeXs
        font.features: { "tnum": 1 }
    }

    // What it holds, largest first: each part a bar against the largest one.
    ColumnLayout {
        visible: root.parts.length > 0
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceLg
        spacing: Theme.spaceSm + 2
        Repeater {
            model: root.parts
            delegate: ColumnLayout {
                id: part
                required property var modelData
                readonly property bool conversation: modelData.id === "messages"
                Layout.fillWidth: true
                spacing: Theme.spaceXxs + 1
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    SxLabel {
                        Layout.fillWidth: true
                        text: part.modelData.name
                        font.pixelSize: Theme.fontSizeSm
                        color: part.conversation ? Theme.textPrimary : Theme.textSecondary
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        text: root.count(part.modelData.tokens)
                        font.pixelSize: Theme.fontSizeSm
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 3
                    radius: 1.5
                    color: "transparent"
                    Rectangle {
                        width: Math.max(3, parent.width * part.modelData.tokens / root.largest)
                        height: parent.height
                        radius: 1.5
                        color: part.conversation ? Theme.accent : Theme.textMuted
                        opacity: part.conversation ? 1 : 0.7
                        Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                    }
                }
            }
        }
        SxLabel {
            visible: root.onDemand > 0
            Layout.fillWidth: true
            text: qsTr("+ %1 of tools load when the agent needs them").arg(root.count(root.onDemand))
            muted: true
            font.pixelSize: Theme.fontSizeXs
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }

    // The groups behind the parts, as chips; one opens at a time.
    Flow {
        visible: root.hasDetail
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceLg
        spacing: Theme.spaceXs
        Repeater {
            model: root.hasDetail ? [
                { key: "memory", name: qsTr("Memory"), items: root.detail.groups.memory },
                { key: "mcp", name: qsTr("MCP tools"), items: root.detail.groups.mcp },
                { key: "skills", name: qsTr("Skills"), items: root.detail.groups.skills },
                { key: "agents", name: qsTr("Agents"), items: root.detail.groups.agents }
            ].filter(g => g.items.length > 0) : []
            delegate: Rectangle {
                id: chip
                required property var modelData
                readonly property bool open: root.openGroup === modelData.key
                implicitWidth: chipRow.implicitWidth + 2 * Theme.spaceSm
                implicitHeight: Theme.sizeControlSm
                radius: height / 2
                color: open ? Theme.bgActive : chipMouse.containsMouse ? Theme.bgHover : "transparent"
                border.width: 1
                border.color: open ? Theme.borderStrong : Theme.border
                Row {
                    id: chipRow
                    anchors.centerIn: parent
                    spacing: Theme.spaceXs
                    SxLabel { text: chip.modelData.name; font.pixelSize: Theme.fontSizeXs; color: chip.open ? Theme.textPrimary : Theme.textSecondary }
                    SxLabel { text: chip.modelData.items.length; font.pixelSize: Theme.fontSizeXs; muted: true; font.features: { "tnum": 1 } }
                }
                MouseArea {
                    id: chipMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.openGroup = chip.open ? "" : chip.modelData.key
                }
            }
        }
    }
    // The open group: name, where it comes from, tokens.
    Rectangle {
        readonly property var items: root.hasDetail && root.openGroup.length > 0 ? (root.detail.groups[root.openGroup] || []) : []
        visible: items.length > 0
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceSm
        implicitHeight: groupList.implicitHeight + 2 * Theme.spaceSm
        radius: Theme.radiusMd
        color: Theme.bgSurface
        border.width: 1
        border.color: Theme.border
        ColumnLayout {
            id: groupList
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spaceSm
            spacing: Theme.spaceXxs
            Repeater {
                model: parent.parent.items
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm
                    SxLabel {
                        text: modelData.name
                        mono: true
                        font.pixelSize: Theme.fontSizeXs
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: groupList.width * 0.6
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: modelData.detail || ""
                        muted: true
                        font.pixelSize: Theme.fontSizeXs
                        elide: Text.ElideRight
                    }
                    SxLabel {
                        text: root.count(modelData.tokens)
                        secondary: true
                        font.pixelSize: Theme.fontSizeXs
                        font.features: { "tnum": 1 }
                    }
                }
            }
        }
    }

    SxLabel {
        Layout.fillWidth: true
        Layout.topMargin: root.sent ? Theme.spaceMd : 0
        text: !root.sent ? qsTr("Nothing sent yet. The meter fills as the conversation grows.")
            : root.hasDetail ? qsTr("Counted by %1 · %2").arg(root.detail.by || qsTr("the agent")).arg(root.ago(root.detail.at))
            : root.estimated ? qsTr("Estimated from the conversation until %1 reports it.").arg(root.info.source || qsTr("the agent"))
            : root.info.ownContext ? qsTr("What fills it appears after the next turn.")
            : qsTr("This source reports the total only.")
        muted: true
        font.pixelSize: Theme.fontSizeXs
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }
}
