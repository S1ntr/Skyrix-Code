import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Advanced: switches with consequences. Full auto stays off until the user
// allows it here (and confirms); the core then refuses "full" everywhere else.
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    T.ScrollBar.vertical: SxScrollBar {}

    // Turning Full auto on asks once more; turning it off is immediate.
    property bool confirming: false

    Column {
        id: col
        width: Math.min(page.width, 640)
        spacing: Theme.spaceXl

        Column {
            width: parent.width
            spacing: Theme.spaceXs
            SxLabel { text: qsTr("Advanced"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxLabel {
                width: parent.width
                text: qsTr("Settings that change how much the agent may do on its own.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        // --- Full auto --------------------------------------------------------
        Column {
            objectName: "settings:full-auto"
            width: parent.width
            spacing: Theme.spaceSm
            RowLayout {
                width: parent.width
                spacing: Theme.spaceMd
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel { text: qsTr("Allow Full auto"); font.weight: Theme.fontWeightMedium }
                    SxLabel {
                        width: parent.width
                        text: qsTr("Adds Full auto to the permission modes: the agent edits files and runs commands without asking. Your Always block rules still apply. Off by default.")
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                SxSwitch {
                    checked: Sessions.fullAutoAllowed || page.confirming
                    onToggled: {
                        if (!checked) { page.confirming = false; Sessions.fullAutoAllowed = false }
                        else page.confirming = true
                    }
                }
            }
            // The second step: what it means, then the user's yes.
            Rectangle {
                visible: page.confirming
                width: parent.width
                height: confirmCol.implicitHeight + 2 * Theme.spaceMd
                radius: Theme.radiusMd
                color: Qt.rgba(Theme.warning.r, Theme.warning.g, Theme.warning.b, 0.08)
                border.width: 1
                border.color: Qt.rgba(Theme.warning.r, Theme.warning.g, Theme.warning.b, 0.45)
                Column {
                    id: confirmCol
                    x: Theme.spaceMd
                    y: Theme.spaceMd
                    width: parent.width - 2 * Theme.spaceMd
                    spacing: Theme.spaceSm
                    SxLabel {
                        width: parent.width
                        text: qsTr("In Full auto nothing waits for you: a wrong command can delete files or push changes. Use it in a copy of the project or a branch you can throw away.")
                        color: Theme.textPrimary
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    Row {
                        spacing: Theme.spaceSm
                        SxButton {
                            text: qsTr("Allow Full auto")
                            variant: "danger"
                            onClicked: { Sessions.fullAutoAllowed = true; page.confirming = false }
                        }
                        SxButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: page.confirming = false }
                    }
                }
            }
            SxLabel {
                visible: Sessions.fullAutoAllowed
                width: parent.width
                text: qsTr("Full auto is available in the permission menu of the composer.")
                color: Theme.warning
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        // --- Step limit -------------------------------------------------------
        RowLayout {
            objectName: "settings:max-steps"
            width: parent.width
            spacing: Theme.spaceMd
            Column {
                Layout.fillWidth: true
                spacing: 2
                SxLabel { text: qsTr("Steps per message"); font.weight: Theme.fontWeightMedium }
                SxLabel {
                    width: parent.width
                    text: qsTr("Tool calls the agent makes for one message before it pauses and waits for you.")
                    secondary: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
            SxSegmented {
                options: [{ id: "50", label: "50" }, { id: "100", label: "100" },
                          { id: "200", label: "200" }, { id: "500", label: "500" }]
                currentId: String(Sessions.maxSteps)
                onPicked: id => Sessions.maxSteps = Number(id)
            }
        }
    }
}
