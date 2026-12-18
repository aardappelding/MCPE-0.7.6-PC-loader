# MCPE 0.7.6 PC port

Runs the Android x86 build of Minecraft Pocket Edition 0.7.6 alpha on Linux
by loading its `libminecraftpe.so` with a custom loader and shim libraries.
See [PLAN.md](PLAN.md) for the full plan and findings, and
[docs/re-notes.md](docs/re-notes.md) for reverse-engineering notes.

No Mojang code or assets are in this repository. You need your own APK
(`70007060`, x86).

## Setup (Debian)

```sh
sudo apt install openjdk-25-jdk gcc-multilib g++-multilib ninja-build cmake \
                 libsdl2-dev:i386 libgl-dev:i386 zlib1g-dev:i386
tools/extract-apk.sh mcpe-0.7.6-x86.apk mcpe076
```

## Build and run

```sh
cmake --preset debug
cmake --build --preset debug
./build/mcpe-loader mcpe076
```

Controls (PC style; the mouse is captured while playing; the keys for
moving, jump, sneak, inventory, drop and chat can be changed in Options >
Controls > Key Bindings):

| Input | Action |
|---|---|
| W A S D | move |
| Space / Shift | jump / sneak; in creative double-tap Space to fly, hold Space / Shift to rise / sink |
| Mouse | look |
| Left click (hold) | break / attack |
| Right click (hold) | place / use |
| Wheel, 1–9 | select hotbar slot |
| E | inventory with Craft and Armor tabs (E or Esc closes) |
| T or / | chat (Enter sends and closes) |
| Q / Ctrl+Q | drop one / the whole stack |
| Esc | pause menu, back in menus |
| F1 / F2 / F3 | hide HUD / screenshot to `userdata/screenshots/` / debug info |
| F11 | fullscreen on/off |

In menus the mouse clicks like a touch, dragging scrolls, and the wheel scrolls
lists (worlds, options, inventory, crafting, chests). Clicking a text field (world name,
seed) opens the game's edit screen; type, then Enter or Done. `MCPE_TOUCH=1` switches back to the
original touch controls (on-screen D-pad, mouse = finger).
Worlds and options are saved in `userdata/` (override with `MCPE_DATA`).

Options menu: the touch-only settings (lefty, touch, split controls, D-pad
size, vibration) and the Realms login are hidden. Added:

- Controls: Toggle Sneak (press Shift once to sneak, again to stop; flying
  still sinks while Shift is held), Raw Mouse Input (no desktop mouse
  acceleration; on by default), Key Bindings (click a key's switch, then
  press the new key; Esc cancels; a key already in use swaps over).
- Graphics: FOV (30–110, normal 70), GUI Scale (Auto or 1–4, applied when
  Options closes), View Bobbing, VSync, Max FPS (30–240 or Unlimited).

These are kept in `games/com.mojang/minecraftpe/options_pc.txt` (the game
saves only its own options). There is no sprint in 0.7.6.

LAN multiplayer: in a world, other players on the network (other copies of
this port, or Android/iOS 0.7.6) see it in their Play list, "World on wifi"
(Options > Game > Local server multiplayer must be on). To join by address:
Play > Edit (top right) > External, enter the address and port 19132, Add
Server, then click it in the list. `MCPE_NO_NETWORK=1` turns networking off.

Debug options (environment variables):

| Variable | Effect |
|---|---|
| `MCPE_SCREENSHOT=N:file.png` | save frame N as PNG |
| `MCPE_EXIT_AFTER=N` | quit after N frames |
| `MCPE_CLICK=N:x:y[,N:x:y...]` | inject left clicks (window coords) |
| `MCPE_SCRIPT=N:action[:args];...` | scripted input: `kd`/`ku`/`key` KEY, `ld`/`lu`/`rd`/`ru`, `click:X:Y`, `look:DX:DY`, `wheel:N`, `md`/`mu`/`mv:X:Y` (mouse down/up/move), `text:STRING`, `shot:FILE` (see `main.cpp`) |
| `MCPE_TOUCH=1` | touch UI and controls instead of keyboard/mouse |
| `MCPE_DEBUG_SCROLL=1` | print what the mouse wheel scrolls in menus |

`./build/mcpe-loader --dump-vtables mcpe076` prints the platform/app vtables.

Ghidra: `tools/ghidra/import.sh` builds the project (`ghidra/mcpe076`),
`tools/ghidra/decompile.sh out.c android_main 0xd4ba0 refs:_wasPressed`
decompiles without opening the GUI.

## Layout

| Path | What |
|---|---|
| `src/loader/` | 32-bit loader executable |
| `src/shims/libc/` | bionic → glibc compatibility (`libc.so`) |
| `src/shims/lib*/` | other Android libraries the game links |
| `src/shims/passthrough/` | empty shims that pull in system libm/libz |
| `cmake/` | i686 toolchain file |
| `tools/` | helper scripts |
| `docs/` | RE notes |

Ghidra project lives in `ghidra/` (ignored by git). Launch Ghidra with `ghidra`.
