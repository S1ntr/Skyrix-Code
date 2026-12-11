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
            draftKey: "draft:" + Sessions.currentProjectId // its text and voice stay with it
            width: parent.width
            large: true
            // A prompt can be written before the project is chosen; it waits for one.
            hold: root.project === null
            onHeld: picker.openNear()
            // Kept when it could not start (the text is not lost).
            onSubmitted: (text, attachments) => { if (!Sessions.send(text, attachments)) composer.setText(text) }
            onSubmitNowRequested: (text, attachments) => { if (!Sessions.sendNow(text, attachments)) composer.setText(text) }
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
                        SxProjectIcon {
                            visible: root.project !== null
                            project: root.project ? root.project.name : ""
                            size: Theme.sizeIconLg
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxIcon {
                            visible: root.project === null
                            name: "folder"
                            size: Theme.sizeIconSm
                            color: dest.hovered || picker.visible ? Theme.textPrimary : Theme.textMuted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        SxLabel {
                            text: root.project ? Workspace.projectLabel(root.project.name) : qsTr("No project")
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

                Connections {
                    target: Workspace
                    function onDevOpen(what) {
                        if (what === "destination") picker.openNear()
                        // Dev: the repositories view (repos:demo with sample data and a clone running).
                        if (what === "repos" || what === "repos:demo") {
                            if (what === "repos:demo") GitHub.previewRepos()
                            picker.openNear()
                            picker.showRepos()
                        }
                    }
                }

                ProjectPicker { id: picker; anchorItem: dest }
            }

            Row {
                visible: root.project !== null && root.project.branch.length > 0
                spacing: Theme.spaceXxs + 1
                anchors.verticalCenter: dest.verticalCenter
                SxIcon { name: "git-branch"; size: 12; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter }
                SxLabel { text: root.project ? root.project.branch : ""; mono: true; muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
            }
        }
    }
}
