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
