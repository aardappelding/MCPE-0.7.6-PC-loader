# Reverse-engineering notes: libminecraftpe.so 0.7.6 x86

Addresses are file offsets / Ghidra addresses with image base 0
(Ghidra may rebase to 0x10000; subtract the base).

## Ghidra setup

- Project: `ghidra/mcpe076.gpr` (not in git).
- Language: `x86:LE:32:default`, compiler `gcc`.
- Symbols come from the dynamic symbol table (demangled by Ghidra).

## To find out

- [ ] `android_main` (0x0d81d0): size passed to `operator new` for `NinecraftApp`
- [ ] Offset of the `AppPlatform*` field in `App`
- [ ] Order of calls: init / setSize / update / draw
- [ ] `AppPlatform_android::loadTexture`: return type (`TextureData`?) layout
- [ ] `AppPlatform_android::readAssetFile`: return type
- [ ] Verify bionic `_SC_*` numbers used by `sysconf` callers
- [ ] Where touch/mouse input enters (`Mouse::feed`, `Multitouch`)

## Findings

- `AppPlatform` has 36 virtual slots (0x00–0x8c); `AppPlatform_android` adds
  6 more (initWithActivity, showKeyboard(bool), webRequest...). Full list in
  [vtables.md](vtables.md). `AppPlatform_linux` must implement slots 0–35 in order.
- `App` vtable: 16 slots + 1 pure virtual (slot 16). `NinecraftApp` slots:
  init = 15 (+0x3c), update = 10 (+0x28), setSize = 11 (+0x2c, `Minecraft::setSize`),
  onGraphicsReset = 16, teardown = 17.
- `NinecraftApp` derives from `Minecraft` (inherits audioEngineOn/Off,
  useTouchscreen, setSize, selectLevel, setLevel).
- `.init_array` has 201 real constructors bracketed by -1 / 0 sentinels (patched by loader).
