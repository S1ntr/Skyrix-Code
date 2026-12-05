import QtQuick
import QtQuick.Layouts
import Skyrix

// Session panel → Context: how full the window is and, where the agent reports it
// (Claude Code), what fills it: the parts in one bar, a row per part, and what each
// group (memory files, MCP tools, skills, agents) holds. Only reported numbers.
ColumnLayout {
    id: root
    property var info: Sessions.contextInfo
    readonly property var detail: info.detail || ({})
    readonly property bool hasDetail: detail.categories !== undefined
    readonly property real window: hasDetail && detail.window > 0 ? detail.window : (info.window || 0)
    readonly property real used: hasDetail ? detail.total : (info.tokens !== undefined ? info.tokens : -1)
    readonly property real compactAt: hasDetail ? detail.compactAt : (info.autoCompactAt || 0)
    readonly property bool known: used >= 0 && window > 0
    readonly property real fraction: known ? Math.min(1, used / window) : 0
    readonly property var parts: hasDetail ? detail.categories.filter(c => c.kind === "used" && c.tokens > 0)
                                                .sort((a, b) => b.tokens - a.tokens) : []
    readonly property var reserved: hasDetail ? detail.categories.filter(c => c.kind === "buffer" && c.tokens > 0) : []
    readonly property var deferred: hasDetail ? detail.categories.filter(c => c.kind === "deferred" && c.tokens > 0) : []
    property real now: Date.now()

    function count(n) {
        return n >= 1e6 ? (n / 1e6).toFixed(n >= 1e7 ? 0 : 1).replace(/\.0$/, "") + "M"
             : n >= 1e3 ? (n / 1e3).toFixed(n >= 1e5 ? 0 : 1).replace(/\.0$/, "") + "k"
             : String(Math.round(n))
    }
    function pct(f) { return f <= 0 ? "0%" : f < 0.001 ? "<0.1%" : f < 0.1 ? (f * 100).toFixed(1) + "%" : Math.round(f * 100) + "%" }
    function ago(t) {
        if (!t) return ""
        const s = Math.max(0, (root.now - new Date(t).getTime()) / 1000)
        return s < 45 ? qsTr("just now") : s < 3600 ? qsTr("%1 min ago").arg(Math.round(s / 60)) : Qt.formatTime(new Date(t), "HH:mm")
    }

    spacing: Theme.spaceSm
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

    // How full: the figure, the amount, the bar.
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        SxLabel {
            text: root.known ? root.pct(root.fraction) : root.count(root.used)
            font.pixelSize: Theme.fontSizeXl
            font.weight: Theme.fontWeightSemibold
            font.features: { "tnum": 1 }
            color: root.fraction >= 0.95 ? Theme.danger : root.fraction >= 0.8 ? Theme.warning : Theme.textPrimary
        }
        SxLabel {
            Layout.alignment: Qt.AlignBaseline
            Layout.fillWidth: true
            text: root.known ? qsTr("%1 of %2").arg(root.count(root.used)).arg(root.count(root.window)) : qsTr("tokens")
            secondary: true
            font.features: { "tnum": 1 }
        }
    }
    SxContextBar {
        visible: root.known
        Layout.fillWidth: true
        window: root.window
        parts: root.hasDetail ? root.detail.categories : []
        used: root.used
        compactAt: root.compactAt
    }
    RowLayout {
        visible: root.known
        Layout.fillWidth: true
        SxLabel {
            Layout.fillWidth: true
            text: root.compactAt > 0 ? qsTr("Compacts at %1").arg(root.count(root.compactAt)) : ""
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.features: { "tnum": 1 }
        }
        SxLabel {
            text: qsTr("%1 free").arg(root.count(Math.max(0, root.window - root.used - (root.reserved.length ? root.reserved[0].tokens : 0))))
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.features: { "tnum": 1 }
        }
    }

    // A row per part: swatch, name, tokens, share of the window.
    component PartRow: RowLayout {
        id: part
        property color swatch
        property bool hatched: false
        property string name
        property real tokens
        property bool share: true
        property bool dim: false
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.sizeControlSm - 4
        spacing: Theme.spaceSm
        Rectangle {
            implicitWidth: 8
            implicitHeight: 8
            radius: 2
            color: part.hatched ? "transparent" : part.swatch
            border.width: part.hatched ? 1 : 0
            border.color: Theme.textMuted
        }
        SxLabel {
            Layout.fillWidth: true
            text: part.name
            font.pixelSize: Theme.fontSizeSm
            color: part.dim ? Theme.textSecondary : Theme.textPrimary
            elide: Text.ElideRight
        }
        SxLabel {
            text: root.count(part.tokens)
            font.pixelSize: Theme.fontSizeSm
            font.features: { "tnum": 1 }
            color: part.dim ? Theme.textSecondary : Theme.textPrimary
            horizontalAlignment: Text.AlignRight
        }
        SxLabel {
            Layout.preferredWidth: 44
            text: part.share && root.window > 0 ? root.pct(part.tokens / root.window) : "–"
            muted: true
            font.pixelSize: Theme.fontSizeXs
            font.features: { "tnum": 1 }
            horizontalAlignment: Text.AlignRight
        }
    }
    SxContextBar { id: swatches; visible: false }

    ColumnLayout {
        visible: root.hasDetail
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceXs
        spacing: 0
        Repeater {
            model: root.parts
            delegate: PartRow {
                required property var modelData
                swatch: swatches.colorFor(modelData.id)
                name: modelData.name
                tokens: modelData.tokens
            }
        }
        Repeater {
            model: root.reserved
            delegate: PartRow {
                required property var modelData
                hatched: true
                dim: true
                name: qsTr("Kept free for compacting")
                tokens: modelData.tokens
            }
        }
    }

    // Loaded only when the agent asks for them: not in the window yet.
    ColumnLayout {
        visible: root.deferred.length > 0
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceSm
        spacing: 0
        SxLabel { text: qsTr("On demand"); muted: true; font.pixelSize: Theme.fontSizeXs; Layout.bottomMargin: Theme.spaceXxs }
        Repeater {
            model: root.deferred
            delegate: PartRow {
                required property var modelData
                swatch: Theme.bgActive
                dim: true
                share: false
                name: modelData.name.replace(/\s*\(deferred\)$/i, "")
                tokens: modelData.tokens
            }
        }
    }

    // What each group holds, folded.
    component Group: ColumnLayout {
        id: group
        property string title
        property var items: []
        property bool open: false
        readonly property real total: items.reduce((s, i) => s + i.tokens, 0)
        visible: items.length > 0
        Layout.fillWidth: true
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.sizeControlSm
            radius: Theme.radiusSm
            color: groupMouse.containsMouse ? Theme.bgHover : "transparent"
            MouseArea { id: groupMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: group.open = !group.open }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spaceXxs
                anchors.rightMargin: Theme.spaceXxs
                spacing: Theme.spaceXs
                SxIcon {
                    name: "chevron-right"
                    size: Theme.sizeIconSm
                    color: Theme.textMuted
                    rotation: group.open ? 90 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.motionFast } }
                }
                SxLabel { text: group.title; font.pixelSize: Theme.fontSizeSm; Layout.fillWidth: true }
                SxLabel { text: String(group.items.length); muted: true; font.pixelSize: Theme.fontSizeXs; font.features: { "tnum": 1 } }
                SxLabel {
                    Layout.preferredWidth: 44
                    text: root.count(group.total)
                    secondary: true
                    font.pixelSize: Theme.fontSizeXs
                    font.features: { "tnum": 1 }
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
        Repeater {
            model: group.open ? group.items : []
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                Layout.leftMargin: Theme.sizeIconSm + Theme.spaceXs + Theme.spaceXxs
                Layout.rightMargin: Theme.spaceXxs
                Layout.preferredHeight: Theme.sizeControlSm - 6
                spacing: Theme.spaceSm
                SxLabel {
                    text: modelData.name
                    mono: true
                    font.pixelSize: Theme.fontSizeXs
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: group.width * 0.55
                }
                SxLabel {
                    Layout.fillWidth: true
                    text: modelData.detail || ""
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                    elide: Text.ElideRight
                }
                SxLabel {
                    Layout.preferredWidth: 44
                    text: root.count(modelData.tokens)
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                    font.features: { "tnum": 1 }
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
    }

    ColumnLayout {
        visible: root.hasDetail
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceSm
        spacing: 0
        Rectangle { Layout.fillWidth: true; Layout.bottomMargin: Theme.spaceXs; implicitHeight: 1; color: Theme.border }
        Group { title: qsTr("Memory files"); items: root.hasDetail ? root.detail.groups.memory : [] }
        Group { title: qsTr("MCP tools"); items: root.hasDetail ? root.detail.groups.mcp : [] }
        Group { title: qsTr("Skills"); items: root.hasDetail ? root.detail.groups.skills : [] }
        Group { title: qsTr("Agents"); items: root.hasDetail ? root.detail.groups.agents : [] }
    }

    SxLabel {
        Layout.fillWidth: true
        Layout.topMargin: Theme.spaceXs
        text: root.hasDetail ? qsTr("Counted by %1 · %2").arg(root.detail.by || qsTr("the agent")).arg(root.ago(root.detail.at))
            : root.info.ownContext ? qsTr("The breakdown appears after the next turn.")
            : qsTr("This source reports the total only.")
        muted: true
        font.pixelSize: Theme.fontSizeXs
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }
}
