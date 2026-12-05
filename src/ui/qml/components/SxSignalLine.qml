import QtQuick
import Skyrix

// The signal: brand gradient hairline marking focus or a live agent.
// `running` adds a travelling highlight — the only ambient motion in the app.
Item {
    id: root
    property bool running: false
    implicitHeight: Theme.sizeSignal
    clip: true

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: Theme.signalStart }
            GradientStop { position: 1.0; color: Theme.signalEnd }
        }
    }

    Rectangle {
        id: sweep
        visible: root.running
        width: Math.max(48, root.width * 0.28)
        height: root.height
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "#00FFFFFF" }
            GradientStop { position: 0.5; color: "#B3FFFFFF" }
            GradientStop { position: 1.0; color: "#00FFFFFF" }
        }
        NumberAnimation on x {
            running: root.running && root.visible && !Theme.reduceMotion
            from: -sweep.width
            to: root.width
            duration: Theme.motionShimmer
            loops: Animation.Infinite
            easing.type: Easing.InOutQuad
        }
    }
}
