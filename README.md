# Glow

Control your WiZ lights from the desktop. Glow finds the bulbs on your local
network by itself (no account, no cloud) and lets you turn them on and off,
dim them, set a white temperature or a color, and start scenes, for one light
or all of them at once.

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
```

Each exits 0 when every light confirmed the change, and 1 otherwise, with the
reason on stderr. The lights found last time answer at once; only when none of
them do does it sweep the network, which takes a few seconds.

## Omarchy bar widget

`omarchy-plugin/haydar100.glow` is a bar widget for the Omarchy shell: click it
to turn the lights on or off, right-click it for a switch per light, and
middle-click it to open Glow. It needs `glow` installed, and runs it only when
you click or open the card, never in the background.

```sh
cp -r omarchy-plugin/haydar100.glow ~/.config/omarchy/plugins/
omarchy bar put haydar100.glow --section right
```

## Build

```sh
bin/build
bin/test
cmake --install build --prefix ~/.local   # adds Glow to the app launcher
```
