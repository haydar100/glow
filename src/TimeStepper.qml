import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A time of day with − and + on either side, in quarter hours: when the
// rhythm's day or night starts. Hold a button to run, or scroll over the time.
RowLayout {
    id: root

    property string label
    // Minutes after midnight, from the backend.
    property int minutes: 0
    // Whether a step back or forward is allowed; the window asks the backend.
    property bool canEarlier: true
    property bool canLater: true
    signal stepped(int minutes)

    readonly property int step: 15

    spacing: 0

    function earlier() { if (canEarlier) stepped(minutes - step) }
    function later() { if (canLater) stepped(minutes + step) }

    Label {
        text: root.label
        color: theme.colors.muted
        Layout.rightMargin: 4
    }
    ToolButton {
        objectName: root.objectName + "Earlier"
        text: "−"
        enabled: root.canEarlier
        autoRepeat: true
        focusPolicy: Qt.NoFocus
        Layout.preferredHeight: 32
        Layout.preferredWidth: 32
        topInset: 0
        bottomInset: 0
        Material.roundedScale: theme.radius
        onClicked: root.earlier()
        Accessible.name: qsTr("Earlier")
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Earlier")
    }
    Label {
        objectName: root.objectName + "Time"
        // Wide enough for "23:45" or "11:45 PM", so the buttons stay put.
        Layout.minimumWidth: timeMetrics.width + 4
        horizontalAlignment: Text.AlignHCenter
        font.bold: true
        text: backend.timeText(root.minutes, translator.language)
        TextMetrics { id: timeMetrics; font.bold: true; text: backend.timeText(23 * 60 + 45, translator.language) }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => event.angleDelta.y > 0 ? root.later() : root.earlier()
        }
    }
    ToolButton {
        objectName: root.objectName + "Later"
        text: "+"
        enabled: root.canLater
        autoRepeat: true
        focusPolicy: Qt.NoFocus
        Layout.preferredHeight: 32
        Layout.preferredWidth: 32
        topInset: 0
        bottomInset: 0
        Material.roundedScale: theme.radius
        onClicked: root.later()
        Accessible.name: qsTr("Later")
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Later")
    }
}
