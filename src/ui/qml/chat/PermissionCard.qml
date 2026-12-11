import QtQuick
import QtQuick.Layouts
import Skyrix

// A tool call waiting for the user's decision. Docked above the composer, where
// the user's attention already is, so it never covers the transcript it refers to.
// request: {id, tool, title, preview, kind: read|edit|execute, outside, agent}
Rectangle {
    id: root
    property var request: ({})
    signal allow()
    signal allowSession()
    signal deny()

    readonly property bool active: request && request.id !== undefined
    readonly property string kind: active ? request.kind : ""

    visible: active
    implicitHeight: visible ? col.implicitHeight + 2 * Theme.spaceMd : 0
    radius: Theme.radiusLg
    color: Theme.bgSurface
    border.width: 1
    border.color: Theme.borderStrong

    // The agent is blocked on the user: the signal line says "your move".
    SxSignalLine {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: root.radius
        anchors.rightMargin: root.radius
        anchors.topMargin: -1
        running: root.visible
    }

    // Never takes focus by itself: the user may be typing in the composer, and a
    // stray Enter must not approve a command. Keys work once the card is clicked
    // or tabbed to.
    activeFocusOnTab: true
    readonly property bool focused: activeFocus || allowBtn.activeFocus
    Keys.onReturnPressed: root.allow()
    Keys.onEnterPressed: root.allow()
    Keys.onEscapePressed: root.deny()
    TapHandler { onTapped: root.forceActiveFocus() }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: Theme.spaceMd
        spacing: Theme.spaceSm

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxIcon {
                name: root.kind === "execute" ? "terminal" : root.kind === "edit" ? "file-diff" : root.kind === "network" ? "globe" : "eye"
                size: Theme.sizeIconMd
                color: Theme.textSecondary
            }
            SxLabel {
                text: root.kind === "execute" ? qsTr("Run this command?")
                    : root.kind === "edit" ? qsTr("Apply this change?")
                    : root.kind === "network" ? qsTr("Open this web page?")
                    : qsTr("Read outside the project?")
                font.weight: Theme.fontWeightMedium
            }
            // A subagent of this session is asking.
            SxLabel {
                visible: root.active && (root.request.agent || "").length > 0
                text: visible ? qsTr("from %1").arg(root.request.agent) : ""
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
            SxLabel {
                Layout.fillWidth: true
                visible: root.kind !== "execute"
                text: root.active ? root.request.title : ""
                mono: true
                secondary: true
                font.pixelSize: Theme.fontSizeSm
                elide: Text.ElideMiddle
            }
            Item { Layout.fillWidth: true; visible: root.kind === "execute" }
            Rectangle {
                visible: root.active && root.request.outside
                radius: Theme.radiusXs
                color: "transparent"
                border.width: 1
                border.color: Theme.warning
                implicitWidth: outsideLabel.implicitWidth + 2 * Theme.spaceSm
                implicitHeight: outsideLabel.implicitHeight + Theme.spaceXxs * 2
                SxLabel {
                    id: outsideLabel
                    anchors.centerIn: parent
                    text: qsTr("outside project")
                    color: Theme.warning
                    font.pixelSize: Theme.fontSizeXs
                }
            }
        }

        // Command or diff preview.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(previewCol.implicitHeight + 2 * Theme.spaceSm, 220)
            radius: Theme.radiusMd
            color: Theme.codeBg
            border.width: 1
            border.color: Theme.border
            Flickable {
                id: pf
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                contentWidth: Math.max(width, previewCol.implicitWidth)
                contentHeight: previewCol.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                SxNestedWheel { flickable: pf }
                Column {
                    id: previewCol
                    Repeater {
                        model: root.active ? String(root.request.preview).split("\n") : []
                        delegate: SxLabel {
                            required property string modelData
                            readonly property bool added: root.kind === "edit" && modelData.indexOf("+ ") === 0
                            readonly property bool removed: root.kind === "edit" && modelData.indexOf("- ") === 0
                            text: modelData.length > 0 ? modelData : " "
                            textFormat: Text.PlainText
                            mono: true
                            font.pixelSize: Theme.fontSizeSm
                            elide: Text.ElideNone
                            color: added ? Theme.synAdded : removed ? Theme.synRemoved : Theme.textPrimary
                            wrapMode: root.kind === "execute" ? Text.WrapAnywhere : Text.NoWrap
                            width: root.kind === "execute" ? pf.width : implicitWidth
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceSm
            SxLabel {
                Layout.fillWidth: true
                text: root.focused ? qsTr("Enter allows · Esc denies") : ""
                muted: true
                font.pixelSize: Theme.fontSizeSm
            }
            SxButton { text: qsTr("Deny"); variant: "ghost"; onClicked: root.deny() }
            SxButton {
                text: qsTr("Allow for this session")
                onClicked: root.allowSession()
            }
            SxButton {
                id: allowBtn
                text: qsTr("Allow")
                variant: "primary"
                onClicked: root.allow()
            }
        }
    }
}
