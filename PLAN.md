# MCPE 0.7.6 alpha → PC port: plan

Goal: run the original Android x86 build of Minecraft Pocket Edition 0.7.6
(`70007060`, x86) natively on Linux PC by loading its `libminecraftpe.so`
with our own loader and shim libraries, then (optionally) move toward a
native rebuild informed by Ghidra.

Legal: Mojang's code and assets are never committed or distributed. Users
supply their own APK; we ship only our loader/shim code.

## What we know about `libminecraftpe.so` (x86)

- ELF 32-bit i386, `stripped` (no `.symtab`), but **8,999 demangled C++ names
  in the dynamic symbol table**. Class and method names are all there.
- Entry: `ANativeActivity_onCreate` → `android_main` (0x0d81d0). No Java
  needed for the game itself. JNI exports exist only for login/web/text input.
- App classes: `App` (vtable 0x3fdd80), `NinecraftApp` (vtable 0x3fdc20):
  `init()` 0x0e07d0, `update()` 0x0e0bf0, `App::setSize(int,int)`,
  `initGLStates()`, `onGraphicsReset()`, `teardown()`.
- Platform layer: `AppPlatform` (vtable 0x3fd880), virtual: `loadTexture`,
  `readAssetFile`, `playSound`, `getScreenWidth/Height`, keyboard, dialogs,
  login, stats... Android implementations: `AppPlatform_android`
  (vtable 0x3fd920), `AppPlatform_android23` (0x3fd9e0).
  → We write `AppPlatform_linux` with a matching vtable.
- Input: `Mouse::feed(char,char,short,short[,short,short])` exported.
- C++ runtime (STL, unwinder) is **statically linked**; no C++ imports.
- 283 imports total:
  - **libandroid**: `AAsset*`, `AConfiguration*`, `AInputQueue/ALooper/AMotionEvent/AKeyEvent`
    (only used by `android_main`, which we bypass), `ANativeWindow_setBuffersGeometry`.
  - **liblog**: `__android_log_print`.
  - **EGL** (~15 calls): replaced by SDL2 window/context, so stubs.
  - **GLES 1.x** (~60 calls): almost all in desktop GL compat profile. Needs
    shims: `glOrthof`, `glDepthRangef`, `glFogx`.
  - **OpenSL ES**: `slCreateEngine`, `SL_IID_*`. Stubbed first (silence), later SDL audio.
  - **zlib**, **libm**: pass through to system.
  - **libc (bionic)**: mostly glibc-compatible, except below.

## Bionic vs glibc problems (i386)

| Bionic thing | Problem | Fix |
|---|---|---|
| `__sF` | stdin/out/err array, bionic `FILE` size (84 B) | define array; wrap stdio fns to map `&__sF[n]` → glibc streams |
| `_ctype_`, `_tolower_tab_` | BSD ctype tables (pointers) | build tables at load time |
| `__errno` | name | → `__errno_location` |
| `bsd_signal` | name | → `signal` |
| `__stack_chk_guard` | not exported by glibc i386 | define it |
| `pthread_mutex_t`, `pthread_cond_t` | 4 B in bionic vs 24/48 B glibc | store pointer to heap glibc object in the 4 B (lazy init, handles static initializers) |
| `pthread_attr_t` | 24 B vs 36 B | same pointer trick |
| `struct stat` (`fstat`) | bionic = kernel stat64 | → `fstat64` |
| `struct dirent` (`readdir`) | bionic = 64-bit layout | → `readdir64` |
| `sysconf` | different `_SC_*` numbers | translate the common ones |
| `mbstate_t` | 4 B vs 8 B | wrap `mbrtowc`/`wcrtomb` with local state |
| `ftime` | compat-only in new glibc | implement |
| `.init_array`/`.fini_array` sentinels | old NDK brackets arrays with `-1`…`0`; bionic skips them, glibc calls `0xffffffff` | loader writes a patched copy (`build/patched/`) with DT_INIT_ARRAY/FINI_ARRAY trimmed (`src/loader/elf_patch.cpp`) |

## Architecture

