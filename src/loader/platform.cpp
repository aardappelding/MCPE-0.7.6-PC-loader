// AppPlatform_linux: replacement implementations for AppPlatform virtuals.
//
// Calling convention (i386, GCC, Itanium ABI): a virtual call is a cdecl
// call with `this` as the first stack argument. Functions returning a class
// by value get a hidden result pointer *before* `this` and pop it on return
// (ret $4). Free functions returning a struct by value compile to exactly
// that, so each slot below is a plain function with `self` as parameter 1.
#include "platform.h"

#include "png.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <vector>

namespace {

// Slot numbers in `vtable for AppPlatform` (see docs/vtables.md).
enum Slot {
    kLoadTexture = 3,
    kPlaySound = 4,
    kReadAssetFile = 13,
    kGetScreenWidth = 15,
    kGetScreenHeight = 16,
    kGetPixelsPerMillimeter = 17,
    kIsNetworkEnabled = 18,
    kFinish = 23,
    kSupportsTouchscreen = 24,
    kShowKeyboard = 28,
    kHideKeyboard = 29,
};

bool read_file(const std::string &path, std::vector<unsigned char> &out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

TextureData p_loadTexture(LinuxPlatform *self, const GameString *name, bool /*mipmap?*/)
{
    TextureData t{0, 0, nullptr, 0, false, 0, -1};
    std::string path = self->assets_dir + "/" + name->p;
    std::vector<unsigned char> file, rgba;
    std::string err;
    if (!read_file(path, file)) {
        fprintf(stderr, "[platform] loadTexture: missing %s\n", name->p);
        return t;
    }
    if (!png_decode(file, t.width, t.height, rgba, &err)) {
        fprintf(stderr, "[platform] loadTexture: %s: %s\n", name->p, err.c_str());
        t.width = t.height = 0;
        return t;
    }
    // operator new[] here is glibc malloc underneath, the same heap the
    // game's operator delete[] frees into.
    t.pixels = new uint32_t[(size_t)t.width * t.height];
    memcpy(t.pixels, rgba.data(), rgba.size());
    return t;
}

BinaryBlob p_readAssetFile(LinuxPlatform *self, const GameString *name)
{
    BinaryBlob b{nullptr, -1};
    std::vector<unsigned char> file;
    if (!read_file(self->assets_dir + "/" + name->p, file)) {
        fprintf(stderr, "[platform] readAssetFile: missing %s\n", name->p);
        return b;
    }
    // Labels for options the game has but never shows (see options_menu.cpp)
    std::string name_s = name->p;
    if (name_s.size() > 5 && name_s.compare(name_s.size() - 5, 5, ".lang") == 0) {
        static const char extra[] = "\noptions.limitFramerate=VSync\n"
                                    "options.group.keys=Key Bindings\n";
        file.insert(file.end(), extra, extra + sizeof extra - 1);
    }
    b.data = new unsigned char[file.size() ? file.size() : 1];
    memcpy(b.data, file.data(), file.size());
    b.size = (int)file.size();
    return b;
}

void p_playSound(LinuxPlatform *, const GameString *, float, float) {}
int p_getScreenWidth(LinuxPlatform *self) { return self->width; }
int p_getScreenHeight(LinuxPlatform *self) { return self->height; }
float p_getPixelsPerMillimeter(LinuxPlatform *self) { return self->pixels_per_mm; }
bool p_isNetworkEnabled(LinuxPlatform *, bool) { return getenv("MCPE_NO_NETWORK") == nullptr; }
void p_finish(LinuxPlatform *self) { self->want_finish = true; }
bool p_supportsTouchscreen(LinuxPlatform *self) { return self->touchscreen; }
void p_showKeyboard(LinuxPlatform *self) { self->keyboardVisible = true; }
void p_hideKeyboard(LinuxPlatform *self) { self->keyboardVisible = false; }

} // namespace

LinuxPlatform *create_platform(const GameLib &game, const std::string &assets_dir)
{
    auto *src = static_cast<uintptr_t *>(game.sym("_ZTV11AppPlatform"));
    if (!src) return nullptr;

    // [offset-to-top][typeinfo][slots...]
    static uintptr_t vtable[2 + off::AppPlatform_vtable_slots];
    memcpy(vtable, src, sizeof vtable);
    uintptr_t *slots = vtable + 2;
    auto set = [&](int slot, auto fn) { slots[slot] = reinterpret_cast<uintptr_t>(fn); };
    set(kLoadTexture, p_loadTexture);
    set(kPlaySound, p_playSound);
    set(kReadAssetFile, p_readAssetFile);
    set(kGetScreenWidth, p_getScreenWidth);
    set(kGetScreenHeight, p_getScreenHeight);
    set(kGetPixelsPerMillimeter, p_getPixelsPerMillimeter);
    set(kIsNetworkEnabled, p_isNetworkEnabled);
    set(kFinish, p_finish);
    set(kSupportsTouchscreen, p_supportsTouchscreen);
    set(kShowKeyboard, p_showKeyboard);
    set(kHideKeyboard, p_hideKeyboard);

    auto *p = new LinuxPlatform();
    p->vptr = slots;
    p->keyboardVisible = false;
    memset(p->base_pad, 0, sizeof p->base_pad);
    p->assets_dir = assets_dir;
    return p;
}
