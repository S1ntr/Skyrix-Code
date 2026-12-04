import QtQuick
import QtQuick.Shapes
import Skyrix

// Circular progress (0..1) for usage limits. Neutral until it matters:
// ≥80 % warning, ≥95 % danger. value < 0 = unknown (track only).
Item {
    id: root
    property real value: 0
    property int size: 16
    property real thickness: 2
    property color trackColor: Theme.bgActive
    property color fillColor: value >= 0.95 ? Theme.danger : value >= 0.8 ? Theme.warning : Theme.textSecondary

    implicitWidth: size
    implicitHeight: size

    readonly property real _r: (size - thickness) / 2
    readonly property real _v: Math.max(0, Math.min(1, value))

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: root.trackColor
            strokeWidth: root.thickness
            fillColor: "transparent"
            PathAngleArc {
                centerX: root.size / 2; centerY: root.size / 2
                radiusX: root._r; radiusY: root._r
                startAngle: 0; sweepAngle: 360
            }
        }
        ShapePath {
            strokeColor: root.value < 0 ? "transparent" : root.fillColor
            strokeWidth: root.thickness
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            PathAngleArc {
                centerX: root.size / 2; centerY: root.size / 2
                radiusX: root._r; radiusY: root._r
                startAngle: -90
                sweepAngle: 360 * root._v
                Behavior on sweepAngle { NumberAnimation { duration: Theme.motionSlow; easing.type: Easing.OutCubic } }
            }
        }
    }
}
