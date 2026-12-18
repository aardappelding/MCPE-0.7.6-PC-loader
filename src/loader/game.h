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
