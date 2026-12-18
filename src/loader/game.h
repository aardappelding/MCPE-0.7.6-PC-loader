#pragma once
// Access to the loaded libminecraftpe.so: symbols, fixed offsets, and the
// small slice of its ABI we touch directly. All offsets are for the 0.7.6
// x86 build (70007060) and were taken from android_main and friends in
// Ghidra (image base 0). See docs/re-notes.md.
#include <cstddef>
#include <cstdint>

namespace off {
// Internal functions (not exported)
constexpr uintptr_t string_assign = 0x314e90; // std::string::assign(const char*, size_t)
constexpr uintptr_t string_ctor = 0x316ae0;   // std::string::string(const char*, const allocator&)

// NinecraftApp object (operator new size in android_main)
constexpr size_t NinecraftApp_size = 0xd20;
constexpr size_t App_inited = 0x04;          // bool, set after init()
constexpr size_t App_ctx_display = 0x08;     // AppContext { EGLDisplay,
constexpr size_t App_ctx_context = 0x0c;     //   EGLContext,
constexpr size_t App_ctx_surface = 0x10;     //   EGLSurface,
constexpr size_t App_ctx_platform = 0x14;    //   AppPlatform*,
constexpr size_t App_ctx_doRender = 0x18;    //   bool doRender }
constexpr size_t Minecraft_externalStoragePath = 0xc90;      // std::string
constexpr size_t Minecraft_externalCacheStoragePath = 0xc94; // std::string

// App vtable byte offsets
constexpr size_t vt_dtor_delete = 0x04;
constexpr size_t vt_update = 0x28;
constexpr size_t vt_setSize = 0x2c;
constexpr size_t vt_wantToQuit = 0x34;
constexpr size_t vt_handleBack = 0x38; // bool handleBack(bool isDown)
constexpr size_t vt_init = 0x3c;

constexpr int AppPlatform_vtable_slots = 36;

// ---- functions we replace (hook.h) ----
constexpr uintptr_t fn_Minecraft_useTouchscreen = 0xe30c0;
constexpr uintptr_t fn_Minecraft_reloadInput = 0xe9eb0;

// ---- Minecraft fields ----
constexpr size_t mc_width = 0x20;              // int, set by setSize
constexpr size_t mc_height = 0x24;
constexpr size_t mc_options = 0x3c;            // Options (embedded)
constexpr size_t mc_hideGui = 0x128;           // bool (GameRenderer skips Gui::render)
constexpr size_t mc_screenChooser = 0x184;     // ScreenChooser (embedded)
constexpr size_t mc_font = 0x188;              // Font*
constexpr size_t mc_gui = 0x18c;               // Gui (embedded)
constexpr size_t mc_mouseHandler = 0xc08;      // MouseHandler (embedded)
constexpr size_t mc_level = 0xc34;             // Level*
constexpr size_t mc_player = 0xc38;            // LocalPlayer*
constexpr size_t mc_inputHolder = 0xc3c;       // IInputHolder*
constexpr size_t mc_screen = 0xc48;            // shared_ptr<Screen>; first word = Screen*
constexpr size_t mc_mouseGrabbed = 0xc50;      // bool
constexpr size_t mc_hitType = 0xc64;           // HitResult: 0 tile, 1 entity, 2 none
constexpr size_t mc_hitX = 0xc68, mc_hitY = 0xc6c, mc_hitZ = 0xc70, mc_hitFace = 0xc74;

// ---- Options: settings ----
constexpr size_t opt_sensitivity = 0x08;       // float 0..1 (Minecraft+0x44)
constexpr size_t opt_invertMouse = 0x0c;       // bool (Minecraft+0x48)
constexpr size_t opt_viewBobbing = 0x14;       // bool
constexpr size_t opt_limitFramerate = 0x16;    // bool, unused by the game: the loader turns on vsync

// ---- Options: key bindings (int key code; KeyMapping is 8 bytes) ----
constexpr size_t opt_keyUp = 0x20, opt_keyLeft = 0x28, opt_keyDown = 0x30, opt_keyRight = 0x38;
constexpr size_t opt_keyJump = 0x40, opt_keyInventory = 0x48, opt_keyDrop = 0x50, opt_keyChat = 0x58;
constexpr size_t opt_keyFog = 0x60, opt_keySneak = 0x68, opt_keyCraft = 0x70;
constexpr size_t opt_keyDestroy = 0x78, opt_keyUse = 0x80;

// ---- other objects ----
constexpr size_t gui_numSlots = 0xa3c;         // hotbar slots incl. the "..." button
constexpr size_t ent_x = 0x04, ent_y = 0x08, ent_z = 0x0c;
constexpr size_t ent_yRot = 0x40, ent_xRot = 0x44, ent_heightOffset = 0x70;
constexpr size_t player_inventory = 0xc30;     // Inventory*
constexpr size_t player_moveInput = 0xcd4;     // IMoveInput*
constexpr size_t player_flying = 0xc0d;        // bool (abilities.flying)
constexpr size_t inv_selected = 0x24;          // int
constexpr size_t biome_name = 0x28;            // std::string
constexpr size_t tile_descriptionId = 0x58;    // std::string
constexpr size_t KeyboardInput_size = 0x20;
constexpr int KeyboardInput_vtable_slots = 7;  // dtor, delete, tick, render, setKey, releaseAllKeys, onConfigChanged
constexpr size_t vt_move_tick = 0x08;          // IMoveInput::tick(Player*)
// IMoveInput fields
constexpr size_t move_xa = 0x04, move_za = 0x08;               // float strafe / forward
constexpr size_t move_jumping = 0x0d, move_sneaking = 0x0e;    // bool
constexpr size_t move_flyUp = 0x0f, move_flyDown = 0x10;       // bool, read by LocalPlayer::aiStep
constexpr size_t kbd_keys = 0x12;                              // bool[7]: up down left right jump sneak craft
constexpr size_t TouchInventoryScreen_size = 0x1bc;            // Touch::IngameBlockSelectionScreen
constexpr int screen_chat = 7;                                 // ScreenId -> ChatScreen
// Screen::keyPressed codes for text editing (TextBox::keyPressed)
constexpr int key_backspace = 8, key_enter = 13;
constexpr size_t CustomInputHolder_size = 0x1c;
constexpr size_t holder_move = 0x10, holder_turn = 0x14, holder_build = 0x18;
constexpr int screen_inventory = 6;            // ScreenId used by Gui::handleKeyPressed(100)

// vtable byte offsets
constexpr size_t vt_delete = 0x04;             // deleting destructor
constexpr size_t vt_move_releaseAllKeys = 0x14;
constexpr size_t vt_entity_turn = 0x2c;        // Entity::turn(float yaw, float pitch), x0.15 inside
} // namespace off

