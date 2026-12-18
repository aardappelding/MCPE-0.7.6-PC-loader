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
- [x] Keyboard input path (see "Desktop input" below)
- [x] Text entry (see "Desktop input")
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

### Desktop input (non-touch mode)
- `Minecraft::_reloadInput` (0xe9eb0) deletes `mc+0xc3c` and builds either
  `TouchInputHolder` (0x1dc) or, non-touch, `CustomInputHolder` (0x1c bytes:
  vptr, 3 zero words, move `+0x10`, turn `+0x14`, build `+0x18`) with an
  Xperia Play gamepad setup. Then `MouseHandler::setTurnInput(mc+0xc08, turn)`
  and `player+0xcd4 = move`. The loader replaces it (jmp patch) to use
  `KeyboardInput(Options*)` (0x20 bytes) instead.
- Options key bindings (`KeyMapping {std::string name; int key}`, int at):
  up +0x20 (19), left +0x28 (21), down +0x30 (20), right +0x38 (22),
  jump +0x40 (23), sneak +0x68 (10), destroy +0x78 (102), use +0x80 (103).
  Values are Android keycodes. Options at `mc+0x3c`; sensitivity float at
  options+0x08, invert-mouse bool at +0x0c.
- `Keyboard::_inputs` = `std::vector<KeyboardAction{int state; uchar key}>`,
  `Keyboard::_states[256]` int. `Minecraft::tickInput` (0xeb870) feeds each
  key to `LocalPlayer::setKey` and `Gui::handleKeyPressed` (99 = slot-1,
  4 = slot+1, 100 = inventory screen 6); destroy/use key down →
  `handleBuildAction(10 / 0x11)`; held destroy key → `handleMouseDown`.
  Mouse wheel = `Mouse::feed(3, 0, x, y, 0, dy)`, read in tickInput.
- Mouse-look: `GameRenderer::render` (0x16ab50) polls `MouseHandler`, adds
  to `+0x9c/+0xa0`; `GameRenderer::tick` turns that into a per-tick speed
  `+0xa4/+0xa8 = sign*|d|^1.2*k` (touch tuning, ~0.9°/px, one tick lag).
  The loader returns 0 from its ITurnInput and calls `Entity::turn`
  (vtable +0x2c; yaw `+0x40`, pitch `+0x44`, x0.15 inside) per frame with
  the Java formula instead.
- Text: `MainActivity.nativeTypeCharacter` pushes `KeyboardTextInput
  {std::string text; bool replaceLast}` (8 bytes) into `Keyboard::_inputText`;
  `Screen::keyboardTextEvent` → `keyboardNewChar(text, replaceLast)`.
  `TextBox::keyPressed`: 8 = backspace, 13 = enter. Screens read keys and
  text once per tick (50 ms), so don't close a screen right after a key.
  Clicking a TextBox opens a full-screen edit screen (Done / Enter).
- `ScreenChooser::createScreen` ids: 1 StartMenu, 2 JoinGame, 3/4 Pause,
  5 SelectWorld, 6 inventory, 7 ChatScreen. Id 6 is the touch inventory
  (Craft/Armor tabs, 0x1bc bytes) only in touch mode; non-touch gets the
  Xperia `IngameBlockSelectionScreen` without crafting, so the loader
  builds `Touch::IngameBlockSelectionScreen` and calls `Minecraft::setScreen`.
- Flying: `player+0xc0d` flying, `+0xc0e` may fly; double jump toggles.
  `LocalPlayer::aiStep` adds/subtracts yd for IMoveInput `+0xf` / `+0x10`
  (fly up/down), set only by TouchscreenInput; the loader wraps
  `KeyboardInput::tick` (own vtable copy) to set them from jump/sneak.
  KeyboardInput key 6 (craft, code 109) calls `player->startCrafting` (vt +0x228).
