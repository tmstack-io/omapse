# Omapse

A key remapper for Razer devices on Omarchy, built with C++ and Qt Quick. It does a small part of what Razer Synapse does on Windows: profiles for each device, button remapping, and DPI stages.

![The Omapse window showing a Tartarus V2 Pro with several keys rebound](docs/screenshot.png)

Omapse is an unofficial project, not affiliated with or endorsed by Razer Inc. or by Omarchy. RAZER is the trademark or registered trademark of Razer Inc.

## Scope

Omapse supports the four devices below, which are the ones its author owns, and no others. Each one was added by recording what the actual device sends: button numbers and commands differ between models, so there is no generic mode for a device that is not listed. It also relies on Omarchy (Hyprland, the Omarchy theme and language, and systemd's `uaccess`) and has not been tried on any other distribution.

While it runs, Omapse changes a device's mode and its active stick and DPI settings, as [How Remapping Works](#how-remapping-works) describes. It comes with no warranty.

## Supported Devices

- **Razer Tartarus V2 Pro** (`1532:02eb`) — 27 keys, the three buttons beside the thumbstick, the thumbstick click, and the analog thumbstick as 4-Way / 8-Way keys or as a gamepad stick
- **Razer Viper V3 Pro** (`1532:00c1`) — primary buttons, scroll wheel, thumb side buttons, the bottom button, and DPI stages
- **Razer Naga V3 Pro** through a Razer Mouse Dock Pro (`1532:00a4`) — every top and edge button, the tilt wheel, the bottom button, the magnetic side plate switcher (2 / 6 / 12 buttons), and DPI stages
- **Razer BlackWidow V4 75%** (`1532:02a5`, Japanese layout) — every key, `Fn`, the two round buttons, and the roller

These are the connections that were tested: the Tartarus and the BlackWidow by cable, the Viper through its own wireless receiver, and the Naga through the dock. The following are recognized because they should behave the same, but none of them has been tried: the Viper V3 Pro by cable (`1532:00c0`), the Naga V3 Pro by cable or through its own receiver (`00e7` / `00e8`), the Viper V3 HyperSpeed (`00b8`), and the Naga V2 Pro (`00a7` / `00a8`). Layouts of the BlackWidow other than the Japanese one are not drawn.

## Features

- Visual click-to-bind device layouts following your live Omarchy theme (light/dark, palette, and Hyprland corner radius) and display language (`en`, `ja`, `da`)
- Key & shortcut remapping with live shortcut capture, toggles for the left and the right modifier keys, mouse buttons, media keys, and per-button disable
- A **Hypershift** layer per profile: a second set of bindings that applies while a button bound to Hypershift is held. The BlackWidow's `Fn` and the Naga's right side button are Hypershift by default
- Keys are named by what they type on your keyboard layout, which Omapse reads from Hyprland: on a Japanese layout the key right of `-` is listed as `^`, on a US layout as `=`. The list also has the characters typed with `Shift` (picking `!` binds `Shift`+`1`) and the numeric keypad
- Up to five DPI stages per mouse profile, switched from the window or by any button bound to Next DPI, DPI +, or DPI −
- Per-device profiles with event-driven **Hyprland active-window auto-switching** (via Hyprland's IPC event socket). Each profile lists the apps that switch to it, picked from the apps that are open or entered as a window class (`*` matches any text)
- A tab for each device that is connected or has settings of its own; the other supported devices are under **Other devices**
- Editing a profile never changes the one in use: the list picks what you edit, and the focused app (or "Use this profile" with auto-switching off) picks what the remapper uses
- Linux `evdev` + `uinput` remapper engine with stuck-key protection on mid-hold profile switches
- Independent of what is stored on the device: see [How Remapping Works](#how-remapping-works)
- A background daemon (`omapse daemon`) does the remapping, so it carries on after the window is closed: see [Running in the Background](#running-in-the-background)
- `omapse devices --json` and `omapse status --json` report the devices and the remapper from the command line
- `omapse onboard --json` reads the button assignments stored on a Naga V3 Pro through the Mouse Dock Pro, without changing them

## Install

Omapse is installed from its source. Building needs CMake, a C++17 compiler, Qt 6 (`qt6-base` and `qt6-declarative`; `qt6-svg` draws the icon at run time), and `libxkbcommon`. Omarchy already has all of them.

```bash
git clone https://github.com/tmstack-io/omapse.git
cd omapse
./bin/install
```

`bin/install` builds Omapse and installs it under `~/.local`, where the app launcher finds it. It also installs the udev rule described under [Permissions for Live Remapping](#permissions-for-live-remapping), and asks for your `sudo` password to do so. Then open Omapse and press **Start**.

To update, pull the new version and run `bin/install` again. It leaves the udev rule alone when that has not changed, and restarts a running daemon so that it uses the new version:

```bash
git pull
./bin/install
```

## Keyboard Shortcuts

| Key | Action |
|---|---|
| `1` – `4` | Switch between the device tabs, in the order they are shown |
| `H` | Switch between the Standard and the Hypershift layer |
| `M` | Cycle Tartarus thumbstick mode (`4-Way` → `8-Way` → `Analog`) |
| `N` | Create a new profile |
| `R` | Record a key or a shortcut for the selected button |
| `Space` | Start or stop the remapper |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit the window (the remapper keeps running) |

## Importing a Synapse Profile

`bin/import-synapse` copies the button assignments of a profile exported from Razer Synapse 4 (a `.synapse4` file) into an Omapse profile. It needs Python 3.10 or later, and handles exports of the Tartarus V2 Pro and the Naga V3 Pro, the two devices whose exports it was checked against.

```bash
bin/import-synapse profiles.synapse4                             # list the profiles in the export
bin/import-synapse profiles.synapse4 FF14 --to FFXIV --dry-run   # show what would change
bin/import-synapse profiles.synapse4 FF14 --to FFXIV             # write it
```

- It writes to the Omapse profile named by `--to`, or by the Synapse profile's own name without it, and creates that profile if the device has none of that name.
- It imports keys with their modifiers, mouse buttons, and disabled buttons, in both the Standard and the Hypershift layer, and which buttons are Hypershift. For the Tartarus it also imports the thumbstick's mode, orientation, and whether it is the left or the right stick. A button the Synapse profile leaves at its default keeps whatever the Omapse profile already has.
- It does not import DPI stages, macros, controller outputs, or actuation points. Each assignment it skips is listed.
- Synapse names keys as on a US layout and Omapse as on yours, so a key can be listed under another name after the import. It is the same physical key.

## Running in the Background

The remapping is done by a daemon, `omapse daemon`, and not by the window. The window edits the profiles and shows what the daemon reports, so closing it changes nothing about the remapping.

- **Start** in the window launches the daemon if it is not running, and the daemon keeps running after the window is closed. **Stop** pauses the remapping and puts the devices back into their normal mode; the daemon itself stays, so the window still shows which devices are connected.
- To have the remapper from login, without opening the window, add this line to `~/.config/hypr/autostart.lua`:

  ```lua
  o.launch_on_start("omapse daemon")
  ```

- The daemon reads `~/.config/omapse/config.json` again whenever the file changes, so what you change in the window, or by hand, applies at once.
- Only one daemon runs at a time. `pkill -f "omapse daemon"` ends it, and it puts the devices back into their normal mode before it exits. `bin/install` restarts it with the new version.
- While the daemon runs, it is the only program that talks to the devices: `omapse devices` and `omapse status` ask the daemon. Without it, the window cannot show which devices are connected, and says so.

## Permissions for Live Remapping

Omapse reads `/dev/input/event*`, talks to the devices over `/dev/hidraw*`, and writes `/dev/uinput` as your own user. It needs no driver of its own and no service from another project: the kernel's standard HID drivers handle the devices. `bin/install` installs a udev rule, which lets the logged-in user use the supported Razer devices (and nothing else) and create the virtual output devices. The supported devices include a keyboard, so with the rule installed any program running as you can read what is typed on it. To install the rule by hand:

```bash
sudo install -m 0644 share/70-omapse.rules /etc/udev/rules.d/70-omapse.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```

`omapse status` lists anything that is still missing.

## How Remapping Works

While the remapper runs, Omapse puts each device into its driver mode. In that mode the device ignores the button assignments in its onboard memory and always sends the same input for the same button, so what a button does depends only on the Omapse profile in use, not on what Synapse or another computer stored on the device.

- Buttons the device has no standard key for (the Naga's extra top and edge buttons and its wheel tilt, the Tartarus's thumb buttons and stick click, the Viper's bottom button) arrive as vendor reports over hidraw. They do nothing until a profile gives them a key.
- The Tartarus thumbstick arrives as a gamepad stick. In the 4-Way and 8-Way modes Omapse takes it over and sends a key for each direction. A diagonal sends the keys of the two directions beside it, so a stick bound to `W` `A` `S` `D` moves diagonally. In 4-Way mode, set **Diagonal width** to 15°, 30°, or 45° (the default) per profile. A narrower width makes it easier to move straight. For example, 15° allows 7.5° on either side of each diagonal. This setting is specific to Omapse. In 8-Way mode each diagonal always spans 45° and can have its own binding. In the Analog mode it leaves the stick to the device's own gamepad. The stick's orientation and whether it is the left or the right stick are written to the device's active settings when the remapper starts and when the profile changes.
- The Naga reports which side plate is attached, and tells Omapse when it is swapped. The window marks the attached plate, and the remapper uses that plate's bindings. The plate picker only chooses which plate's layout you are editing, so the 2-, 6-, and 12-button plates can each be set up whichever one is on the mouse.
- A mouse in driver mode no longer switches DPI by itself, so Omapse does it. Each profile holds its own DPI stages and which one is active; Omapse writes them to the mouse's active settings when the remapper starts, when the profile changes, and when a button bound to a DPI action is pressed. As in normal mode, the Viper's bottom button steps to the next stage and the Naga's two buttons beside the left button step up and down. A profile with no stages yet takes the ones the mouse had the first time it is used.
- Hypershift is done by Omapse, not by the device: in driver mode the Hypershift layer saved on the device is not used. While a button bound to Hypershift is held, each input uses its binding in the profile's Hypershift layer; an input without one there does what it does in the Standard layer. The layer is chosen when an input is pressed, so releasing Hypershift first does not leave a key held. Hypershift can be bound to any input that reports being held, which excludes wheel steps, thumbstick directions, and the Viper's bottom button (its press and release arrive together). Holding Hypershift on one device does not affect another.
- The BlackWidow sends its `Fn` key and round buttons as vendor reports and its roller as a mouse wheel, and in driver mode it no longer acts on them itself. Omapse gives them the keys the keyboard sends in its normal mode: Play/Pause and Mute for the round buttons, volume for the roller, and, while `Fn` is held, Print Screen on `P`, Sleep on `Del`, Home on `PgUp`, End on `PgDn`, and Num Lock on `Ins`. The round buttons and the roller can be rebound like any key. `Fn` is the keyboard's Hypershift button, and those combinations are what its keys send in the Hypershift layer until you bind them to something else there; they stop when `Fn` itself is bound to a key or disabled. The layout shown is the keyboard's original one: if you have moved keycaps around, the diagram still shows each switch where it is.
- What a keyboard sends comes out of a virtual device named `Omapse Virtual Keyboard`, and what every other device sends out of one named `Omapse Virtual Input`. Hyprland can therefore treat the two differently: options you apply to keyboards, such as swapped modifier keys, can cover the first and leave out the second, so a `Ctrl` bound to a keypad or mouse button stays `Ctrl`.
- Omapse takes a device over only once none of its keys or buttons is held. A key that is down when the remapper starts, such as the `Space` that started it, would otherwise never be seen to come up again, and would go on repeating.
- When the remapper stops, the device returns to its normal mode, and the stick settings and DPI stages to what they were. These active settings are the only things Omapse writes to a device; the profiles saved in its onboard memory are not touched. If the daemon is killed before it can do that, the device stays in driver mode until it is powered off and on, or until the remapper runs again, and a mouse keeps the DPI stages Omapse last wrote.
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

A Mouse Dock Pro shows up under its own USB id whatever mouse it carries, so Omapse asks the dock which mouse is paired with it and remaps the dock's input as that mouse.

## Build & Test

```bash
./bin/build
./bin/test -V
```

Config is saved atomically to `~/.config/omapse/config.json`.
