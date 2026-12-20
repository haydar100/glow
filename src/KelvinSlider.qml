import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A white temperature on a warm-to-cool track, with its name and value:
// the circadian rhythm's night and day whites.
ColumnLayout {
    id: root

    property string label
    // The value from the backend; moving the handle reports one with moved().
    property int kelvin: 4000
    signal moved(int kelvin)

    spacing: 0

    RowLayout {
        Layout.fillWidth: true
        Label { Layout.fillWidth: true; text: root.label }
        Label {
            text: qsTr("%1 K").arg(Number(slider.pressed ? slider.value : root.kelvin).toLocaleString(Qt.locale(), 'f', 0))
            color: theme.colors.muted
        }
    }
    Slider {
        id: slider
        objectName: root.objectName + "Slider"
        Layout.fillWidth: true
        from: 2200
        to: 6500
        stepSize: 100
        focusPolicy: Qt.NoFocus
        onMoved: root.moved(value)
        // Moving the handle would break a plain binding.
        Binding on value { value: root.kelvin; when: !slider.pressed }
        background: Rectangle {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: slider.availableWidth
            height: 6
            radius: 3
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: slider.mirrored ? 1 : 0; color: "#ffa13d" }
                GradientStop { position: 0.5; color: "#fff1dc" }
                GradientStop { position: slider.mirrored ? 0 : 1; color: "#cfe0ff" }
            }
        }
    }
}
