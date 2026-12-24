# Razermap

A Synapse-style key remapper for Razer devices built for Omarchy and Hyprland using C++ and Qt Quick.

## Supported Devices

- **Razer Tartarus V2 Pro** (`1532:02eb`) — 27 keys, the three buttons beside the thumbstick, the thumbstick click, and the analog thumbstick as 4-Way / 8-Way keys or as a gamepad stick
- **Razer Viper V3 Pro** (`1532:00c1` / `00c0` / `00b8`) — primary buttons, scroll wheel, thumb side buttons, the bottom button, and DPI stages
- **Razer Naga V3 Pro** (`1532:00e8` / `00e7`, plus Naga V2 Pro) — every top and edge button, the tilt wheel, the bottom button, the magnetic side plate switcher (2 / 6 / 12 buttons), and DPI stages
- **Razer BlackWidow V4 75%** (`1532:02a5`, Japanese layout) — every key, `Fn`, the two round buttons, and the roller

## Features

- Visual click-to-bind device layouts following your live Omarchy theme (light/dark, palette, and Hyprland corner radius) and display language (`en`, `ja`, `da`)
- Key & shortcut remapping with live shortcut capture, modifier toggles, mouse buttons, media keys, and per-button disable
- Up to five DPI stages per mouse profile, switched from the window or by any button bound to Next DPI, DPI +, or DPI −
- Per-device profiles with event-driven **Hyprland active-window auto-switching** (via Hyprland's IPC event socket). Each profile lists the apps that switch to it; the app you last used is offered with one click
- Editing a profile never changes the one in use: the list picks what you edit, and the focused app (or "Use this profile" with auto-switching off) picks what the remapper uses
- Linux `evdev` + `uinput` remapper engine with stuck-key protection on mid-hold profile switches
- Independent of what is stored on the device: see [How Remapping Works](#how-remapping-works)
- Headless CLI and daemon subcommands (`razermap daemon`, `razermap devices --json`, `razermap status --json`)
- `razermap onboard --json` reads the button assignments stored on a Naga V3 Pro through the Mouse Dock Pro, without changing them

## Keyboard Shortcuts

| Key | Action |
|---|---|
| `1` – `4` | Switch between Tartarus V2 Pro, Viper V3 Pro, Naga V3 Pro, and BlackWidow V4 75% |
| `M` | Cycle Tartarus thumbstick mode (`4-Way` → `8-Way` → `Analog`) |
| `N` | Create a new profile |
| `R` | Record a key or a shortcut for the selected button |
| `Space` | Start or stop the remapper |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit |

## Permissions for Live Remapping

Razermap reads `/dev/input/event*`, talks to the devices over `/dev/hidraw*`, and writes `/dev/uinput` as your own user. It needs no other driver or daemon: the kernel's standard HID drivers handle the devices. Install the udev rule, which lets the logged-in user use the supported Razer devices (and nothing else) and create the virtual output device. The supported devices include a keyboard, so with the rule installed any program running as you can read what is typed on it:

```bash
sudo install -m 0644 share/70-razermap.rules /etc/udev/rules.d/70-razermap.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```

`razermap status` lists anything that is still missing.

## How Remapping Works

While the remapper runs, Razermap puts each device into its driver mode. In that mode the device ignores the button assignments in its onboard memory and always sends the same input for the same button, so what a button does depends only on the Razermap profile in use, not on what Synapse or another computer stored on the device.

- Buttons the device has no standard key for (the Naga's extra top and edge buttons and its wheel tilt, the Tartarus's thumb buttons and stick click, the Viper's bottom button) arrive as vendor reports over hidraw. They do nothing until a profile gives them a key.
- The Tartarus thumbstick arrives as a gamepad stick. In the 4-Way and 8-Way modes Razermap takes it over and sends a key for each direction; in the Analog mode it leaves the stick to the device's own gamepad. The stick's orientation and whether it is the left or the right stick are written to the device's active settings when the remapper starts and when the profile changes.
- The Naga reports which side plate is attached, and tells Razermap when it is swapped. The window marks the attached plate, and the remapper uses that plate's bindings. The plate picker only chooses which plate's layout you are editing, so the 2-, 6-, and 12-button plates can each be set up whichever one is on the mouse.
- A mouse in driver mode no longer switches DPI by itself, so Razermap does it. Each profile holds its own DPI stages and which one is active; Razermap writes them to the mouse's active settings when the remapper starts, when the profile changes, and when a button bound to a DPI action is pressed. As in normal mode, the Viper's bottom button steps to the next stage and the Naga's two buttons beside the left button step up and down. A profile with no stages yet takes the ones the mouse had the first time it is used.
- The BlackWidow sends its `Fn` key and round buttons as vendor reports and its roller as a mouse wheel, and in driver mode it no longer acts on them itself. Razermap gives them the keys the keyboard sends in its normal mode: Play/Pause and Mute for the round buttons, volume for the roller, and, while `Fn` is held, Print Screen on `P`, Sleep on `Del`, Home on `PgUp`, End on `PgDn`, and Num Lock on `Ins`. The round buttons and the roller can be rebound like any key; the `Fn` combinations are fixed, and stop when `Fn` itself is bound to a key or disabled. The layout shown is the one the switches have, whatever keycaps are on them.
- When the remapper stops, the device returns to its normal mode, and the stick settings and DPI stages to what they were. These active settings are the only things Razermap writes to a device; the profiles saved in its onboard memory are not touched. If Razermap is killed before it can do that, the device stays in driver mode until it is powered off and on, or until Razermap runs again, and a mouse keeps the DPI stages Razermap last wrote.
- Functions the device performed by itself through its onboard assignments, such as switching between the profiles saved on a mouse, or the BlackWidow's backlight brightness (`Fn`+`F11`/`F12`), macro recording (`Fn`+`F9`), and gaming mode (`Fn`+`F10`), are not carried out in driver mode.

## Connection States

| Shown as | Meaning |
|---|---|
| Connected by cable | The device is plugged in by cable. |
| Receiver detected | The device's own wireless receiver is plugged in. The receiver does not report whether the mouse itself is switched on. |
| Connected through the dock | The mouse is paired with a Razer Mouse Dock Pro (`1532:00a4`) and answering it. |
| On the dock, not responding | The mouse is paired with the dock but asleep, switched off, or out of range. |
| Not connected | Neither the device, its receiver, nor a dock carrying it is plugged in. |

The state is shown by the shape of the mark beside each device (filled, half, or hollow) as well as in words, so it reads on themes whose colors are all alike.

A Mouse Dock Pro shows up under its own USB id whatever mouse it carries, so Razermap asks the dock which mouse is paired with it and remaps the dock's input as that mouse.

## Build & Test

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local
```

Config is saved atomically to `~/.config/razermap/config.json`.
