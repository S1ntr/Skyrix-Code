import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Updates: this version, a newer one to install, the channel (stable or beta too)
// and every release with what is new in it.
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    T.ScrollBar.vertical: SxScrollBar {}

    Component.onCompleted: if (Updates.releases.length === 0 && !Updates.checking) Updates.check()

    Column {
        id: col
        width: Math.min(page.width - Theme.sizeScrollGutter, 640) // the scroll bar keeps its own lane
        spacing: Theme.spaceXl

        Column {
            width: parent.width
            spacing: Theme.spaceXs
            SxLabel { text: qsTr("Updates"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxLabel {
                width: parent.width
                text: qsTr("New versions come from the project's releases on GitHub. Nothing is installed without your click.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        // --- This version, and the newer one ----------------------------------------
        Rectangle {
            objectName: "settings:updates-status"
            width: parent.width
            height: statusRow.implicitHeight + 2 * Theme.spaceLg
            radius: Theme.radiusLg
            color: Updates.available.version ? Theme.accentMuted : Theme.bgSurface
            border.width: 1
            border.color: Updates.available.version ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.4) : Theme.border
            RowLayout {
                id: statusRow
                anchors.fill: parent
                anchors.margins: Theme.spaceLg
                spacing: Theme.spaceMd
                Image {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 40
                    source: "qrc:/qt/qml/Skyrix/assets/icon/icon-128.png"
                    sourceSize: Qt.size(80, 80)
                    mipmap: true
                }
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel {
                        width: parent.width
                        text: Updates.available.version
                              ? qsTr("Skyrix Code %1 is available").arg(Updates.available.version)
                              : qsTr("Skyrix Code %1").arg(Updates.currentVersion)
                        font.pixelSize: Theme.fontSizeLg
                        font.weight: Theme.fontWeightMedium
                    }
                    SxLabel {
                        width: parent.width
                        text: Updates.checking ? qsTr("Checking for updates…")
                            : Updates.downloading ? qsTr("Downloading… %1 %").arg(Math.round(Updates.progress * 100))
                            : Updates.error.length > 0 ? Updates.error
                            : Updates.available.version ? qsTr("You have %1.").arg(Updates.currentVersion)
                            : Updates.lastChecked.length > 0 ? qsTr("You are up to date. Checked %1.").arg(new Date(Updates.lastChecked).toLocaleString(Qt.locale(), Locale.ShortFormat))
                            : qsTr("Not checked yet.")
                        color: Updates.error.length > 0 && !Updates.checking ? Theme.warning : Theme.textSecondary
                        font.pixelSize: Theme.fontSizeSm
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                SxButton {
                    visible: !!Updates.available.version && !Updates.downloading
                    enabled: !!Updates.available.installable
                    text: qsTr("Install %1").arg(Updates.available.version || "")
                    iconName: "download"
                    variant: "primary"
                    onClicked: Updates.install(Updates.available.version)
                }
                SxButton {
                    visible: Updates.downloading
                    text: qsTr("Cancel")
                    variant: "ghost"
                    onClicked: Updates.cancelInstall()
                }
                SxButton {
                    visible: !Updates.available.version && !Updates.downloading
                    enabled: !Updates.checking
                    text: qsTr("Check now")
                    iconName: "refresh"
                    onClicked: Updates.check()
                }
            }
        }

        // --- Channel and automatic checks ---------------------------------------------
        Column {
            objectName: "settings:updates-channel"
            width: parent.width
            spacing: Theme.spaceMd
            RowLayout {
                width: parent.width
                spacing: Theme.spaceMd
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel { text: qsTr("Channel"); font.weight: Theme.fontWeightMedium }
                    SxLabel {
                        width: parent.width
                        text: Updates.channel === "beta"
                              ? qsTr("Betas too: new things first, and sometimes a bug with them.")
                              : qsTr("Stable releases only.")
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                SxSegmented {
                    options: [{ id: "stable", label: qsTr("Stable") }, { id: "beta", label: qsTr("Beta") }]
                    currentId: Updates.channel
                    onPicked: (id) => Updates.channel = id
                }
            }
            RowLayout {
                width: parent.width
                spacing: Theme.spaceMd
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    SxLabel { text: qsTr("Check automatically"); font.weight: Theme.fontWeightMedium }
                    SxLabel {
                        width: parent.width
                        text: qsTr("At start and every few hours; a newer version is announced, never installed on its own.")
                        secondary: true
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                }
                SxSwitch {
                    checked: Updates.autoCheck
                    onToggled: Updates.autoCheck = checked
                }
            }
        }

        // --- Releases -------------------------------------------------------------------
        Column {
            objectName: "settings:updates-releases"
            width: parent.width
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Releases"); font.weight: Theme.fontWeightMedium }
            SxLabel {
                visible: Updates.releases.length === 0
                width: parent.width
                text: Updates.checking ? qsTr("Loading…") : qsTr("No releases to show.")
                muted: true
            }
            Repeater {
                model: Updates.releases
                delegate: Rectangle {
                    id: rel
                    required property var modelData
                    property bool expanded: modelData.newer || modelData.current
                    width: col.width
                    height: relCol.implicitHeight + 2 * Theme.spaceMd
                    radius: Theme.radiusLg
                    color: Theme.bgSurface
                    border.width: 1
                    border.color: modelData.current ? Theme.borderStrong : Theme.border
                    Column {
                        id: relCol
                        x: Theme.spaceMd
                        y: Theme.spaceMd
                        width: parent.width - 2 * Theme.spaceMd
                        spacing: Theme.spaceSm
                        RowLayout {
                            width: parent.width
                            spacing: Theme.spaceSm
                            SxLabel { text: rel.modelData.version; font.weight: Theme.fontWeightSemibold; font.pixelSize: Theme.fontSizeLg }
                            Badge { visible: rel.modelData.prerelease; text: qsTr("Beta"); tone: Theme.warning }
                            Badge { visible: rel.modelData.current; text: qsTr("Installed"); tone: Theme.textSecondary }
                            Badge { visible: rel.modelData.newer; text: qsTr("New"); tone: Theme.accent }
                            SxLabel {
                                Layout.fillWidth: true
                                text: rel.modelData.name !== "v" + rel.modelData.version ? rel.modelData.name : ""
                                secondary: true
                            }
                            SxLabel { text: rel.modelData.date; muted: true; font.pixelSize: Theme.fontSizeSm }
                            SxIconButton {
                                iconName: rel.expanded ? "chevron-up" : "chevron-down"
                                size: Theme.sizeControlSm
                                iconSize: Theme.sizeIconSm
                                tooltip: rel.expanded ? qsTr("Hide what is new") : qsTr("What is new")
                                onClicked: rel.expanded = !rel.expanded
                            }
                        }
                        MarkdownView {
                            visible: rel.expanded
                            width: parent.width
                            markdown: rel.modelData.notes.length > 0 ? rel.modelData.notes : qsTr("No notes for this release.")
                            fontSize: Theme.fontSizeMd
                            textColor: Theme.textSecondary
                        }
                        Row {
                            visible: rel.expanded
                            spacing: Theme.spaceSm
                            SxButton {
                                visible: rel.modelData.newer && rel.modelData.installable && !Updates.downloading
                                text: qsTr("Install")
                                iconName: "download"
                                onClicked: Updates.install(rel.modelData.version)
                            }
                            SxButton {
                                text: qsTr("Open on GitHub")
                                iconName: "external"
                                variant: "ghost"
                                onClicked: Qt.openUrlExternally(rel.modelData.page)
                            }
                        }
                    }
                }
            }
        }
    }

    component Badge: Rectangle {
        property alias text: badgeText.text
        property color tone: Theme.accent
        implicitWidth: badgeText.implicitWidth + 2 * Theme.spaceSm
        implicitHeight: badgeText.implicitHeight + 4
        radius: Theme.radiusSm
        color: Qt.rgba(tone.r, tone.g, tone.b, 0.14)
        SxLabel {
            id: badgeText
            anchors.centerIn: parent
            color: parent.tone
            font.pixelSize: Theme.fontSizeXs
            font.weight: Theme.fontWeightMedium
        }
    }
}
