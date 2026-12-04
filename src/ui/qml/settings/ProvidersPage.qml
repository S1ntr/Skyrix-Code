import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Skyrix

// Settings → Providers: AI model providers and web search providers.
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
        SxLabel { text: qsTr("Providers"); font.pixelSize: Theme.fontSizeXl; font.weight: Theme.fontWeightSemibold }
        SxLabel {
            width: parent.width
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            secondary: true
            text: page.kind === "model"
                  ? qsTr("Connect the AI providers Skyrix can run models on. Models, context windows and limits are read from each provider's API.")
                  : qsTr("Web search for the agent. DuckDuckGo works without setup; add a key for faster, more reliable results.")
        }
    }

    // Section switch: two large tabs, so it is obvious there are two lists here.
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceSm
        Repeater {
            model: [
                { id: "model",  icon: "cpu",   label: qsTr("AI models"),  hint: qsTr("Providers that run models") },
                { id: "search", icon: "globe", label: qsTr("Web search"), hint: qsTr("Search for the agent") }
            ]
            delegate: T.Button {
                id: tab
                required property var modelData
                readonly property bool selected: page.kind === modelData.id
                readonly property int connected: page.connectedCount(modelData.id)
                Layout.fillWidth: true
                implicitHeight: 56
                hoverEnabled: true
                padding: Theme.spaceMd
                onClicked: page.kind = modelData.id
                Accessible.name: modelData.label
                contentItem: RowLayout {
                    spacing: Theme.spaceMd
                    SxIcon { name: tab.modelData.icon; size: Theme.sizeIconMd; color: tab.selected ? Theme.textPrimary : Theme.textMuted }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        SxLabel {
                            text: tab.modelData.label
                            font.weight: Theme.fontWeightSemibold
                            color: tab.selected ? Theme.textPrimary : Theme.textSecondary
                        }
                        SxLabel {
                            Layout.fillWidth: true
                            text: tab.connected > 0 ? qsTr("%1 connected").arg(tab.connected) : tab.modelData.hint
                            muted: true
                            font.pixelSize: Theme.fontSizeSm
                        }
                    }
                }
                background: Rectangle {
                    radius: Theme.radiusLg
                    color: tab.selected ? Theme.bgActive : tab.hovered ? Theme.bgHover : "transparent"
                    border.color: tab.selected ? Theme.borderStrong : Theme.border
                    border.width: tab.selected ? 2 : 1
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceMd
        SxTextField {
            id: search
            Layout.fillWidth: true
            iconName: "search"
            placeholderText: page.kind === "model" ? qsTr("Search AI providers") : qsTr("Search web search providers")
            onTextChanged: page.query = text
            Keys.onEscapePressed: text = ""
        }
        Row {
            spacing: Theme.spaceXs + 2
            SxIcon { name: "shield"; size: Theme.sizeIconSm; color: Providers.secureStorageAvailable ? Theme.textMuted : Theme.warning; anchors.verticalCenter: parent.verticalCenter }
            SxLabel {
                text: Providers.secureStorageAvailable ? qsTr("Keys are encrypted on this computer") : qsTr("Secure key storage unavailable")
                muted: Providers.secureStorageAvailable
                color: Providers.secureStorageAvailable ? Theme.textMuted : Theme.warning
                font.pixelSize: Theme.fontSizeSm
            }
            SxToolTip {
                visible: secHover.hovered
                text: qsTr("Before a key is saved, Skyrix checks it with the provider. It is then encrypted with Windows DPAPI for your user account and kept in Windows Credential Manager. It is only ever sent to that provider.")
            }
            HoverHandler { id: secHover }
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
                delegate: ProviderRow { required property var modelData; p: modelData }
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
                delegate: ProviderRow { required property var modelData; p: modelData }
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
