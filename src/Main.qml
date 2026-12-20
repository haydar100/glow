import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 640
    minimumWidth: 720
    minimumHeight: 520
    visible: true
    title: "Glow"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // The light the right side controls: a row in backend.lights, or -1 for
    // all of them at once.
    property int selected: -1
    // Which controls show: 0 white, 1 color, 2 scenes.
    property int tab: 0
    // The tab shown: the one picked, unless this light can't do it.
    readonly property int shownTab: tab === 0 && !curHasTemperature ? (curHasColor ? 1 : 2)
                                  : tab === 1 && !curHasColor ? (curHasTemperature ? 0 : 2)
                                  : tab

    // What the right side shows, for one light or for all of them.
    readonly property var current: selected >= 0 ? list.currentItem : null
    readonly property bool all: selected < 0
    readonly property bool curOn: current ? current.lit && current.reachable : backend.lights.anyOn
    readonly property int curBrightness: current ? current.brightness : backend.lights.brightness
    readonly property int curTemperature: current ? current.temperature : 4000
    readonly property color curColor: current ? current.lightColor : "white"
    readonly property int curScene: current ? current.scene : 0
    readonly property bool curHasColor: current ? current.hasColor : backend.lights.anyColor
    readonly property bool curHasTemperature: current ? current.hasTemperature : backend.lights.anyTemperature
    readonly property bool curReachable: current ? current.reachable : true
    readonly property bool curCircadian: current ? current.circadian : backend.lights.allCircadian
    readonly property int minTemperature: curHasColor ? 2200 : 2700

    function lightName(name, mac, hasColor, hasTemperature) {
        if (name !== "")
            return name
        const tag = mac.slice(-4).toUpperCase()
        if (hasColor)
            return qsTr("Color light %1").arg(tag)
        if (hasTemperature)
            return qsTr("White light %1").arg(tag)
        return qsTr("Light %1").arg(tag)
    }

    function percent(value) {
        return qsTr("%1%").arg(Number(value).toLocaleString(Qt.locale(), 'f', 0))
    }

    // Opening a light shows the controls for what it is doing now.
    function showMode() {
        if (current && current.mode === "color")
            tab = 1
        else if (current && current.mode === "scene")
            tab = 2
        else
            tab = curHasTemperature ? 0 : (curHasColor ? 1 : 2)
    }
    onSelectedChanged: showMode()

    // The lights may have been changed from a phone or a switch meanwhile.
    onActiveChanged: if (active && backend.lights.count > 0) backend.refresh()

    // Single-key shortcuts are off while the name field has the keyboard.
    readonly property bool typing: renameDialog.opened
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: !win.typing && backend.lights.count > 0; onActivated: backend.togglePower(win.selected) }
    Shortcut { sequence: "Up"; enabled: !win.typing; onActivated: win.selected = Math.max(-1, win.selected - 1) }
    Shortcut { sequence: "Down"; enabled: !win.typing; onActivated: win.selected = Math.min(backend.lights.count - 1, win.selected + 1) }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: win.selected = -1 }
    // The slider is mirrored in right-to-left languages, so the arrows follow it.
    Shortcut { sequence: "Right"; enabled: !win.typing && backend.lights.count > 0; onActivated: backend.stepBrightness(win.selected, win.rightToLeft ? -10 : 10) }
    Shortcut { sequence: "Left"; enabled: !win.typing && backend.lights.count > 0; onActivated: backend.stepBrightness(win.selected, win.rightToLeft ? 10 : -10) }
    Shortcut { sequence: "W"; enabled: !win.typing && win.curHasTemperature; onActivated: win.tab = 0 }
    Shortcut { sequence: "C"; enabled: !win.typing && win.curHasColor; onActivated: win.tab = 1 }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: win.tab = 2 }
    Shortcut { sequence: "E"; enabled: !win.typing && !win.all; onActivated: renameDialog.open() }
    Shortcut { sequence: "R"; enabled: !win.typing && backend.lights.count > 0; onActivated: backend.setCircadian(win.selected, !win.curCircadian) }
    Shortcut { sequence: "F5"; enabled: !win.typing; onActivated: backend.scan() }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // The lights.
            Rectangle {
                Layout.preferredWidth: 320
                Layout.fillHeight: true
                color: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04))

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.bottomMargin: 8
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Lights")
                            font.pixelSize: 20
                            font.bold: true
                        }
                        BusyIndicator {
                            Layout.preferredWidth: 28
                            Layout.preferredHeight: 28
                            running: backend.scanning
                            visible: running
                        }
                        ToolButton {
                            objectName: "rescan"
                            // A refresh arrow drawn here, as not every font has one.
                            icon.source: "qrc:/refresh.svg"
                            icon.color: theme.foreground
                            enabled: !backend.scanning
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Search again (F5)")
                            onClicked: backend.scan()
                        }
                    }

                    // All of them at once.
                    LightRow {
                        objectName: "allRow"
                        Layout.fillWidth: true
                        visible: backend.lights.count > 1
                        selected: win.all
                        title: qsTr("All lights")
                        subtitle: backend.lights.anyOn ? qsTr("%Ln lights", "", backend.lights.count) : qsTr("All off")
                        swatch: "#ffd9a0"
                        lit: backend.lights.anyOn
                        reachable: true
                        onClicked: win.selected = -1
                        onToggled: backend.togglePower(-1)
                    }

                    ListView {
                        id: list
                        objectName: "list"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 4
                        model: backend.lights
                        currentIndex: win.selected
                        highlightFollowsCurrentItem: false
                        boundsBehavior: Flickable.StopAtBounds

                        delegate: LightRow {
                            id: row
                            required property int index
                            required property string mac
                            required property string ip
                            required property string name
                            required property int brightness
                            required property int temperature
                            required property color lightColor
                            required property int scene
                            required property string mode
                            required property color glow
                            required property bool hasColor
                            required property bool hasTemperature

                            readonly property string displayName: win.lightName(name, mac, hasColor, hasTemperature)

                            width: ListView.view.width
                            selected: ListView.isCurrentItem
                            title: displayName
                            required property bool circadian
                            subtitle: !reachable ? qsTr("Not responding")
                                : !lit ? qsTr("Off")
                                : circadian ? qsTr("Circadian · %1").arg(win.percent(brightness))
                                : win.percent(brightness)
                            swatch: glow
                            onClicked: win.selected = index
                            onDoubleClicked: { win.selected = index; renameDialog.open() }
                            onToggled: backend.setPower(index, !lit)
                        }

                        // An empty list says why.
                        ColumnLayout {
                            anchors.centerIn: parent
                            width: parent.width - 32
                            visible: list.count === 0
                            spacing: 12

                            Label {
                                objectName: "emptyMessage"
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                font.pixelSize: 15
                                text: backend.problem === "network" ? qsTr("Not connected to a network")
                                    : backend.problem === "socket" ? qsTr("Couldn't open a network socket")
                                    : backend.scanning ? qsTr("Looking for lights…")
                                    : qsTr("No lights found")
                            }
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                visible: !backend.scanning
                                color: theme.colors.muted
                                text: qsTr("Make sure the lights are on and set up in the WiZ app, on the same network as this computer.")
                            }
                            Button {
                                Layout.alignment: Qt.AlignHCenter
                                visible: !backend.scanning
                                text: qsTr("Search again")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: backend.scan()
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: theme.colors.selection
            }

            // The selected light's controls.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                Label {
                    anchors.centerIn: parent
                    visible: backend.lights.count === 0
                    text: qsTr("Your lights will show here")
                    color: theme.colors.muted
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 32
                    spacing: 20
                    visible: backend.lights.count > 0

                    // The name, and the power.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                objectName: "lightTitle"
                                Layout.fillWidth: true
                                text: win.current ? win.current.displayName : qsTr("All lights")
                                font.pixelSize: 28
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                color: win.curReachable ? theme.colors.muted : theme.colors.red
                                elide: Text.ElideRight
                                text: !win.current ? qsTr("%Ln lights", "", backend.lights.count)
                                    : !win.curReachable ? qsTr("Not responding at %1").arg(win.current.ip)
                                    : win.current.ip
                            }
                        }
                        Switch {
                            objectName: "power"
                            checked: win.curOn
                            focusPolicy: Qt.NoFocus
                            onToggled: backend.setPower(win.selected, checked)
                        }
                    }

                    // Brightness.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        RowLayout {
                            Layout.fillWidth: true
                            Label { Layout.fillWidth: true; text: qsTr("Brightness"); font.bold: true }
                            Label {
                                objectName: "brightnessValue"
                                text: win.percent(brightness.pressed ? brightness.value : win.curBrightness)
                                color: theme.colors.muted
                            }
                        }
                        Slider {
                            id: brightness
                            objectName: "brightness"
                            Layout.fillWidth: true
                            from: 10
                            to: 100
                            stepSize: 1
                            focusPolicy: Qt.NoFocus
                            onMoved: backend.setBrightness(win.selected, value)
                            // Moving the handle would break a plain binding.
                            Binding on value { value: win.curBrightness; when: !brightness.pressed }
                        }
                    }

                    // The circadian rhythm: a switch, and the day it follows.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 16
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label { Layout.fillWidth: true; text: qsTr("Circadian rhythm"); font.bold: true }
                                Label {
                                    objectName: "circadianSummary"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: theme.colors.muted
                                    text: win.curCircadian
                                        ? (backend.ownHours ? qsTr("Following your hours: %1 K at %2 now") : qsTr("Following the sun: %1 K at %2 now")).arg(Number(backend.circadianKelvin).toLocaleString(Qt.locale(), 'f', 0)).arg(win.percent(backend.circadianBrightness))
                                        : qsTr("Warm and dim at night, cool and bright by day, following the sun")
                                }
                            }
                            Switch {
                                objectName: "circadian"
                                checked: win.curCircadian
                                focusPolicy: Qt.NoFocus
                                onToggled: backend.setCircadian(win.selected, checked)
                            }
                        }

                        // The day from midnight to midnight, as the light it
                        // gives, with a mark at now. A clock runs left to
                        // right in every language here, like the hues.
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 14
                            visible: win.curCircadian
                            LayoutMirroring.enabled: false
                            LayoutMirroring.childrenInherit: true

                            Row {
                                id: dayStrip
                                anchors.fill: parent
                                Repeater {
                                    model: backend.circadianDay
                                    delegate: Rectangle {
                                        required property color modelData
                                        width: dayStrip.width / 48
                                        height: dayStrip.height
                                        color: modelData
                                    }
                                }
                            }
                            Rectangle {
                                x: backend.dayProgress * parent.width - width / 2
                                y: -3
                                width: 3
                                height: parent.height + 6
                                radius: 1
                                color: theme.foreground
                            }
                        }
                        // When the day happens: by the sun, or by the
                        // user's own hours.
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 6
                            visible: win.curCircadian
                            spacing: 4
                            Repeater {
                                model: [
                                    { label: qsTr("Sun"), own: false, name: "timingSun" },
                                    { label: qsTr("My hours"), own: true, name: "timingHours" }
                                ]
                                delegate: Button {
                                    id: timingButton
                                    required property var modelData
                                    objectName: modelData.name
                                    text: modelData.label
                                    checkable: true
                                    checked: backend.ownHours === modelData.own
                                    highlighted: checked
                                    flat: !checked
                                    focusPolicy: Qt.NoFocus
                                    topInset: 0
                                    bottomInset: 0
                                    Layout.preferredHeight: 30
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.ownHours = modelData.own
                                    contentItem: Label {
                                        text: timingButton.text
                                        font.pixelSize: 13
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                visible: !backend.ownHours
                                elide: Text.ElideRight
                                color: theme.colors.muted
                                font.pixelSize: 12
                                text: qsTr("Sunrise %1 · Sunset %2").arg(backend.sunrise).arg(backend.sunset)
                            }
                            Item { Layout.fillWidth: true; visible: backend.ownHours }
                            ToolButton {
                                objectName: "hoursMenuButton"
                                visible: backend.ownHours
                                text: qsTr("Presets")
                                Layout.preferredHeight: 30
                                topInset: 0
                                bottomInset: 0
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: hoursMenu.popup()

                                Menu {
                                    id: hoursMenu
                                    objectName: "hoursMenu"
                                    Repeater {
                                        model: [
                                            { label: qsTr("Early bird"), day: 6 * 60, night: 21 * 60 + 30 },
                                            { label: qsTr("Office hours"), day: 7 * 60, night: 23 * 60 },
                                            { label: qsTr("Night owl"), day: 9 * 60 + 30, night: 90 }
                                        ]
                                        delegate: MenuItem {
                                            required property var modelData
                                            text: qsTr("%1 · %2 to %3").arg(modelData.label).arg(backend.timeText(modelData.day, translator.language)).arg(backend.timeText(modelData.night, translator.language))
                                            onTriggered: backend.setHours(false, modelData.day, modelData.night)
                                        }
                                    }
                                    MenuSeparator {}
                                    MenuItem {
                                        objectName: "weekendHours"
                                        text: qsTr("Other hours at weekends")
                                        checkable: true
                                        checked: backend.weekendHours
                                        onTriggered: backend.weekendHours = checked
                                    }
                                }
                            }
                        }

                        // The user's hours: weekdays, and weekends if they
                        // differ. A night that starts after midnight belongs
                        // to the evening before.
                        GridLayout {
                            Layout.fillWidth: true
                            visible: win.curCircadian && backend.ownHours
                            columns: 3
                            columnSpacing: 20
                            rowSpacing: 0

                            Label {
                                visible: backend.weekendHours
                                text: qsTr("Weekdays")
                                font.bold: true
                            }
                            TimeStepper {
                                objectName: "dayStart"
                                Layout.columnSpan: backend.weekendHours ? 1 : 2
                                label: qsTr("Day starts")
                                minutes: backend.dayStart
                                canEarlier: backend.validHours(backend.dayStart - step, backend.nightStart)
                                canLater: backend.validHours(backend.dayStart + step, backend.nightStart)
                                onStepped: minutes => backend.setHours(false, minutes, backend.nightStart)
                            }
                            TimeStepper {
                                objectName: "nightStart"
                                label: qsTr("Night starts")
                                minutes: backend.nightStart
                                canEarlier: backend.validHours(backend.dayStart, backend.nightStart - step)
                                canLater: backend.validHours(backend.dayStart, backend.nightStart + step)
                                onStepped: minutes => backend.setHours(false, backend.dayStart, minutes)
                            }

                            Label {
                                visible: backend.weekendHours
                                text: qsTr("Weekends")
                                font.bold: true
                            }
                            TimeStepper {
                                objectName: "weekendDayStart"
                                visible: backend.weekendHours
                                label: qsTr("Day starts")
                                minutes: backend.weekendDayStart
                                canEarlier: backend.validHours(backend.weekendDayStart - step, backend.weekendNightStart)
                                canLater: backend.validHours(backend.weekendDayStart + step, backend.weekendNightStart)
                                onStepped: minutes => backend.setHours(true, minutes, backend.weekendNightStart)
                            }
                            TimeStepper {
                                objectName: "weekendNightStart"
                                visible: backend.weekendHours
                                label: qsTr("Night starts")
                                minutes: backend.weekendNightStart
                                canEarlier: backend.validHours(backend.weekendDayStart, backend.weekendNightStart - step)
                                canLater: backend.validHours(backend.weekendDayStart, backend.weekendNightStart + step)
                                onStepped: minutes => backend.setHours(true, backend.weekendDayStart, minutes)
                            }
                        }

                        // How warm the nights get and how cool the days, for
                        // every light that follows the rhythm.
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            visible: win.curCircadian
                            spacing: 24
                            KelvinSlider {
                                objectName: "night"
                                Layout.fillWidth: true
                                label: qsTr("Night")
                                kelvin: backend.nightKelvin
                                onMoved: kelvin => backend.nightKelvin = kelvin
                            }
                            KelvinSlider {
                                objectName: "day"
                                Layout.fillWidth: true
                                label: qsTr("Day")
                                kelvin: backend.dayKelvin
                                onMoved: kelvin => backend.dayKelvin = kelvin
                            }
                        }
                    }

                    // White, color or scenes.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: [
                                { label: qsTr("White"), key: "W", index: 0, shown: win.curHasTemperature },
                                { label: qsTr("Color"), key: "C", index: 1, shown: win.curHasColor },
                                { label: qsTr("Scenes"), key: "S", index: 2, shown: true }
                            ]
                            delegate: Button {
                                id: tabButton
                                required property var modelData
                                visible: modelData.shown
                                text: modelData.label
                                checkable: true
                                checked: win.shownTab === modelData.index
                                highlighted: checked
                                flat: !checked
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: win.tab = modelData.index
                                contentItem: Label {
                                    text: tabButton.text
                                    font: tabButton.font
                                    color: tabButton.checked ? theme.accentForeground : theme.foreground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        currentIndex: win.shownTab

                        // White.
                        Item {
                            ColumnLayout {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                spacing: 8

                                RowLayout {
                                    Layout.fillWidth: true
                                    Label { Layout.fillWidth: true; text: qsTr("Color temperature"); font.bold: true }
                                    Label {
                                        visible: !win.all
                                        text: qsTr("%1 K").arg(Number(temperature.pressed ? temperature.value : win.curTemperature).toLocaleString(Qt.locale(), 'f', 0))
                                        color: theme.colors.muted
                                    }
                                }
                                Slider {
                                    id: temperature
                                    objectName: "temperature"
                                    Layout.fillWidth: true
                                    from: win.minTemperature
                                    to: 6500
                                    stepSize: 100
                                    focusPolicy: Qt.NoFocus
                                    onMoved: backend.setTemperature(win.selected, value)
                                    Binding on value { value: win.curTemperature; when: !temperature.pressed }
                                    background: Rectangle {
                                        x: temperature.leftPadding
                                        y: temperature.topPadding + temperature.availableHeight / 2 - height / 2
                                        width: temperature.availableWidth
                                        height: 8
                                        radius: 4
                                        gradient: Gradient {
                                            orientation: Gradient.Horizontal
                                            GradientStop { position: temperature.mirrored ? 1 : 0; color: "#ffa13d" }
                                            GradientStop { position: 0.5; color: "#fff1dc" }
                                            GradientStop { position: temperature.mirrored ? 0 : 1; color: "#cfe0ff" }
                                        }
                                    }
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Repeater {
                                        model: [
                                            { label: qsTr("Warm"), kelvin: 2700 },
                                            { label: qsTr("Neutral"), kelvin: 4000 },
                                            { label: qsTr("Daylight"), kelvin: 5000 },
                                            { label: qsTr("Cool"), kelvin: 6500 }
                                        ]
                                        delegate: Button {
                                            required property var modelData
                                            text: modelData.label
                                            flat: true
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.setTemperature(win.selected, modelData.kelvin)
                                        }
                                    }
                                }
                            }
                        }

                        // Color.
                        Item {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 12

                                ColorField {
                                    objectName: "colorField"
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Layout.minimumHeight: 80
                                    radius: Math.min(8, theme.radius)
                                    color: win.curColor
                                    marked: win.current !== null && win.current.mode === "color"
                                    onPicked: color => backend.setColor(win.selected, color)
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Repeater {
                                        model: ["#ff2a2a", "#ff7a00", "#ffd000", "#3cff3c", "#00e0ff", "#2850ff", "#9b30ff", "#ff40b0"]
                                        delegate: Rectangle {
                                            required property string modelData
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 32
                                            radius: Math.min(4, theme.radius)
                                            color: modelData
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: backend.setColor(win.selected, parent.color)
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Scenes. A white-only light runs only the white ones.
                        Item {
                            ScrollView {
                                anchors.fill: parent
                                contentWidth: availableWidth
                                Flow {
                                    width: parent.width
                                    spacing: 8
                                    Repeater {
                                        model: [
                                            { id: 11, label: qsTr("Warm white") },
                                            { id: 12, label: qsTr("Daylight") },
                                            { id: 13, label: qsTr("Cool white") },
                                            { id: 14, label: qsTr("Night light") },
                                            { id: 6, label: qsTr("Cozy") },
                                            { id: 15, label: qsTr("Focus") },
                                            { id: 16, label: qsTr("Relax") },
                                            { id: 18, label: qsTr("TV time") },
                                            { id: 9, label: qsTr("Wake up") },
                                            { id: 10, label: qsTr("Bedtime") },
                                            { id: 29, label: qsTr("Candlelight") },
                                            { id: 30, label: qsTr("Golden white") },
                                            { id: 1, label: qsTr("Ocean") },
                                            { id: 2, label: qsTr("Romance") },
                                            { id: 3, label: qsTr("Sunset") },
                                            { id: 4, label: qsTr("Party") },
                                            { id: 5, label: qsTr("Fireplace") },
                                            { id: 7, label: qsTr("Forest") },
                                            { id: 8, label: qsTr("Pastel colors") },
                                            { id: 17, label: qsTr("True colors") },
                                            { id: 19, label: qsTr("Plant growth") },
                                            { id: 20, label: qsTr("Spring") },
                                            { id: 21, label: qsTr("Summer") },
                                            { id: 22, label: qsTr("Fall") },
                                            { id: 23, label: qsTr("Deep dive") },
                                            { id: 24, label: qsTr("Jungle") },
                                            { id: 25, label: qsTr("Mojito") },
                                            { id: 26, label: qsTr("Club") },
                                            { id: 27, label: qsTr("Christmas") },
                                            { id: 28, label: qsTr("Halloween") },
                                            { id: 31, label: qsTr("Pulse") },
                                            { id: 32, label: qsTr("Steampunk") }
                                        ]
                                        delegate: Button {
                                            id: sceneButton
                                            required property var modelData
                                            visible: win.curHasColor || backend.whiteScenes.indexOf(modelData.id) >= 0
                                            text: modelData.label
                                            highlighted: win.curOn && win.curScene === modelData.id
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.setScene(win.selected, modelData.id)
                                            contentItem: Label {
                                                text: sceneButton.text
                                                font: sceneButton.font
                                                color: sceneButton.highlighted ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Names a light; the name is kept on this computer.
    Dialog {
        id: renameDialog
        objectName: "renameDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Name this light")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            nameField.text = win.current ? win.current.name : ""
            nameField.forceActiveFocus()
        }
        onAccepted: backend.rename(win.selected, nameField.text)

        TextField {
            id: nameField
            objectName: "nameField"
            implicitWidth: 320
            placeholderText: qsTr("Name")
            Material.roundedScale: theme.radius
            LayoutMirroring.enabled: win.rightToLeft
            onAccepted: renameDialog.accept()
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "↑ ↓", action: qsTr("Choose a light") },
                    { keys: "A", action: qsTr("Choose all lights") },
                    { keys: "Space", action: qsTr("Turn on or off") },
                    { keys: "← →", action: qsTr("Dimmer or brighter") },
                    { keys: "W", action: qsTr("White") },
                    { keys: "C", action: qsTr("Color") },
                    { keys: "S", action: qsTr("Scenes") },
                    { keys: "R", action: qsTr("Circadian rhythm on or off") },
                    { keys: "E", action: qsTr("Name the light") },
                    { keys: "F5", action: qsTr("Search again") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 64
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
