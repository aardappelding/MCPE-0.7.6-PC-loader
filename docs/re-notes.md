# Reverse-engineering notes: libminecraftpe.so 0.7.6 x86

Addresses are file offsets / Ghidra addresses with image base 0
(Ghidra may rebase to 0x10000; subtract the base).

## Ghidra setup

- Project: `ghidra/mcpe076.gpr` (not in git).
- Language: `x86:LE:32:default`, compiler `gcc`.
- Symbols come from the dynamic symbol table (demangled by Ghidra).

## To find out

- [x] `android_main` (0x0d81d0): `NinecraftApp` size, AppContext, call order
- [x] `TextureData`, `readAssetFile` result layouts
- [x] Where touch/mouse input enters (Android input handler 0xd90d0)
- [ ] Verify bionic `_SC_*` numbers used by `sysconf` callers
- [ ] Keyboard input path (KeyboardAction vector, `getKeyFromKeyCode`)
- [ ] `showDialog` / `createUserInput` (are they needed anywhere?)

## Ghidra gotcha

The stripped library's PIC thunk (`mov ebx,[esp]; ret` at 0xd3eb9, reached
via a nop sled from 0xd3eb1) makes Ghidra's "Non-Returning Functions -
Discovered" analyzer mark it no-return, which truncates every function.
`tools/ghidra/FixPcThunks.java` (pre-script in `import.sh`) names the thunks
and disables that analyzer. Ghidra still doesn't resolve EBX-relative globals;
to find users of a global, look up its GOT slot (`.got` word equal to the
symbol address) and grep the objdump output for `-0xNNNN(%ebx)`.
GOT base (EBX) = `.got.plt` = 0x44eb94.

## Findings

### Startup (android_main 0x0d81d0)
- `NinecraftApp` = `operator new(0xd20)` + `NinecraftApp::NinecraftApp()`.
- `+0xc90`, `+0xc94`: `std::string` external storage / cache path, set with
  internal `std::string::assign(const char*, size_t)` at 0x314e90. The game
  creates `games/com.mojang/{minecraftpe,minecraftWorlds}` under it.
- AppContext at `+0x08`: display, context, surface, `AppPlatform*` (+0x14),
  `bool doRender` (+0x18). Then vtable `init()` (+0x3c), `_inited` (+0x04) = 1,
  `setSize(w,h)` (+0x2c). Per frame: `update()` (+0x28), which runs
  `Minecraft::update` and calls `eglSwapBuffers` itself when doRender.
  `wantToQuit()` (+0x34). `handleBack(bool isDown)` (+0x38).
- Strings are gnustl copy-on-write `std::string` (one pointer; empty rep).
  No std::string functions are exported.

### AppPlatform
- Base layout: vptr, `bool keyboardVisible` at +4.
- `loadTexture(name, bool)` returns `TextureData` (28 B) by hidden pointer:
  `{int w, h; uint32* pixels (new[], RGBA byte order); 0; false; 0; -1}`.
  Android converts Java ARGB ints by swapping R and B.
- `readAssetFile(name)` returns `{char* data (new[]); int size}`, size -1 = fail.
- Functions returning a class take the hidden result pointer before `this`
  and pop it (`ret $4`).
- Texture names are relative to `assets/` (e.g. `terrain.png`, `gui/gui.png`).

### Sound (SoundSystemSL)
- `init` (0xda4e0) ignores errors: needs working engine + output mix.
- `playAt` (0xd9f60): CreateAudioPlayer with Android simple buffer queue
  (locator 0x800007BD) + PCM format from `SoundDesc` {data, size, channels,
  bytesPerSample, rate}; volume via GetMaxVolumeLevel/SetVolumeLevel (mB);
  one Enqueue; SetPlayState(PLAYING). Max 4 concurrent. The buffer-queue
  callback queues the player in `toRemove`; `removeStoppedSounds` destroys it.

### Input (Android handler 0xd90d0)
- Non-touch: `Mouse::feed(1,1,x,y)` down, `(1,0,x,y)` up, `(0,0,x,y)` move.
- Touch (inlined `Multitouch::feed`): `Mouse::feed` + push
  `MouseAction(btn,state,x,y,id)` into `Multitouch::_inputs`
  (`std::vector<MouseAction>`, 12-byte elements) + `_pointers[id].feed(...)`
  (`MouseDevice`, 0x24 bytes, 12 of them) + set `_wasPressed[id]` /
  `_wasPressedThisUpdate[id]` (down) or `_wasReleased*` (up).
- `Minecraft::useTouchscreen()` (0xe30c0) = `this[0x142] || !this[0xcec]`; the
  touch UI is what shows by default.

### Vtables

- `AppPlatform` has 36 virtual slots (0x00–0x8c); `AppPlatform_android` adds
  6 more (initWithActivity, showKeyboard(bool), webRequest...). Full list in
  [vtables.md](vtables.md). `AppPlatform_linux` must implement slots 0–35 in order.
- `App` vtable: 16 slots + 1 pure virtual (slot 16). `NinecraftApp` slots:
  init = 15 (+0x3c), update = 10 (+0x28), setSize = 11 (+0x2c, `Minecraft::setSize`),
  onGraphicsReset = 16, teardown = 17.
- `NinecraftApp` derives from `Minecraft` (inherits audioEngineOn/Off,
  useTouchscreen, setSize, selectLevel, setLevel).
- `.init_array` has 201 real constructors bracketed by -1 / 0 sentinels (patched by loader).
