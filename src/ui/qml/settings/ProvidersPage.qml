import QtQuick
import QtQuick.Layouts
import Skyrix

// Settings → Providers: AI model providers and web search providers.
ColumnLayout {
    id: page
    spacing: Theme.spaceLg
    property string kind: "model"

    readonly property var rows: Providers.providers.filter(p => p.kind === page.kind)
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

    RowLayout {
        Layout.fillWidth: true
        SxSegmented {
            options: [{ id: "model", label: qsTr("AI models") }, { id: "search", label: qsTr("Web search") }]
            currentId: page.kind
            onPicked: (id) => page.kind = id
        }
        Item { Layout.fillWidth: true }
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
        }
    }
}
