import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Draft of a new session. The destination (project folder) is explicit and
// changeable; the composer is the hero.
Item {
    id: root
    property var project: Workspace.currentProject

    Column {
        id: hero
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: -Theme.spaceXxl
        width: Math.min(parent.width - 2 * Theme.spaceXl, 700)
        spacing: Theme.spaceLg

        SxLabel {
            width: parent.width
            text: qsTr("What should change?")
            font.pixelSize: Theme.fontSize3xl
            font.weight: Theme.fontWeightSemibold
            font.letterSpacing: -0.6
            bottomPadding: Theme.spaceXs
        }

        // Destination: where the agent will work.
        T.Button {
            id: dest
            width: parent.width
            implicitHeight: 56
            hoverEnabled: true
            leftPadding: Theme.spaceMd
            rightPadding: Theme.spaceMd
            onClicked: Workspace.projects.length > 0 ? picker.open() : Workspace.addProjectRequested()
            contentItem: RowLayout {
                spacing: Theme.spaceMd
                SxMonogram { name: root.project ? root.project.name : ""; iconName: root.project ? "" : "folder-plus"; size: 32; active: true }
                ColumnLayout {
                    spacing: 2
                    Layout.fillWidth: true
                    RowLayout {
                        spacing: Theme.spaceSm
                        SxLabel {
                            text: root.project ? root.project.name : qsTr("Add a project folder")
                            font.weight: Theme.fontWeightSemibold
                            font.pixelSize: Theme.fontSizeLg
                        }
                        Row {
                            visible: root.project !== null && root.project.branch.length > 0
                            spacing: Theme.spaceXxs + 1
                            SxIcon { name: "git-branch"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                            SxLabel { text: root.project ? root.project.branch : ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeXs }
                        }
                    }
                    SxLabel {
                        Layout.fillWidth: true
                        text: root.project ? root.project.path : qsTr("Sessions always run inside a project folder")
                        mono: root.project !== null
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                        elide: Text.ElideMiddle
                    }
                }
                SxLabel {
                    text: root.project ? qsTr("Change") : qsTr("Browse…")
                    secondary: !dest.hovered
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: Theme.fontWeightMedium
                }
                SxIcon { name: "chevron-down"; size: Theme.sizeIconSm; color: Theme.textMuted }
            }
            background: Rectangle {
                radius: Theme.radiusLg
                color: dest.hovered ? Theme.bgHover : "transparent"
                border.width: 1
                border.color: Theme.border
                Behavior on color { ColorAnimation { duration: Theme.motionFast } }
            }

            Connections { target: Workspace; function onDevOpen(what) { if (what === "destination") picker.open() } }

            T.Popup {
                id: picker
                y: dest.height + Theme.spaceXs
                width: dest.width
                // Long project lists scroll instead of running off the window.
                height: Math.min(pickerCol.implicitHeight, 360) + 2 * Theme.spaceXs
                margins: Theme.spaceSm
                padding: Theme.spaceXs
                closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
                enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motionFast } }
                exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.motionFast } }
                contentItem: Flickable {
                    contentHeight: pickerCol.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentHeight > height
                Column {
                    id: pickerCol
                    Repeater {
                        model: Workspace.projects
                        delegate: T.ItemDelegate {
                            id: prow
                            required property var modelData
                            width: picker.width - 2 * Theme.spaceXs
                            implicitHeight: 44
                            hoverEnabled: true
                            leftPadding: Theme.spaceSm
                            rightPadding: Theme.spaceSm
                            onClicked: { Workspace.newSession(modelData.id); picker.close() }
                            contentItem: RowLayout {
                                spacing: Theme.spaceSm + 2
                                SxMonogram { name: prow.modelData.name; size: 24 }
                                ColumnLayout {
                                    spacing: 0
                                    Layout.fillWidth: true
                                    SxLabel { text: prow.modelData.name; font.weight: Theme.fontWeightMedium }
                                    SxLabel { Layout.fillWidth: true; text: prow.modelData.path; mono: true; muted: true; font.pixelSize: Theme.fontSizeXs; elide: Text.ElideMiddle }
                                }
                                SxIcon {
                                    name: "check"
                                    size: Theme.sizeIconSm
                                    color: Theme.textPrimary
                                    opacity: Workspace.currentProjectId === prow.modelData.id ? 1 : 0
                                }
                            }
                            background: Rectangle { radius: Theme.radiusSm; color: prow.hovered ? Theme.bgHover : "transparent" }
                        }
                    }
                    Rectangle { width: picker.width - 2 * Theme.spaceXs; height: 1; color: Theme.border }
                    SidebarRow {
                        width: picker.width - 2 * Theme.spaceXs
                        iconName: "folder-plus"
                        text: qsTr("Add project folder…")
                        onClicked: { picker.close(); Workspace.addProjectRequested() }
                    }
                }
                }
                background: SxPopupBackground { radius: Theme.radiusLg }
            }
        }

        Composer {
            id: composer
            width: parent.width
            large: true
            enabled: root.project !== null
            onSubmitted: (text) => Sessions.send(text)
            onSubmitNowRequested: (text) => Sessions.sendNow(text)
            // Dev hook (--open send:<text>): submits through the real composer path.
            Connections {
                target: Workspace
                function onDevOpen(what) {
                    if (what.indexOf("send:") !== 0) return
                    composer.setText(what.substring(5))
                    composer.submit()
                }
            }
        }

        Column {
            width: parent.width
            spacing: 0
            topPadding: Theme.spaceXs
            Repeater {
                model: [
                    { icon: "search",     text: qsTr("Explain how this codebase is structured") },
                    { icon: "play",       text: qsTr("Run the tests and fix what fails") },
                    { icon: "git-branch", text: qsTr("Review the changes on this branch") }
                ]
                delegate: SidebarRow {
                    required property var modelData
                    width: hero.width
                    enabled: root.project !== null
                    iconName: modelData.icon
                    text: modelData.text
                    onClicked: { composer.setText(modelData.text); composer.focusInput() }
                }
            }
        }
    }
}
