import QtQuick
import Skyrix

// Small signal-gradient dot: an agent is working here. Breathes while `running`.
Rectangle {
    id: root
    property bool running: true
    property int size: 7

    implicitWidth: size
    implicitHeight: size
    radius: size / 2
    gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0.0; color: Theme.signalStart }
        GradientStop { position: 1.0; color: Theme.signalEnd }
    }

    SequentialAnimation on opacity {
        running: root.running && root.visible && !Theme.reduceMotion
        loops: Animation.Infinite
        NumberAnimation { to: 0.35; duration: Theme.motionShimmer / 2; easing.type: Easing.InOutSine }
        NumberAnimation { to: 1.0; duration: Theme.motionShimmer / 2; easing.type: Easing.InOutSine }
        onStopped: root.opacity = 1
    }
}
