import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Models (kind "model": providers that run models) or Web search (kind "search").
ColumnLayout {
    id: page
    spacing: Theme.spaceLg
    property string kind: "model"

    property string query: ""
    onKindChanged: { query = ""; search.text = "" }
    function matches(p) {
        const q = query.trim().toLowerCase()
        return q.length === 0 || p.name.toLowerCase().indexOf(q) >= 0 || p.id.toLowerCase().indexOf(q) >= 0
    }
    function connectedCount(k) { return Providers.providers.filter(p => p.kind === k && p.connected).length }
    readonly property var rows: Providers.providers.filter(p => p.kind === page.kind && page.matches(p))
    readonly property var connectedRows: rows.filter(p => p.connected)
    readonly property var otherRows: rows.filter(p => !p.connected)

    Column {
        Layout.fillWidth: true
        spacing: Theme.spaceXs
        SxLabel { text: page.kind === "model" ? qsTr("Models") : qsTr("Web search"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceMd
        SxTextField {
            id: search
            Layout.fillWidth: true
            iconName: "search"
            placeholderText: page.kind === "model" ? qsTr("Search providers") : qsTr("Search providers")
            onTextChanged: page.query = text
            Keys.onEscapePressed: text = ""
        }
        // Only the exception is worth a line: without a secure store keys are not saved.
        Row {
            visible: !Providers.secureStorageAvailable
            spacing: Theme.spaceXs + 2
            SxIcon { name: "shield"; size: Theme.sizeIconSm; color: Theme.warning; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                text: qsTr("Secure key storage unavailable: keys can't be saved")
                color: Theme.warning
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    Flickable {
        id: flick
        Layout.fillWidth: true
        Layout.fillHeight: true
        contentHeight: list.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: list
            width: flick.width
            spacing: Theme.spaceXxs

            SxLabel {
                visible: page.connectedRows.length > 0
                text: qsTr("Connected")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                height: 24
                leftPadding: Theme.spaceMd
            }
            Repeater {
                model: page.connectedRows
                delegate: ProviderRow { required property var modelData; p: modelData; objectName: "settings:provider:" + modelData.id }
            }
            Item { width: 1; height: Theme.spaceMd; visible: page.connectedRows.length > 0 }
            SxLabel {
                visible: page.otherRows.length > 0
                text: page.connectedRows.length > 0 ? qsTr("Available") : qsTr("Not connected yet")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                height: 24
                leftPadding: Theme.spaceMd
            }
            Repeater {
                model: page.otherRows
                delegate: ProviderRow { required property var modelData; p: modelData; objectName: "settings:provider:" + modelData.id }
            }
            // The user's own OpenAI-compatible server (as many as they like): name it here,
            // then connect it in its row with the base URL (and key).
            Item { width: 1; height: Theme.spaceMd }
            SxLabel {
                text: qsTr("Custom provider")
                muted: true
                font.pixelSize: Theme.fontSizeSm
                font.weight: Theme.fontWeightMedium
                height: 24
                leftPadding: Theme.spaceMd
            }
            RowLayout {
                objectName: "settings:custom-provider"
                width: parent.width - 2 * Theme.spaceMd
                x: Theme.spaceMd
                spacing: Theme.spaceMd
                SxTextField {
                    id: customName
                    Layout.fillWidth: true
                    placeholderText: qsTr("Name, e.g. My server (OpenAI-compatible API)")
                    onAccepted: addCustom.clicked()
                }
                SxLabel { text: qsTr("API key"); secondary: true }
                SxSwitch { id: customKey; checked: true }
                SxButton {
                    id: addCustom
                    text: qsTr("Add")
                    iconName: "plus"
                    enabled: customName.text.trim().length > 0
                    onClicked: {
                        if (!enabled) return
                        Providers.addCustomProvider(customName.text, customKey.checked)
                        customName.text = ""
                    }
                }
            }
            SxLabel {
                width: parent.width - 2 * Theme.spaceMd
                x: Theme.spaceMd
                text: qsTr("Then connect it with its base URL, e.g. https://api.example.com/v1 or http://localhost:8000/v1.")
                secondary: true
                font.pixelSize: Theme.fontSizeSm
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            SxLabel {
                visible: page.rows.length === 0
                width: parent.width
                topPadding: Theme.spaceXl
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No provider matches “%1”.").arg(page.query.trim())
                muted: true
            }
        }
    }
}
