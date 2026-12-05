import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// How full the session's context window is: a ring and the percentage in the composer;
// a click shows the numbers (used / window, free, where it compacts on its own) and
// compacts on request. Numbers only as the model's API reports them, never guessed.
T.AbstractButton {
    id: root
    property var info: Sessions.contextInfo
    readonly property real tokens: info.tokens !== undefined ? info.tokens : -1
    readonly property real window: info.window || 0
    readonly property bool sent: tokens >= 0
    readonly property bool known: sent && window > 0
    readonly property real fraction: known ? Math.min(1, tokens / window) : 0
    readonly property real compactAt: info.autoCompactAt || 0
    readonly property color tone: fraction >= 0.95 ? Theme.danger : fraction >= 0.8 ? Theme.warning : Theme.textSecondary
    property bool compactLabel: false // the percentage next to the ring (wide composer)

    function shortCount(n) {
        return n >= 1e6 ? (n / 1e6).toFixed(n >= 1e7 ? 0 : 1).replace(/\.0$/, "") + "M"
             : n >= 1e3 ? (n / 1e3).toFixed(n >= 1e5 ? 0 : 1).replace(/\.0$/, "") + "k"
             : String(Math.round(n))
    }
    function full(n) { return Number(Math.round(n)).toLocaleString(Qt.locale(), "f", 0) }
    function pct(f) { return (f > 0 && f < 0.01 ? "<1" : Math.round(f * 100)) + "%" }

    implicitHeight: Theme.sizeControlSm + 2
    implicitWidth: row.implicitWidth + 2 * Theme.spaceSm
    hoverEnabled: true
    Accessible.name: qsTr("Context window")
    onClicked: pop.visible ? pop.close() : pop.open()

    background: Rectangle {
        radius: Theme.radiusSm
        color: pop.visible ? Theme.bgActive : root.hovered ? Theme.bgHover : "transparent"
    }
    contentItem: Item {
        Row {
            id: row
            anchors.centerIn: parent
            spacing: Theme.spaceXs + 1
            SxProgressRing {
                anchors.verticalCenter: parent.verticalCenter
                size: 14
                thickness: 2
                value: root.known ? root.fraction : -1
            }
            SxLabel {
                visible: root.compactLabel && root.sent
                anchors.verticalCenter: parent.verticalCenter
                text: root.known ? root.pct(root.fraction) : root.shortCount(root.tokens)
                font.pixelSize: Theme.fontSizeSm
                font.features: { "tnum": 1 }
                color: root.known && root.fraction >= 0.8 ? root.tone
                     : root.hovered || pop.visible ? Theme.textPrimary : Theme.textSecondary
            }
        }
    }
    SxToolTip {
        visible: root.hovered && !pop.visible
        text: !root.sent ? qsTr("Context window")
            : root.known ? qsTr("Context: %1 of %2 tokens").arg(root.shortCount(root.tokens)).arg(root.shortCount(root.window))
            : qsTr("Context: %1 tokens").arg(root.shortCount(root.tokens))
    }

    // Dev hook (--open popover:context).
    Connections {
        target: Workspace
        function onDevOpen(what) { if (what === "context" && root.visible) pop.open() }
    }

    T.Popup {
        id: pop
        // Above the composer, right edge on the button's.
        width: 300
        x: Math.min(0, root.width - width)
        y: -height - Theme.spaceSm
        padding: Theme.spaceLg
        implicitHeight: body.implicitHeight + topPadding + bottomPadding
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        background: SxPopupBackground { radius: Theme.radiusLg }
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }

        contentItem: ColumnLayout {
            id: body
            spacing: Theme.spaceMd

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: pop.availableWidth
                    spacing: 2
                    SxLabel { text: qsTr("Context window"); font.weight: Theme.fontWeightMedium }
                    // Model and where it runs, as people name them ("Opus 5.5 · Claude plan").
                    SxLabel {
                        visible: text.length > 0
                        Layout.fillWidth: true
                        text: [root.info.modelName || "", root.info.source || ""].filter(s => s.length > 0).join(" · ")
                        secondary: true
                        font.pixelSize: Theme.fontSizeXs
                    }
                }
                // The window's size, when the model reports it.
                Rectangle {
                    visible: root.window > 0
                    Layout.alignment: Qt.AlignTop
                    implicitWidth: windowLabel.implicitWidth + 2 * Theme.spaceSm
                    implicitHeight: windowLabel.implicitHeight + 4
                    radius: Theme.radiusSm
                    color: Theme.bgActive
                    SxLabel {
                        id: windowLabel
                        anchors.centerIn: parent
                        text: qsTr("%1 window").arg(root.shortCount(root.window))
                        font.pixelSize: Theme.fontSizeXs
                        font.features: { "tnum": 1 }
                        secondary: true
                    }
                }
            }

            // The figure that matters, then the bar with the point where it compacts.
            ColumnLayout {
                visible: root.sent
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                RowLayout {
                    spacing: Theme.spaceXs
                    SxLabel {
                        text: root.known ? root.pct(root.fraction) : root.shortCount(root.tokens)
                        font.pixelSize: Theme.fontSizeXl
                        font.weight: Theme.fontWeightSemibold
                        font.features: { "tnum": 1 }
                        color: root.known && root.fraction >= 0.8 ? root.tone : Theme.textPrimary
                    }
                    SxLabel {
                        Layout.alignment: Qt.AlignBaseline
                        text: root.known ? qsTr("used") : qsTr("tokens used")
                        secondary: true
                    }
                }
                Item {
                    visible: root.known
                    Layout.fillWidth: true
                    implicitHeight: 6
                    Rectangle { anchors.fill: parent; radius: 3; color: Theme.bgActive }
                    Rectangle {
                        width: Math.max(root.fraction > 0 ? 3 : 0, parent.width * root.fraction)
                        height: parent.height
                        radius: 3
                        color: root.tone
                        Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                    }
                    // Where it compacts by itself.
                    Rectangle {
                        visible: root.compactAt > 0
                        x: Math.round(parent.width * root.compactAt / root.window) - 1
                        y: -2
                        width: 2
                        height: parent.height + 4
                        radius: 1
                        color: Theme.textMuted
                    }
                }
            }

            // The numbers.
            GridLayout {
                visible: root.sent
                Layout.fillWidth: true
                columns: 2
                rowSpacing: Theme.spaceXs + 1
                columnSpacing: Theme.spaceMd
                component Key: SxLabel { secondary: true; font.pixelSize: Theme.fontSizeSm; Layout.fillWidth: true }
                component Val: SxLabel { font.pixelSize: Theme.fontSizeSm; font.features: { "tnum": 1 }; Layout.alignment: Qt.AlignRight }

                Key { text: qsTr("Used") }
                Val { text: root.known ? qsTr("%1 / %2").arg(root.full(root.tokens)).arg(root.full(root.window)) : root.full(root.tokens) }
                Key { visible: root.known; text: qsTr("Free") }
                Val { visible: root.known; text: root.full(Math.max(0, root.window - root.tokens)) }
                Key { visible: root.compactAt > 0; text: qsTr("Compacts at") }
                Val { visible: root.compactAt > 0; text: qsTr("%1 · %2").arg(root.shortCount(root.compactAt)).arg(root.pct(root.compactAt / root.window)) }
            }

            SxLabel {
                visible: !root.sent || !root.known
                Layout.fillWidth: true
                text: !root.sent ? qsTr("Nothing sent yet. The meter fills as the conversation grows.")
                                 : qsTr("This model does not report the size of its context window.")
                secondary: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            // Compaction: only where Skyrix does it (an official CLI compacts on its own).
            Rectangle { visible: root.sent; Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }

            SxLabel {
                visible: root.sent && root.info.ownContext === true
                Layout.fillWidth: true
                text: qsTr("Compacted automatically by the agent when the window fills.")
                muted: true
                font.pixelSize: Theme.fontSizeXs
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            RowLayout {
                visible: root.sent && root.info.ownContext !== true
                Layout.fillWidth: true
                spacing: Theme.spaceSm
                SxLabel {
                    Layout.fillWidth: true
                    text: root.info.canCompact ? qsTr("Summarise the conversation so far and continue from the summary.")
                        : root.info.running ? qsTr("Available when the agent is idle.")
                        : qsTr("Connect this model's provider to compact.")
                    muted: true
                    font.pixelSize: Theme.fontSizeXs
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
                SxButton {
                    text: qsTr("Compact")
                    iconName: "chevrons-in"
                    variant: "secondary"
                    enabled: root.info.canCompact === true
                    onClicked: { pop.close(); Sessions.compact() }
                }
            }
        }
    }
}
