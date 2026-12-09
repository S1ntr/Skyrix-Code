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
        width: Math.min(page.width - Theme.sizeScrollGutter, 640) // the scroll bar keeps its own lane
        spacing: Theme.spaceXl

        Column {
            width: parent.width
            spacing: Theme.spaceXs
            SxLabel { text: qsTr("Advanced"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxLabel {
                width: parent.width
                text: qsTr("Settings with consequences: how much the agent may do on its own, and when Skyrix changes accounts for you.")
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

        // --- Automatic account switch by plan usage ---------------------------
        Column {
            objectName: "settings:auto-switch"
            width: parent.width
            spacing: Theme.spaceMd
            Column {
                width: parent.width
                spacing: 2
                SxLabel { text: qsTr("Switch accounts by usage"); font.weight: Theme.fontWeightMedium }
                SxLabel {
                    width: parent.width
                    text: qsTr("When the account in use reaches the limit you set (5-hour or weekly window), Skyrix moves to the least used signed-in account of the same subscription. It applies from your next message; if the limit runs out in the middle of an answer, the next account takes over at once and the answer goes on by itself.")
                    secondary: true
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            Repeater {
                model: Accounts.services
                delegate: Rectangle {
                    id: svc
                    required property var modelData
                    readonly property var state: Accounts.autoSwitch[modelData.id] || ({})
                    readonly property bool supported: state.supported === true
                    readonly property bool on: supported && state.enabled === true
                    readonly property int threshold: state.threshold || 90
                    objectName: "settings:auto-switch:" + modelData.id
                    width: parent.width
                    implicitHeight: svcCol.implicitHeight + 2 * Theme.spaceMd
                    radius: Theme.radiusLg
                    color: "transparent"
                    border.width: 1
                    border.color: Theme.border

                    // What is going on, in one line: why it cannot switch, or whom it would pick.
                    readonly property string statusText: {
                        if (!supported) return qsTr("Its official app does not report plan usage, so Skyrix cannot switch by it.")
                        const n = state.accounts || 0
                        if (n < 2) return qsTr("Sign in a second account in Subscriptions to have one to switch to.")
                        if (!on) return qsTr("Off · %n accounts signed in", "", n)
                        if (state.exhausted) return qsTr("Every account is over %1%. Nothing was switched; it waits for a limit to reset.").arg(threshold)
                        const cur = state.current && state.current.peak >= 0
                            ? qsTr("In use: %1 · %2% used").arg(state.current.label).arg(Math.round(state.current.peak * 100)) : ""
                        const next = state.next ? qsTr("next: %1 · %2%").arg(state.next.label).arg(Math.round(state.next.peak * 100))
                                                : qsTr("no other account is under %1% now").arg(threshold - 5)
                        return cur.length > 0 ? cur + " — " + next : next.charAt(0).toUpperCase() + next.slice(1)
                    }

                    ColumnLayout {
                        id: svcCol
                        x: Theme.spaceMd
                        y: Theme.spaceMd
                        width: parent.width - 2 * Theme.spaceMd
                        spacing: Theme.spaceSm

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.spaceMd
                            ProviderLogo {
                                logo: svc.modelData.logo || ""
                                monogram: svc.modelData.name.substring(0, 2).toUpperCase()
                                size: Theme.sizeControlMd
                                dimmed: !svc.supported
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                SxLabel { text: svc.modelData.name; font.weight: Theme.fontWeightMedium }
                                SxLabel {
                                    Layout.fillWidth: true
                                    text: svc.statusText
                                    font.pixelSize: Theme.fontSizeSm
                                    color: svc.on && svc.state.exhausted ? Theme.warning : Theme.textMuted
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                }
                            }
                            SxSwitch {
                                visible: svc.supported
                                checked: svc.on
                                onToggled: Accounts.setAutoSwitch(svc.modelData.id, checked, svc.threshold)
                            }
                        }
                        RowLayout {
                            visible: svc.on
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.sizeControlMd + Theme.spaceMd
                            spacing: Theme.spaceMd
                            SxLabel { Layout.fillWidth: true; text: qsTr("Switch when the account in use reaches"); secondary: true }
                            SxSegmented {
                                options: [{ id: "70", label: "70%" }, { id: "80", label: "80%" },
                                          { id: "90", label: "90%" }, { id: "95", label: "95%" }]
                                currentId: String(svc.threshold)
                                onPicked: id => Accounts.setAutoSwitch(svc.modelData.id, true, Number(id))
                            }
                        }
                        SxLabel {
                            visible: svc.on && !!svc.state.last
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.sizeControlMd + Theme.spaceMd
                            text: !svc.state.last ? ""
                                : qsTr("Last switch %1: %2 → %3").arg(Qt.formatDateTime(new Date(svc.state.last.at), "HH:mm"))
                                      .arg(svc.state.last.from).arg(svc.state.last.to)
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                        }
                    }
                }
            }
        }
    }
}
