import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Turns the WiZ lights on and off through the `glow` command: left click
// toggles them all, right click lists each light, middle click opens Glow.
// It asks the lights how they are when it loads and whenever the card opens,
// rather than polling.
BarWidget {
  id: root
  moduleName: "haydar100.glow"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  // What `glow status --json` last said, cleaned of anything unexpected.
  property var lights: []
  property bool anyOn: false
  // "" while it works, "error" when glow failed or isn't installed.
  property string problem: ""
  property bool loaded: false
  property bool popupOpen: false
  // A command asked for while another runs goes next, so clicks aren't lost.
  property var queued: null

  // Whether every light follows the circadian rhythm.
  readonly property bool allCircadian: {
    if (lights.length === 0) return false
    for (var i = 0; i < lights.length; i++) if (!lights[i].circadian) return false
    return true
  }

  readonly property int onCount: {
    var n = 0
    for (var i = 0; i < lights.length; i++) if (lights[i].on && lights[i].reachable) n++
    return n
  }

  // The shape the shell's summon and toggle look for, so
  // `omarchy-shell shell toggle haydar100.glow` opens the card from a key.
  readonly property bool opened: popupOpen
  function open() { popupOpen = true }
  function close() { popupOpen = false }

  function glow(args) {
    if (proc.running) { queued = args; return }
    proc.command = ["glow"].concat(args).concat(["--json"])
    proc.running = true
  }

  function refresh() { glow(["status"]) }

  // The JSON comes from glow, but its names come from a file the user edits:
  // keep only the fields used, as plain values, and not too many of them.
  function update(raw) {
    var data
    try { data = JSON.parse(String(raw).slice(0, 65536)) } catch (e) { return false }
    if (!data || !Array.isArray(data.lights)) return false
    var clean = []
    for (var i = 0; i < data.lights.length && i < 64; i++) {
      var l = data.lights[i] || {}
      var mac = String(l.mac || "").replace(/[^0-9a-fA-F]/g, "").slice(0, 12)
      if (mac === "") continue
      clean.push({
        mac: mac,
        name: String(l.name || "").slice(0, 64),
        kind: String(l.kind || ""),
        on: l.on === true,
        reachable: l.reachable !== false,
        circadian: l.circadian === true,
        brightness: Math.max(0, Math.min(100, Number(l.brightness) || 0))
      })
    }
    lights = clean
    anyOn = data.anyOn === true
    return true
  }

  function lightName(light) {
    if (light.name !== "") return light.name
    var tag = light.mac.slice(-4).toUpperCase()
    if (light.kind === "color") return strings.t("light.color").arg(tag)
    if (light.kind === "white") return strings.t("light.white").arg(tag)
    return strings.t("light.plain").arg(tag)
  }

  // Whether the Glow window is running, asked each time the card opens, so
  // Quit Glow shows only when there is something to quit.
  property bool appRunning: false

  Component.onCompleted: refresh()
  onPopupOpenChanged: if (popupOpen) { refresh(); runningCheck.running = true }

  Process {
    id: runningCheck
    command: ["glow", "running"]
    onExited: function(exitCode) { root.appRunning = exitCode === 0 }
  }

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  Process {
    id: proc
    stdout: StdioCollector {
      id: output
      waitForEnd: true
    }
    onExited: function(exitCode) {
      // A light that didn't confirm still leaves the others' state to show.
      var parsed = root.update(output.text)
      root.problem = parsed && (exitCode === 0 || root.lights.length > 0) ? "" : "error"
      root.loaded = true
      if (root.queued) {
        var next = root.queued
        root.queued = null
        root.glow(next)
      }
    }
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.problem !== "" || (root.loaded && root.lights.length === 0) ? "󱧤" : root.anyOn ? "󰛨" : "󰌶"
    dimmed: !root.anyOn
    tooltipText: root.popupOpen ? ""
      : root.problem !== "" ? strings.t("tooltip.error")
      : root.loaded && root.lights.length === 0 ? strings.t("popup.none")
      : (root.anyOn ? strings.tn("tooltip.on", root.onCount).arg(Commons.I18n.formatNumber(root.onCount)).arg(Commons.I18n.formatNumber(root.lights.length))
                    : strings.t("tooltip.off")) + "\n" + strings.t("tooltip.hint")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.popupOpen = !root.popupOpen
      } else if (mouseButton === Qt.MiddleButton) {
        root.popupOpen = false
        Quickshell.execDetached(["glow"])
      } else {
        // Shown at once; glow's answer confirms it.
        root.anyOn = !root.anyOn
        root.glow(["toggle"])
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(300))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(4)

      Text {
        textFormat: Text.PlainText
        text: strings.t("popup.title")
        color: Commons.Color.popups.text
        font.family: Style.font.family
        font.pixelSize: Style.font.subtitle
        font.bold: true
        bottomPadding: Style.space(6)
      }

      Text {
        visible: root.loaded && root.lights.length === 0
        width: parent.width
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        text: root.problem !== "" ? strings.t("tooltip.error") : strings.t("popup.none")
        color: Commons.Color.popups.text
        opacity: 0.7
        font.family: Style.font.family
        font.pixelSize: Style.font.body
      }

      Repeater {
        // "All lights" first, when there is more than one.
        model: root.lights.length > 1 ? [null].concat(root.lights) : root.lights
        delegate: Item {
          id: row
          required property var modelData
          readonly property bool isAll: modelData === null
          readonly property bool lit: isAll ? root.anyOn : modelData.on && modelData.reachable
          width: column.width
          height: Math.max(toggle.implicitHeight, labels.implicitHeight) + Style.space(4)

          Column {
            id: labels
            anchors.left: parent.left
            anchors.right: toggle.left
            anchors.rightMargin: Style.space(12)
            anchors.verticalCenter: parent.verticalCenter

            Text {
              width: parent.width
              elide: Text.ElideRight
              textFormat: Text.PlainText
              text: row.isAll ? strings.t("popup.all") : root.lightName(row.modelData)
              color: Commons.Color.popups.text
              font.family: Style.font.family
              font.pixelSize: Style.font.body
              font.bold: row.isAll
            }
            Text {
              visible: !row.isAll && (!row.modelData.reachable || row.modelData.on)
              width: parent.width
              textFormat: Text.PlainText
              text: row.isAll ? "" : !row.modelData.reachable ? strings.t("popup.notResponding")
                : row.modelData.circadian ? strings.t("popup.circadianLevel").arg(Commons.I18n.formatNumber(row.modelData.brightness))
                : Commons.I18n.formatNumber(row.modelData.brightness) + " %"
              color: Commons.Color.popups.text
              opacity: 0.6
              font.family: Style.font.family
              font.pixelSize: Style.font.bodySmall
            }
          }

          ToggleSwitch {
            id: toggle
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            checked: row.lit
            busy: proc.running
            interactive: row.isAll || row.modelData.reachable
            onToggled: {
              if (row.isAll) {
                root.anyOn = !root.anyOn
                root.glow([root.anyOn ? "on" : "off"])
              } else {
                root.glow([row.lit ? "off" : "on", row.modelData.mac])
              }
            }
          }
        }
      }

      // The circadian rhythm for every light, as Glow's own switch does.
      Item {
        visible: root.lights.length > 0
        width: column.width
        height: Math.max(rhythmToggle.implicitHeight, rhythmLabels.implicitHeight) + Style.space(10)

        Rectangle {
          anchors.top: parent.top
          width: parent.width
          height: 1
          color: Commons.Color.popups.text
          opacity: 0.12
        }

        Column {
          id: rhythmLabels
          anchors.left: parent.left
          anchors.right: rhythmToggle.left
          anchors.rightMargin: Style.space(12)
          anchors.verticalCenter: parent.verticalCenter
          anchors.verticalCenterOffset: Style.space(3)

          Text {
            width: parent.width
            elide: Text.ElideRight
            textFormat: Text.PlainText
            text: strings.t("popup.circadian")
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.body
          }
          Text {
            width: parent.width
            elide: Text.ElideRight
            textFormat: Text.PlainText
            text: strings.t("popup.circadianHint")
            color: Commons.Color.popups.text
            opacity: 0.6
            font.family: Style.font.family
            font.pixelSize: Style.font.bodySmall
          }
        }

        ToggleSwitch {
          id: rhythmToggle
          objectName: "circadianToggle"
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          anchors.verticalCenterOffset: Style.space(3)
          checked: root.allCircadian
          busy: proc.running
          onToggled: root.glow(["circadian", root.allCircadian ? "off" : "on"])
        }
      }

      PopupMenuRow {
        width: parent.width
        text: strings.t("popup.open")
        onTriggered: {
          root.popupOpen = false
          Quickshell.execDetached(["glow"])
        }
      }

      PopupMenuRow {
        objectName: "quitApp"
        width: parent.width
        visible: root.appRunning
        text: strings.t("popup.quit")
        onTriggered: {
          root.popupOpen = false
          root.appRunning = false
          Quickshell.execDetached(["glow", "quit"])
        }
      }
    }
  }
}