```
mcpe-loader (32-bit, SDL2 + GL)
  ├─ dlopen shims by absolute path (sonames: libc.so, libm.so, libdl.so,
  │   libstdc++.so, liblog.so, libandroid.so, libEGL.so, libGLESv1_CM.so,
  │   libOpenSLES.so, libz.so)
  ├─ patch copy of .so (init/fini sentinels) → build/patched/
  ├─ dlopen patched libminecraftpe.so  RTLD_NOW | RTLD_DEEPBIND
  │   (DEEPBIND so shim symbols beat glibc's for the game's lookups)
  ├─ LinuxPlatform: copy of the game's AppPlatform vtable, slots replaced
  │   (loadTexture via built-in PNG decoder, readAssetFile, screen size, ...)
  ├─ new NinecraftApp (0xd20) → AppContext at +8 → init() → setSize()
  ├─ hooks (jmp patch): Minecraft::useTouchscreen → false,
  │   Minecraft::_reloadInput → CustomInputHolder{KeyboardInput, mouse-look}
  ├─ loop: SDL events → GameInput → update() (draws, calls eglSwapBuffers
  │   → shim → Overlay (crosshair, F3) → SDL_GL_SwapWindow) → mcpe_sl_pump()
  └─ SDL audio callback → mcpe_sl_mix() in the OpenSL shim
```

Tools: `tools/ghidra/import.sh` (re)creates the Ghidra project with the PIC
thunk fix; `tools/ghidra/decompile.sh out.c <name|0xaddr|refs:sym>...`
decompiles headlessly.

Shims call real glibc via `dlsym(dlopen("libc.so.6", RTLD_NOLOAD), ...)`,
never by name, to avoid binding to themselves.

## Steps / milestones

1. **Ghidra**: import the `.so` (x86:LE:32), auto-analyse. Study:
   - `android_main`: `operator new` size for `NinecraftApp`, offset of the
     platform pointer in `App`, call order.
   - `vtable for AppPlatform_android` @ 0x3fd920: exact virtual order.
   - `AppPlatform_android::loadTexture` / `readAssetFile`: return formats.
   Notes go in `docs/re-notes.md`.
2. **Toolchain**: 32-bit multilib + i386 SDL2/GL/zlib dev packages.
3. **Shims**: compile, `dlopen(RTLD_NOW)` succeeds (every import resolved).
4. **Loader**: dumps `AppPlatform` vtables (milestone 0), then SDL window,
   `AppPlatform_linux`, construct and drive `NinecraftApp`.
5. Milestones:
   - [x] library loads with all symbols resolved, static constructors run (2026-12-18)
   - [x] logs appear
   - [x] title screen renders (2026-12-18)
   - [x] world generates, renders and saves (2026-12-18)
   - [x] input: PC controls (2026-12-18): `useTouchscreen()` hooked to false,
         `_reloadInput` replaced (game KeyboardInput + our mouse-look), keys
         fed into `Keyboard::_inputs` with the codes from Options; WASD, jump,
         sneak, break, place, wheel/1-9, E, Q, Esc; F3 overlay + crosshair.
         MCPE_TOUCH=1 keeps touch emulation. Typing (SDL text →
         `Keyboard::_inputText`), chat (T, /), touch inventory with crafting
         on E, fly up/down. Quit to title saves the world.
   - [x] menus (2026-12-18): touch-only options hidden, View Bobbing and
         Limit Framerate (vsync) added, mouse wheel scrolls lists, F11 fullscreen.
   - [x] PC options (2026-12-19): FOV, GUI scale, max FPS, toggle sneak,
         raw mouse, key bindings (settings.cpp, tweaks.cpp, options_menu.cpp).
   - [x] LAN multiplayer (2026-12-18): `isNetworkEnabled` true; host, LAN
         discovery and join (list and External 127.0.0.1) work between two copies.
   - [~] sound: OpenSL shim mixer + SDL audio; UI click verified not to crash,
         in-game sounds untested by ear
6. Later: replace pieces with native rebuilt code (Approach B), Windows.

## References

- MCPI-Reborn: same idea for Minecraft Pi Edition (0.6.1-based).
- MrARM's mcpelauncher: Android lib loading on Linux for later Bedrock.
- ReMinecraftPE: native source rebuild of PE 0.1.x.
