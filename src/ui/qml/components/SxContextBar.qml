import QtQuick
import Skyrix

// A context window as one bar: what fills it in segments (each part its own colour),
// the space kept free for compaction hatched at the end, and a tick where the agent
// compacts by itself. Without parts: one segment of `used` in the tone of how full it is.
//   SxContextBar { window: 200000; parts: [{id, tokens, kind}]; compactAt: 167000 }
Item {
    id: root
    property real window: 0
    property var parts: []      // categories as in Sessions.contextInfo.detail
    property real used: 0       // when there are no parts
    property real compactAt: 0
    property int barHeight: 8

    // One colour per part of a context, the same in every view: the conversation in the
    // signal colour, what the agent always carries in graphite, what the user added in hues.
    function colorFor(id) {
        switch (id) {
        case "messages": return Theme.accent
        case "system_prompt": return Theme.synComment
        case "system_tools": return Theme.textSecondary
        case "mcp_tools": return Theme.synString
        case "memory_files": return Theme.synNumber
        case "skills": return Theme.synKeyword
        case "custom_agents": return Theme.synType
        case "slash_commands": return Theme.synRemoved
        default: return Theme.synPunct
        }
    }
    readonly property var segments: {
        const out = []
        if (window <= 0) return out
        for (const p of parts || [])
            if (p.kind === "used" && p.tokens > 0) out.push({ color: colorFor(p.id), tokens: p.tokens, buffer: false })
        if (out.length === 0 && used > 0) {
            const f = used / window
            out.push({ color: f >= 0.95 ? Theme.danger : f >= 0.8 ? Theme.warning : Theme.textSecondary, tokens: used, buffer: false })
        }
        return out
    }
    readonly property real buffer: {
        for (const p of parts || []) if (p.kind === "buffer") return p.tokens
        return 0
    }
    // Never more than the whole bar. When another session shows, the window and the parts
    // change one after the other: an old buffer over a window that is not known (0) made the
    // hatching millions of lines wide, and the app hung on it.
    function share(tokens) { return window > 0 ? Math.max(0, Math.min(1, tokens / window)) : 0 }

    implicitHeight: barHeight + 4
    implicitWidth: 200

    Rectangle {
        id: track
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: root.barHeight
        radius: root.barHeight / 2
        color: Theme.bgActive
        clip: true

        Row {
            height: parent.height
            spacing: 2
            Repeater {
                model: root.segments
                delegate: Rectangle {
                    required property var modelData
                    height: track.height
                    width: Math.max(2, track.width * root.share(modelData.tokens) - 2)
                    color: modelData.color
                    Behavior on width { NumberAnimation { duration: Theme.motionNormal; easing.type: Easing.OutCubic } }
                }
            }
        }
        // Kept free for compaction: hatched at the end of the window.
        Item {
            id: hatched
            objectName: "contextBuffer"
            visible: root.buffer > 0 && root.window > 0
            anchors.right: parent.right
            height: parent.height
            width: track.width * root.share(root.buffer)
            clip: true
            Row {
                x: -height
                spacing: 3
                Repeater {
                    model: hatched.width > 0 ? Math.ceil((hatched.width + track.height * 2) / 4) : 0
                    delegate: Rectangle {
                        width: 1
                        height: track.height * 1.6
                        y: -track.height * 0.3
                        rotation: 35
                        color: Theme.textMuted
                        opacity: 0.45
                    }
                }
            }
        }
    }
    // Where the agent compacts by itself.
    Rectangle {
        visible: root.compactAt > 0 && root.window > 0
        x: Math.round(root.width * root.share(root.compactAt)) - 1
        anchors.verticalCenter: parent.verticalCenter
        width: 2
        height: root.barHeight + 6
        radius: 1
        color: Theme.textPrimary
        opacity: 0.55
    }
}
