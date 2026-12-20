# Glow

Control your WiZ lights from the desktop. Glow finds the bulbs on your local
network by itself (no account, no cloud) and lets you turn them on and off,
dim them, set a white temperature or a color, and start scenes, for one light
or all of them at once.

## Circadian rhythm

Glow can move lights along a circadian rhythm: warm and dim at night, cool and
bright around noon, and warm again through the evening, following sunrise and
sunset where you are (from your time zone; no location is looked up online).
Turn it on per light, or for all of them, with the switch under Brightness or `R`.
Two sliders under it set how warm the nights get and how cool the days (2,200 K
and 5,500 K to start); the whole day stretches between them, for every light.

The day follows the sun, or **My hours**: set when the day starts (the
morning warm-up begins) and when the night starts (the lights reach their
night white), in quarter hours, with − and + or by scrolling over the time.
Night may start after midnight. **Presets** has Early bird, Office hours and
Night owl, and a switch for other hours at weekends, so Saturday and Sunday
can sleep in.

- Lights that are off stay off; the rhythm moves the ones that are on, and a
  light you switch on comes on at the step it is at.
- Pick a color, scene, white or brightness yourself, here or on your phone,
  and that light stops following, as in the WiZ app.
- While the window is open it steps every minute. With it closed, a background
  job runs `glow circadian` every five minutes: a systemd user timer
  (`glow-circadian.timer`) on Linux, a scheduled task on Windows. Glow sets it
  up when the first light starts following and removes it after the last stops.
- The WiZ app keeps its own rhythm on the bulbs through WiZ's cloud; the bulbs'
  local protocol can't store a schedule, so Glow's needs this computer on.

It talks to the bulbs directly over WiZ's local UDP protocol (port 38899). The
bulbs must already be set up in the WiZ app, on the same network as this computer.
Discovery asks every address on the local network directly, so it works with
ufw's default rules, which drop replies to broadcasts.

Names you give the lights are kept in `~/.config/glow/lights.json`.

## Shortcuts

| Key | Action |
| --- | --- |
| ↑ ↓ | Choose a light |
| A | Choose all lights |
| Space | Turn on or off |
| ← → | Dimmer or brighter |
| W | White |
| C | Color |
| S | Scenes |
| R | Circadian rhythm on or off |
| E | Name the light (or double-click it) |
| F5 | Search again |
| ? | Show or hide the shortcuts |
| Q | Quit |

## Command line

The same binary works without a window, for scripts and the bar:

```sh
glow status [--json]          # each light and whether it is on
glow toggle [light] [--json]  # off if any is on, otherwise on
glow on [light]               # a light (by name or MAC), or all of them
glow off [light]
glow circadian on|off [light] # start or stop the circadian rhythm
glow circadian                # move the lights that follow it (the background job)
```

Each exits 0 when every light confirmed the change, and 1 otherwise, with the
reason on stderr. The lights found last time answer at once; only when none of
them do does it sweep the network, which takes a few seconds.

## Omarchy bar widget

`omarchy-plugin/haydar100.glow` is a bar widget for the Omarchy shell: click it
to turn the lights on or off, right-click it for a switch per light and one
for the circadian rhythm, and middle-click it to open Glow. It needs `glow` installed, and runs it only when
you click or open the card, never in the background.

```sh
cp -r omarchy-plugin/haydar100.glow ~/.config/omarchy/plugins/
omarchy bar put haydar100.glow --section right
```

`omarchy-shell shell toggle haydar100.glow` opens its card, for a key binding.
While the Glow window is running, the card ends with **Quit Glow**.

Glow runs one window at a time: opening it again brings the running window
forward. `glow running` tells whether it is running, and `glow quit` closes it.
After updating the widget's files, restart the shell (`omarchy-restart-shell`):
Quickshell keeps its first copy of a plugin outside its own folder.

## Windows 11

Glow runs on Windows 11 as well: download `glow-windows-x64.zip` from the
latest release (or from the newest run of the Build workflow), unzip it
anywhere, and run `glow.exe`. Nothing else needs installing.

- The first time it looks for lights, Windows Firewall may ask whether Glow
  may use the network: allow it on private networks.
- It follows Windows' light or dark mode and your accent color. It is in
  English there, as the language comes from Omarchy's setting.
- The commands work from PowerShell or a terminal: `.\glow.exe status`.
- Glow sits in the notification area (the tray), like the bar widget on
  Omarchy: click its bulb to turn the lights on or off, right-click it for
  each light, the circadian rhythm, opening Glow, and **Start with Windows**,
  which starts it in the tray when you sign in. Closing the window leaves it
  there; Quit in the menu (or `Q` in the window) ends it.

To build it yourself: install Qt 6.8 or newer for MSVC and Visual Studio's C++
tools, then from a Developer PowerShell:

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
cmake --install build --prefix glow
windeployqt --release --qmldir src --compiler-runtime glow\glow.exe
```

## Build on Linux

```sh
bin/build
bin/test
cmake --install build --prefix ~/.local   # adds Glow to the app launcher
```