- Options screen: `OptionsScreen::generateOptionScreens` (0x134b20) builds 4
  `OptionsPane`s (0x4c bytes, pushed to `screen+0x6c`); groups come from
  `OptionsPane::createOptionsGroup(std::string)`, items via group vtable +0x48
  `(Options::Option*, Minecraft*)`. The loader replaces it. Option bools:
  invert 0xc, view bobbing 0x14, anaglyph 0x15, limit framerate 0x16 (never
  read by the game; the loader maps it to vsync), graphics 0x17, AO 0x18,
  lefty 0x1a, vibrate 0x1b, hide gui 0xec, third person 0xed, server visible
  0x104, joypad 0x105, use touchscreen 0x106, fancy skies 0x107, animate
  0x108. View bobbing and limit framerate are not written to options.txt.
  GUI scale is chosen from the width in `Minecraft::setSize`; pixels per mm
  only sizes the touch controls. `options.limitFramerate` has no en_US label.
- Option widgets: `Options::Option` is 12 bytes {int type (0 toggle,
  1 progress slider, 2 text box, 3 step slider); std::string captionId; ?}.
  `OptionsGroup::addOptionItem` picks the widget from the type; widgets read
  and write through Options getBooleanValue / getProgressValue (+ min/max) /
  getIntValue + getValues (step list) / set(float|int) / toggle, all of which
  compare the Option pointer with the game's own list. The label is
  `Options::getDescription(opt, I18n::get(captionId))`. All but getValues
  start with a pc-thunk call (ebx or ecx); getValues and getDescription return
  by hidden pointer and pop it (`ret $4`). The loader's own Option objects are
  copies of game ones of the same type, answered by wrapping those functions.
- FOV: `GameRenderer::getFov(float, bool)` (0x1671e0) returns degrees (70 base).
- GUI scale: `Minecraft::setSize` (0xe85b0) writes `Gui::GuiScale` and
  `Gui::InvGuiScale` from the width (<400, <800, <1000, else by pixel density),
  then `createConfig(mc)` (Config is 0x30 bytes, returned by hidden pointer) ->
  `Gui::onConfigChanged`, `Screen::setSize(w*inv, h*inv)` + screen vt +0x10,
  input holder vt +0x08. Changing the size rebuilds the open screen.
- Keys: closing a screen releases the keys, so movement keys still held are
  pressed again ~120 ms later.
- Scrolling: `ScrollingPane` (options, inventory, crafting, chest, furnace,
  armor) offset `+0xe4/+0xe8` (<= 0), limits `+0x12c/+0x130` are written only
  by `beginTracking` as view (`+0x16c/+0x170`) minus content (`+0x1e8/+0x1ec`,
  set by `adjustContentSize`); `snapContentOffsetToBounds` clamps with them.
  All option tabs tick, only the visible one renders (`ScrollingPane::render`
  0x10b930, prologue has a `call __x86.get_pc_thunk.bx`). World and LAN lists
  are `RolledSelectionList`s: pos `+0x30`, item size `+0x14`.
- Network: platform slot 18 `isNetworkEnabled` gates RakNet. Sockets go straight
  to glibc (same constants on x86). Join by address is PlayScreen Edit (+0xb8)
  > External (+0x70) > `AddExternalServerScreen`; servers saved by
  `ExternalServerFile`.
- Picking in non-touch mode uses the screen centre; `Gui::renderDebugInfo`
  (0x112f50) exists but is never called.
- Drop: `FillingContainer::dropSlot(slot, onlyClear, randomly)`;
  `LocalPlayer::drop(const ItemInstance*, bool)`; `ItemInstance` count +0,
  aux +4. `Inventory` at `player+0xc30`, selected slot `inv+0x24`.
- Other fields: Level `mc+0xc34`, player `mc+0xc38`, screen `mc+0xc48`,
  mouse grabbed `mc+0xc50`, hit result `mc+0xc64` (type 0 tile/1 entity/2
  none, x/y/z/face after it), font `mc+0x188`, Gui `mc+0x18c` (numSlots
  `+0xa3c`), biome name `Biome+0x28`, tile description id `Tile+0x58`.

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
