import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Connections: accounts the agent can use beyond the models. GitHub: sign in
// with a code approved on github.com (or a personal access token); then new sessions can
// start in a cloned repository and the agent can push and open pull requests.
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    T.ScrollBar.vertical: SxScrollBar {}

    readonly property bool signedIn: GitHub.state === "signedIn"
    readonly property bool connecting: GitHub.state === "connecting"
    // The token form: always without an OAuth app, otherwise on request.
    property bool tokenOpen: !GitHub.deviceFlowAvailable

    Column {
        id: col
        width: Math.min(page.width - Theme.sizeScrollGutter, 640)
        spacing: Theme.spaceXl

        Column {
            width: parent.width
            spacing: Theme.spaceXs
            SxLabel { text: qsTr("Connections"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxLabel {
                width: parent.width
                text: qsTr("Accounts the agent can work with. Sign-ins stay in your system's secret store.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        Rectangle {
            objectName: "settings:github"
            width: parent.width
            height: card.implicitHeight
            radius: Theme.radiusLg
            color: Theme.bgSurface
            border.width: 1
            border.color: Theme.border

            Column {
                id: card
                width: parent.width

                // --- Who, and the main action -----------------------------------------
                RowLayout {
                    width: parent.width - 2 * Theme.spaceLg
                    x: Theme.spaceLg
                    height: 72
                    spacing: Theme.spaceMd

                    Item {
                        Layout.preferredWidth: 40
                        Layout.preferredHeight: 40
                        ProviderLogo {
                            visible: !(page.signedIn && GitHub.avatar.length > 0)
                            size: 40
                            logo: "qrc:/qt/qml/Skyrix/assets/providers/github.svg"
                        }
                        SxRoundedImage {
                            visible: page.signedIn && GitHub.avatar.length > 0
                            anchors.fill: parent
                            radius: width / 2
                            source: GitHub.avatar
                        }
                    }
                    Column {
                        Layout.fillWidth: true
                        spacing: 2
                        Row {
                            spacing: Theme.spaceSm
                            SxLabel { text: "GitHub"; font.pixelSize: Theme.fontSizeLg; font.weight: Theme.fontWeightMedium; anchors.verticalCenter: parent.verticalCenter }
                            Rectangle {
                                visible: page.signedIn
                                anchors.verticalCenter: parent.verticalCenter
                                height: 18
                                width: connectedLabel.implicitWidth + 2 * Theme.spaceSm
                                radius: height / 2
                                color: Qt.rgba(Theme.success.r, Theme.success.g, Theme.success.b, 0.14)
                                SxLabel {
                                    id: connectedLabel
                                    anchors.centerIn: parent
                                    text: qsTr("Connected")
                                    color: Theme.success
                                    font.pixelSize: Theme.fontSizeXs
                                    font.weight: Theme.fontWeightMedium
                                }
                            }
                        }
                        SxLabel {
                            width: parent.width
                            text: page.signedIn
                                  ? (GitHub.name.length > 0 ? GitHub.name + " · @" + GitHub.login : "@" + GitHub.login)
                                  : qsTr("Start sessions in your repositories; the agent can push branches and open pull requests.")
                            secondary: true
                            font.pixelSize: Theme.fontSizeSm
                            wrapMode: page.signedIn ? Text.NoWrap : Text.Wrap
                            elide: page.signedIn ? Text.ElideRight : Text.ElideNone
                            maximumLineCount: 2
                        }
                    }
                    SxProgressRing {
                        visible: GitHub.busy && !page.connecting
                        size: Theme.sizeIconMd
                        value: 0.3
                        fillColor: Theme.textSecondary
                        RotationAnimator on rotation { running: (GitHub.busy) && Theme.ambient; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
                    }
                    SxButton {
                        visible: !page.signedIn && !page.connecting && GitHub.deviceFlowAvailable
                        enabled: !GitHub.busy
                        variant: "primary"
                        text: qsTr("Connect")
                        onClicked: GitHub.signIn()
                    }
                    SxButton {
                        visible: page.signedIn
                        text: qsTr("Disconnect")
                        onClicked: GitHub.signOut()
                    }
                }

                // --- The code to approve on github.com --------------------------------
                Rectangle { visible: page.connecting; width: parent.width; height: 1; color: Theme.border }
                Column {
                    visible: page.connecting
                    width: parent.width
                    topPadding: Theme.spaceXl
                    bottomPadding: Theme.spaceXl
                    spacing: Theme.spaceLg
                    SxLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("Enter this code on GitHub")
                        secondary: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                    SxLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: GitHub.userCode
                        mono: true
                        font.pixelSize: Theme.fontSize3xl
                        font.weight: Theme.fontWeightSemibold
                        font.letterSpacing: 3
                    }
                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: Theme.spaceSm
                        SxButton { variant: "primary"; iconName: "external"; text: qsTr("Copy code and open GitHub"); onClicked: GitHub.openVerification() }
                        SxButton { variant: "ghost"; text: qsTr("Cancel"); onClicked: GitHub.cancel() }
                    }
                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: Theme.spaceSm
                        SxProgressRing {
                            size: Theme.sizeIconSm
                            value: 0.3
                            fillColor: Theme.textMuted
                            anchors.verticalCenter: parent.verticalCenter
                            RotationAnimator on rotation { running: (page.connecting) && Theme.ambient; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
                        }
                        SxLabel { text: qsTr("Waiting for you to approve…"); muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
                    }
                }

                // --- Personal access token --------------------------------------------
                Rectangle { visible: !page.signedIn && !page.connecting; width: parent.width; height: 1; color: Theme.border }
                Column {
                    visible: !page.signedIn && !page.connecting
                    width: parent.width - 2 * Theme.spaceLg
                    x: Theme.spaceLg
                    topPadding: Theme.spaceMd
                    bottomPadding: Theme.spaceMd
                    spacing: Theme.spaceSm

                    T.Button {
                        id: tokenToggle
                        implicitWidth: contentItem.implicitWidth
                        implicitHeight: contentItem.implicitHeight
                        visible: GitHub.deviceFlowAvailable
                        hoverEnabled: true
                        padding: 0
                        onClicked: page.tokenOpen = !page.tokenOpen
                        contentItem: Row {
                            spacing: Theme.spaceXs
                            SxLabel {
                                text: qsTr("Use a personal access token instead")
                                color: tokenToggle.hovered ? Theme.textPrimary : Theme.textSecondary
                                font.pixelSize: Theme.fontSizeSm
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            SxIcon {
                                name: "chevron-down"
                                size: 12
                                color: Theme.textMuted
                                rotation: page.tokenOpen ? 180 : 0
                                anchors.verticalCenter: parent.verticalCenter
                                Behavior on rotation { enabled: !Theme.reduceMotion; NumberAnimation { duration: Theme.motionFast } }
                            }
                        }
                        background: null
                    }
                    SxLabel {
                        visible: !GitHub.deviceFlowAvailable
                        text: qsTr("Personal access token")
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Theme.fontWeightMedium
                    }
                    RowLayout {
                        visible: page.tokenOpen
                        width: parent.width
                        spacing: Theme.spaceSm
                        SxTextField {
                            id: tokenField
                            Layout.fillWidth: true
                            placeholderText: "ghp_…"
                            echoMode: TextInput.Password
                            font.family: Theme.fontMonoResolved
                            onAccepted: GitHub.useToken(text)
                        }
                        SxButton {
                            text: qsTr("Connect")
                            variant: GitHub.deviceFlowAvailable ? "secondary" : "primary"
                            enabled: tokenField.text.trim().length > 0 && !GitHub.busy
                            onClicked: GitHub.useToken(tokenField.text)
                        }
                    }
                    Row {
                        visible: page.tokenOpen
                        spacing: Theme.spaceXs
                        SxLabel { text: qsTr("Needs the repo scope."); muted: true; font.pixelSize: Theme.fontSizeXs; anchors.verticalCenter: parent.verticalCenter }
                        T.Button {
                            id: makeToken
                            implicitWidth: contentItem.implicitWidth
                            implicitHeight: contentItem.implicitHeight
                            hoverEnabled: true
                            padding: 0
                            anchors.verticalCenter: parent.verticalCenter
                            onClicked: GitHub.openTokenPage()
                            contentItem: SxLabel {
                                text: qsTr("Create one on GitHub")
                                color: makeToken.hovered ? Theme.textPrimary : Theme.accent
                                font.pixelSize: Theme.fontSizeXs
                                font.underline: makeToken.hovered
                            }
                            background: null
                        }
                    }
                }

                // --- What went wrong ----------------------------------------------------
                SxLabel {
                    visible: GitHub.error.length > 0
                    width: parent.width - 2 * Theme.spaceLg
                    x: Theme.spaceLg
                    bottomPadding: Theme.spaceMd
                    text: GitHub.error
                    color: Theme.warning
                    font.pixelSize: Theme.fontSizeSm
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
        }
    }

    Connections { target: Workspace; function onDevOpen(what) { if (what === "code") GitHub.previewCode() } }
    // Token accepted: the field is cleared (it is in the secret store now).
    Connections { target: GitHub; function onChanged() { if (page.signedIn) tokenField.text = "" } }
}
