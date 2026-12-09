import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Voice input: the microphone, the language (detected or fixed) and the speech
// model. A test right here: speak, see the level and what was understood.
Flickable {
    id: page
    contentHeight: col.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    T.ScrollBar.vertical: SxScrollBar {}

    Component.onCompleted: Voice.refreshDevices()

    // The test recording is this page's own (the composer ignores it).
    property bool testing: false
    property string heard: ""
    property string heardLanguage: ""
    Connections {
        target: Voice
        function onTranscribed(text, language) {
            if (!page.testing) return
            page.heard = text
            page.heardLanguage = language
        }
        function onFailed(message) { if (page.testing) page.heard = message }
        function onStateChanged() { if (Voice.state === "idle") page.testing = false }
    }
    function languageName(code) {
        for (const l of Voice.languages) if (l.code === code) return l.name
        return code
    }

    Column {
        id: col
        width: Math.min(page.width - Theme.sizeScrollGutter, 640) // the scroll bar keeps its own lane
        spacing: Theme.spaceXl

        Column {
            width: parent.width
            spacing: Theme.spaceXs
            SxLabel { text: qsTr("Voice input"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
            SxLabel {
                width: parent.width
                text: qsTr("Speak instead of typing: the microphone in the composer, or Ctrl+M. Speech is turned into text on this computer, offline and free; nothing is sent anywhere.")
                secondary: true
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        // --- Microphone -------------------------------------------------------------
        Column {
            objectName: "settings:voice-device"
            width: parent.width
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Microphone"); font.weight: Theme.fontWeightMedium }
            RowLayout {
                width: parent.width
                spacing: Theme.spaceSm
                SxSelect {
                    Layout.fillWidth: true
                    options: [{ id: "", label: qsTr("System default"), icon: "mic" }].concat(
                                 Voice.devices.map(d => ({ id: d.id, label: d.name, hint: d.isDefault ? qsTr("default") : "" })))
                    currentId: Voice.devices.some(d => d.id === Voice.device) ? Voice.device : ""
                    onPicked: (id) => Voice.device = id
                }
                SxIconButton {
                    iconName: "refresh"
                    tooltip: qsTr("Look for microphones again")
                    onClicked: Voice.refreshDevices()
                }
            }
            // A test: the level while speaking, then what was understood.
            Rectangle {
                width: parent.width
                height: testCol.implicitHeight + 2 * Theme.spaceMd
                radius: Theme.radiusMd
                color: Theme.bgSurface
                border.width: 1
                border.color: Theme.border
                Column {
                    id: testCol
                    x: Theme.spaceMd
                    y: Theme.spaceMd
                    width: parent.width - 2 * Theme.spaceMd
                    spacing: Theme.spaceSm
                    RowLayout {
                        width: parent.width
                        spacing: Theme.spaceMd
                        SxButton {
                            text: page.testing && Voice.state === "recording" ? qsTr("Stop and transcribe")
                                : page.testing ? qsTr("Transcribing…") : qsTr("Test the microphone")
                            iconName: page.testing && Voice.state === "recording" ? "check" : "mic"
                            enabled: !(page.testing && Voice.state === "transcribing") && (page.testing || Voice.state === "idle")
                            onClicked: {
                                if (page.testing) { Voice.stop(); return }
                                page.heard = ""
                                page.testing = true
                                Voice.start()
                            }
                        }
                        // Level meter.
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 6
                            radius: 3
                            color: Theme.bgActive
                            Rectangle {
                                width: parent.width * (page.testing && Voice.state === "recording" ? Voice.level : 0)
                                height: parent.height
                                radius: 3
                                color: Theme.accent
                                Behavior on width { NumberAnimation { duration: 60 } }
                            }
                        }
                    }
                    SxLabel {
                        width: parent.width
                        visible: page.heard.length > 0
                        text: page.heard
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                    }
                    SxLabel {
                        width: parent.width
                        visible: page.heard.length > 0 && page.heardLanguage.length > 0
                        text: qsTr("Heard as: %1").arg(page.languageName(page.heardLanguage))
                        muted: true
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
            }
        }

        // --- Language -----------------------------------------------------------------
        Column {
            objectName: "settings:voice-language"
            width: parent.width
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Language"); font.weight: Theme.fontWeightMedium }
            SxSegmented {
                options: [{ id: "auto", label: qsTr("Detect automatically") }, { id: "fixed", label: qsTr("Always one language") }]
                currentId: Voice.language === "auto" ? "auto" : "fixed"
                onPicked: (id) => Voice.language = id === "auto" ? "auto" : (Voice.lastLanguage || Qt.locale().name.split("_")[0] || "en")
            }
            // Auto: the languages it chooses among (the ones the user speaks).
            Flow {
                visible: Voice.language === "auto"
                width: parent.width
                spacing: Theme.spaceXs
                Repeater {
                    model: Voice.spoken
                    delegate: Rectangle {
                        id: chip
                        required property string modelData
                        height: Theme.sizeControlSm + 4
                        width: chipRow.implicitWidth + Theme.spaceSm + Theme.spaceXs
                        radius: Theme.radiusMd
                        color: Theme.bgActive
                        border.width: 1
                        border.color: Theme.border
                        Row {
                            id: chipRow
                            anchors.verticalCenter: parent.verticalCenter
                            x: Theme.spaceSm
                            spacing: Theme.spaceXxs
                            SxLabel {
                                anchors.verticalCenter: parent.verticalCenter
                                text: page.languageName(chip.modelData)
                                font.pixelSize: Theme.fontSizeSm
                            }
                            SxIconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: Voice.spoken.length > 1
                                iconName: "x"
                                size: Theme.sizeControlSm - 4
                                iconSize: Theme.sizeIconSm - 2
                                tooltip: qsTr("Remove")
                                onClicked: Voice.spoken = Voice.spoken.filter(c => c !== chip.modelData)
                            }
                        }
                    }
                }
                SxSelect {
                    width: 220
                    searchable: true
                    placeholder: qsTr("Add a language")
                    searchPlaceholder: qsTr("Search languages")
                    options: Voice.languages.filter(l => !Voice.spoken.includes(l.code)).map(l => ({ id: l.code, label: l.name }))
                    currentId: ""
                    onPicked: (id) => Voice.spoken = Voice.spoken.concat([id])
                }
            }
            SxSelect {
                visible: Voice.language !== "auto"
                width: parent.width
                searchable: true
                searchPlaceholder: qsTr("Search languages")
                options: Voice.languages.map(l => ({ id: l.code, label: l.name }))
                currentId: Voice.language
                onPicked: (id) => Voice.language = id
            }
            SxLabel {
                width: parent.width
                text: Voice.language === "auto"
                      ? qsTr("Each recording is recognized as one of these languages, so it never lands on a neighbour you do not speak. English words inside Czech (or any other language) stay as you said them.")
                      : qsTr("Every recording is taken as this language; English terms in it stay as you said them.")
                secondary: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        // --- Speech model -------------------------------------------------------------
        Column {
            objectName: "settings:voice-model"
            width: parent.width
            spacing: Theme.spaceSm
            SxLabel { text: qsTr("Speech model"); font.weight: Theme.fontWeightMedium }
            Repeater {
                model: Voice.models
                delegate: Rectangle {
                    id: modelRow
                    required property var modelData
                    readonly property bool chosen: Voice.model === modelData.id
                    readonly property bool loading: Voice.downloading && Voice.downloadingModel === modelData.id
                    width: col.width
                    height: Theme.sizeControlLg + 2 * Theme.spaceSm + 8
                    radius: Theme.radiusMd
                    color: chosen ? Theme.bgActive : rowHover.hovered ? Theme.bgHover : "transparent"
                    border.width: 1
                    border.color: chosen ? Theme.borderStrong : Theme.border
                    HoverHandler { id: rowHover }
                    TapHandler { onTapped: Voice.model = modelRow.modelData.id }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spaceMd
                        anchors.rightMargin: Theme.spaceSm
                        spacing: Theme.spaceMd
                        Column {
                            Layout.fillWidth: true
                            spacing: 2
                            Row {
                                spacing: Theme.spaceSm
                                SxLabel { text: modelRow.modelData.label; font.weight: Theme.fontWeightMedium }
                                SxLabel {
                                    visible: modelRow.modelData.recommended
                                    text: qsTr("Recommended")
                                    color: Theme.accent
                                    font.pixelSize: Theme.fontSizeXs
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }
                            SxLabel {
                                width: parent.width
                                text: (modelRow.modelData.recommended
                                       ? qsTr("Most accurate, every language and mixed speech")
                                       : modelRow.modelData.id === "turbo"
                                       ? qsTr("Faster, a little less accurate outside English")
                                       : qsTr("Smaller and faster, less accurate in languages other than English"))
                                      + " · " + qsTr("%1 MB").arg(modelRow.modelData.sizeMb)
                                secondary: true
                                font.pixelSize: Theme.fontSizeSm
                            }
                        }
                        SxProgressRing {
                            visible: modelRow.loading
                            size: Theme.sizeIconMd
                            value: Voice.downloadProgress
                            fillColor: Theme.accent
                        }
                        SxLabel {
                            visible: modelRow.loading
                            text: Math.round(Voice.downloadProgress * 100) + " %"
                            secondary: true
                            font.pixelSize: Theme.fontSizeSm
                            font.features: { "tnum": 1 }
                        }
                        SxButton {
                            visible: !modelRow.modelData.installed
                            text: modelRow.loading ? qsTr("Cancel") : qsTr("Download")
                            iconName: modelRow.loading ? "" : "download"
                            variant: modelRow.loading ? "ghost" : "secondary"
                            onClicked: modelRow.loading ? Voice.cancelDownload() : Voice.downloadModel(modelRow.modelData.id)
                        }
                        SxLabel {
                            visible: modelRow.modelData.installed
                            text: qsTr("Downloaded")
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                        }
                        SxIconButton {
                            visible: modelRow.modelData.installed
                            iconName: "trash"
                            tooltip: qsTr("Remove from this computer")
                            onClicked: Voice.removeModel(modelRow.modelData.id)
                        }
                        SxIcon {
                            name: "check"
                            size: Theme.sizeIconSm
                            color: Theme.textPrimary
                            opacity: modelRow.chosen ? 1 : 0
                        }
                    }
                }
            }
            SxLabel {
                width: parent.width
                text: qsTr("The chosen model downloads by itself the first time you speak. Stored in %1.").arg("~/.skyrix-code/models")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }
    }
}
