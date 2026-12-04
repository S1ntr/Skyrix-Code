import QtQuick
import QtQuick.Layouts
import Skyrix

// An open session: transcript + docked composer. The transcript is a static
// mock until the agent event stream (phase 2) feeds it.
Item {
    id: root
    property var session: Workspace.currentSession

    readonly property var transcript: [
        { kind: "user", text: qsTr("Rework the colour tokens: neutral graphite backgrounds, keep the logo gradient only for agent activity.") },
        { kind: "agent", text: qsTr("I'll replace the slate palette with achromatic greys and move the brand gradient into a dedicated signal token. Then I'll regenerate the Theme singleton and check contrast in all three themes.") },
        { kind: "tool", icon: "file-diff", title: "design/tokens.json", meta: "+42  −18" },
        { kind: "tool", icon: "terminal",  title: "python tools/gen_theme.py", meta: qsTr("done") },
        { kind: "tool", icon: "play",      title: "ctest --preset local", meta: qsTr("5 passed") },
        { kind: "agent", text: qsTr("Tokens are updated and all tests pass. Muted text is #7A7A7A, which keeps 4.6:1 contrast on the canvas. Next I'm checking the light theme.") }
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: msgs.implicitHeight + 2 * Theme.spaceXl
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: msgs
                y: Theme.spaceXl
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(flick.width - 2 * Theme.spaceXl, Theme.sizeChatMaxWidth)
                spacing: Theme.spaceMd

                Repeater {
                    model: root.transcript
                    delegate: Loader {
                        required property var modelData
                        width: msgs.width
                        sourceComponent: modelData.kind === "user" ? userMsg
                                       : modelData.kind === "tool" ? toolRow : agentMsg
                        property var msg: modelData
                    }
                }

                // Live state of the running agent.
                Row {
                    visible: root.session !== null && root.session.running
                    spacing: Theme.spaceSm
                    SxSignalDot { running: parent.visible; anchors.verticalCenter: parent.verticalCenter }
                    SxLabel { text: qsTr("Checking contrast in the light theme"); secondary: true }
                }
            }
        }

        Composer {
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.sizeChatMaxWidth
            Layout.alignment: Qt.AlignHCenter
            Layout.leftMargin: Theme.spaceXl
            Layout.rightMargin: Theme.spaceXl
            Layout.bottomMargin: Theme.spaceLg
            busy: root.session !== null && root.session.running
            placeholder: qsTr("Reply or give the next instruction")
        }
    }

    Component {
        id: userMsg
        Item {
            id: u
            readonly property var m: parent ? parent.msg : ({})
            implicitHeight: bubble.height
            Rectangle {
                id: bubble
                anchors.right: parent.right
                width: Math.min(parent.width * 0.8, txt.implicitWidth + 2 * Theme.spaceLg)
                height: txt.implicitHeight + 2 * Theme.spaceMd
                radius: Theme.radiusLg
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                SxLabel {
                    id: txt
                    anchors.fill: parent
                    anchors.margins: Theme.spaceMd
                    anchors.leftMargin: Theme.spaceLg
                    anchors.rightMargin: Theme.spaceLg
                    text: u.m.text || ""
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    font.pixelSize: Theme.fontSizeLg
                    lineHeight: 1.45
                }
            }
        }
    }
    Component {
        id: agentMsg
        SxLabel {
            text: parent && parent.msg ? parent.msg.text : ""
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            font.pixelSize: Theme.fontSizeLg
            lineHeight: 1.5
        }
    }
    Component {
        id: toolRow
        Rectangle {
            id: t
            readonly property var m: parent ? parent.msg : ({})
            implicitHeight: 34
            radius: Theme.radiusSm
            color: "transparent"
            border.width: 1
            border.color: Theme.border
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spaceMd
                anchors.rightMargin: Theme.spaceMd
                spacing: Theme.spaceSm
                SxIcon { name: t.m.icon || ""; size: Theme.sizeIconSm; color: Theme.textMuted }
                SxLabel { text: t.m.title || ""; mono: true; font.pixelSize: Theme.fontSizeSm; secondary: true; Layout.fillWidth: true }
                SxLabel { text: t.m.meta || ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeSm }
            }
        }
    }
}
