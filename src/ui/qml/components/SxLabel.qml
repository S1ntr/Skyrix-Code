import QtQuick
import Skyrix

Text {
    property bool muted: false
    property bool secondary: false
    property bool mono: false

    color: muted ? Theme.textMuted : secondary ? Theme.textSecondary : Theme.textPrimary
    font.family: mono ? Theme.fontMonoResolved : Theme.fontUiResolved
    font.pixelSize: Theme.fontSizeMd
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
    renderType: Text.NativeRendering
}
