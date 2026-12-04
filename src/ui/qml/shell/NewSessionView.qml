import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Draft of a new session. The composer is the hero; under it a quiet chip names
// the project folder the agent will work in and switches it (recent first).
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

        // Project folder of the session: recent projects, or add one.
        Row {
            spacing: Theme.spaceSm


            T.Button {
                id: dest
                implicitHeight: Theme.sizeControlSm + 2
                implicitWidth: destRow.implicitWidth + 2 * Theme.spaceSm
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.name: qsTr("Project: %1").arg(root.project ? root.project.name : qsTr("none"))
                onClicked: picker.visible ? picker.close() : picker.openNear()
                contentItem: Item {
                    Row {
                        id: destRow
                        anchors.centerIn: parent
                        spacing: Theme.spaceXs + 1
                        SxIcon {
                            name: "folder"
                            size: Theme.sizeIconSm
                            color: dest.hovered || picker.visible ? Theme.textPrimary : Theme.textMuted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxLabel {
                            text: root.project ? root.project.name : qsTr("No project")
                            font.pixelSize: Theme.fontSizeSm
                            color: dest.hovered || picker.visible ? Theme.textPrimary : Theme.textSecondary
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxIcon { name: "chevron-down"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: picker.visible ? Theme.bgActive : dest.hovered ? Theme.bgHover : "transparent"
                    border.width: dest.visualFocus ? 2 : 0
                    border.color: Theme.focusRing
                }
                SxToolTip { visible: dest.hovered && !picker.visible && root.project !== null; text: root.project ? root.project.path : "" }

                Connections { target: Workspace; function onDevOpen(what) { if (what === "destination") picker.openNear() } }

                T.Popup {
                    id: picker
                    // Most recently used first.
                    readonly property var recent: Workspace.projects.slice().sort((a, b) => b.lastActive - a.lastActive)
                    property bool openUp: false
                    function openNear() {
                        const w = dest.Window.window
                        const top = dest.mapToItem(null, 0, 0).y
                        const below = w ? w.height - top - dest.height : 1e6
                        openUp = below < implicitHeight + Theme.spaceXl && top > below
                        open()
                    }
                    x: 0
                    y: openUp ? -height - Theme.spaceXs : dest.height + Theme.spaceXs
                    width: 340
                    implicitHeight: Math.min(pickerCol.implicitHeight, 360) + 2 * Theme.spaceXs
                    height: implicitHeight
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
                            width: picker.width - 2 * Theme.spaceXs
                            SxLabel {
                                visible: picker.recent.length > 0
                                text: qsTr("Recent projects")
                                muted: true
                                font.pixelSize: Theme.fontSizeXs
                                font.weight: Theme.fontWeightMedium
                                leftPadding: Theme.spaceSm
                                topPadding: Theme.spaceXs
                                bottomPadding: Theme.spaceXs
                            }
                            Repeater {
                                model: picker.recent
                                delegate: T.ItemDelegate {
                                    id: prow
                                    required property var modelData
                                    width: pickerCol.width
                                    implicitHeight: 40
                                    hoverEnabled: true
                                    leftPadding: Theme.spaceSm
                                    rightPadding: Theme.spaceSm
                                    topPadding: 0
                                    bottomPadding: 0
                                    onClicked: { Workspace.newSession(modelData.id); picker.close() }
                                    contentItem: RowLayout {
                                        spacing: Theme.spaceSm + 2
                                        SxMonogram { name: prow.modelData.name; size: 22 }
                                        ColumnLayout {
                                            spacing: 0
                                            Layout.fillWidth: true
                                            SxLabel { Layout.fillWidth: true; text: prow.modelData.name; font.weight: Theme.fontWeightMedium; elide: Text.ElideRight }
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
                            Rectangle {
                                visible: picker.recent.length > 0
                                width: pickerCol.width; height: 1; color: Theme.border
                            }
                            SidebarRow {
                                width: pickerCol.width
                                iconName: "folder-plus"
                                text: qsTr("Add project…")
                                onClicked: { picker.close(); Workspace.addProjectRequested() }
                            }
                        }
                    }
                    background: SxPopupBackground { radius: Theme.radiusLg }
                }
            }

            Row {
                visible: root.project !== null && root.project.branch.length > 0
                spacing: Theme.spaceXxs + 1
                anchors.verticalCenter: dest.verticalCenter
                SxIcon { name: "git-branch"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                SxLabel { text: root.project ? root.project.branch : ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
            }
        }

        Column {
            visible: root.project !== null // starters only make sense in a folder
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
