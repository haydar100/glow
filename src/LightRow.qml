import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One light in the list: how it glows, its name and state, and its switch.
Rectangle {
    id: row

    property bool selected: false
    property string title
    property string subtitle
    property color swatch: "white"
    // Required, so a list's delegate takes them from the model's roles.
    required property bool lit
    required property bool reachable

    signal clicked()
    signal doubleClicked()
    signal toggled()

    implicitHeight: 60
    radius: Math.min(6, theme.radius)
    color: selected ? theme.colors.selection
         : mouse.containsMouse ? Qt.rgba(theme.colors.selection.r, theme.colors.selection.g, theme.colors.selection.b, 0.5)
         : "transparent"

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: row.clicked()
        onDoubleClicked: row.doubleClicked()
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 4
        spacing: 12

        // A dot in the light's color, with a halo while it is on.
        Item {
            Layout.preferredWidth: 28
            Layout.preferredHeight: 28
            Rectangle {
                anchors.centerIn: parent
                width: 28
                height: 28
                radius: 14
                color: row.swatch
                opacity: row.lit ? 0.3 : 0
            }
            Rectangle {
                anchors.centerIn: parent
                width: 16
                height: 16
                radius: 8
                color: row.lit ? row.swatch : "transparent"
                border.color: row.lit ? Qt.darker(row.swatch, 1.3) : theme.colors.muted
                border.width: row.lit ? 1 : 2
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label {
                Layout.fillWidth: true
                text: row.title
                font.bold: row.selected
                elide: Text.ElideRight
                opacity: row.reachable ? 1 : 0.6
            }
            Label {
                Layout.fillWidth: true
                text: row.subtitle
                font.pixelSize: 12
                color: row.reachable ? theme.colors.muted : theme.colors.red
                elide: Text.ElideRight
            }
        }

        Switch {
            checked: row.lit
            enabled: row.reachable
            focusPolicy: Qt.NoFocus
            onToggled: {
                row.toggled()
                // The model decides; put the binding back if it doesn't change.
                checked = Qt.binding(() => row.lit)
            }
        }
    }
}