// gnustl copy-on-write std::string: a single pointer to the characters.
struct GameString {
    const char *p;
};

// Returned by AppPlatform::loadTexture (28 bytes).
struct TextureData {
    int width;
    int height;
    uint32_t *pixels; // RGBA bytes, allocated with new[]; the game frees it
    int unk0c;        // 0
    bool unk10;       // false
    int unk14;        // 0
    int unk18;        // -1
};
static_assert(sizeof(TextureData) == 28, "TextureData layout");

// Returned by AppPlatform::readAssetFile (8 bytes). size = -1 on failure.
struct BinaryBlob {
    unsigned char *data; // allocated with new[]
    int size;
};

struct GameLib {
    void *handle = nullptr;
    uintptr_t base = 0;

    void *sym(const char *name) const;
    template <class T> T fn(uintptr_t offset) const { return reinterpret_cast<T>(base + offset); }

    // Call a virtual function by vtable byte offset.
    template <class R, class... A> static R vcall(void *obj, size_t vt_off, A... args)
    {
        auto vt = *reinterpret_cast<uintptr_t **>(obj);
        return reinterpret_cast<R (*)(void *, A...)>(vt[vt_off / sizeof(uintptr_t)])(obj, args...);
    }

    void assign_string(void *str_field, const char *s) const;
};
