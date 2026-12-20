import QtQuick

// A field of every hue (across) and saturation (down) at full brightness:
// press or drag to pick. It stays left to right in every language, as the
// hues are a spectrum rather than text.
Item {
    id: field

    property color color: "white"
    property real radius: 0
    // Whether the light shows a color now, so the marker has something to mark.
    property bool marked: true
    signal picked(color color)

    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    Rectangle {
        anchors.fill: parent
        radius: field.radius
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "#ff0000" }
            GradientStop { position: 1 / 6; color: "#ffff00" }
            GradientStop { position: 2 / 6; color: "#00ff00" }
            GradientStop { position: 3 / 6; color: "#00ffff" }
            GradientStop { position: 4 / 6; color: "#0000ff" }
            GradientStop { position: 5 / 6; color: "#ff00ff" }
            GradientStop { position: 1.0; color: "#ff0000" }
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: field.radius
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#00ffffff" }
            GradientStop { position: 1.0; color: "#ffffffff" }
        }
    }

    // The marker sits where the current color is; white and grey have no
    // hue, so they sit at the bottom.
    Rectangle {
        visible: field.marked
        width: 22
        height: 22
        radius: 11
        x: Math.max(0, field.color.hsvHue) * field.width - width / 2
        y: (1 - field.color.hsvSaturation) * field.height - height / 2
        color: field.color
        border.color: "white"
        border.width: 3
        Rectangle {
            anchors.fill: parent
            anchors.margins: -1
            radius: width / 2
            color: "transparent"
            border.color: "#80000000"
        }
    }

    MouseArea {
        anchors.fill: parent
        preventStealing: true
        function pick(mouse) {
            const hue = Math.min(Math.max(mouse.x / width, 0), 0.999)
            const saturation = 1 - Math.min(Math.max(mouse.y / height, 0), 1)
            field.picked(Qt.hsva(hue, saturation, 1, 1))
        }
        onPressed: mouse => pick(mouse)
        onPositionChanged: mouse => { if (pressed) pick(mouse) }
    }
}
