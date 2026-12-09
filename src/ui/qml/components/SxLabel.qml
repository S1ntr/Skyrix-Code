import QtQuick
import Skyrix

Text {
    property bool muted: false
    property bool secondary: false
    property bool mono: false

    color: muted ? Theme.textMuted : secondary ? Theme.textSecondary : Theme.textPrimary
    font.family: mono ? Theme.fontMonoResolved : Theme.fontUiResolved
    font.pixelSize: Theme.fontSizeMd
    // Plain unless a label asks for markup: commands, paths, titles and names come from
    // agents and files, and AutoText would read "<p>ok</p>" in an echo as HTML (lines break,
    // the row grows over the ones below it).
    textFormat: Text.PlainText
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
    renderType: Text.NativeRendering
}
