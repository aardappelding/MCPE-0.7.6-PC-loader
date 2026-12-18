#include "tweaks.h"

#include "hook.h"
#include "settings.h"

namespace tweaks {
namespace {
// GameRenderer::getFov(float partial, bool applyEffects): returns degrees
// (70, changed by water, death and the effect timers). Prologue: lea/mov.
constexpr uintptr_t fn_GameRenderer_getFov = 0x1671e0;
constexpr size_t getFov_prologue = 8;
constexpr float kGameFov = 70.0f;

// Minecraft::setSize(int, int): picks Gui::GuiScale from the width, then
// passes a Config to the Gui, the screen and the input holder.
// Prologue: push ebp/edi/esi/ebx; call pc thunk.
constexpr uintptr_t fn_Minecraft_setSize = 0xe85b0;
constexpr size_t setSize_prologue = 9;
constexpr int setSize_thunk_call = 4;
constexpr size_t mc_gui = 0x18c;            // Gui (embedded)
constexpr size_t mc_ppmm = 0xc54;           // touch sizes derived from the scale
constexpr size_t mc_ppmm_inv = 0xc58;
constexpr size_t mc_gui_ppmm = 0xc5c;
constexpr size_t mc_gui_ppmm_inv = 0xc60;
constexpr size_t vt_screen_setupPositions = 0x10;
constexpr size_t vt_input_onConfigChanged = 0x08;

struct Config { unsigned char bytes[0x30]; }; // plain data, returned via hidden pointer

float (*g_getFov)(void *, float, bool);
void (*g_setSize)(unsigned char *, int, int);
Config (*g_createConfig)(void *);
void (*g_gui_onConfigChanged)(void *, const Config *);
void (*g_screen_setSize)(void *, int, int);
float *g_gui_scale, *g_inv_gui_scale;

float hk_getFov(void *renderer, float partial, bool effects)
{
    float fov = g_getFov(renderer, partial, effects);
    return fov * (float)settings::get().fov / kGameFov;
}

void hk_setSize(unsigned char *mc, int w, int h)
{
    g_setSize(mc, w, h);
    int scale = settings::get().gui_scale;
    if (scale <= 0 || *g_gui_scale == (float)scale) return;
    // Same steps as the end of setSize, with our scale
    *g_gui_scale = (float)scale;
    *g_inv_gui_scale = 1.0f / (float)scale;
    float &ppmm = *reinterpret_cast<float *>(mc + mc_ppmm);
    if (ppmm > 0) {
        float g = ppmm * *g_inv_gui_scale;
        *reinterpret_cast<float *>(mc + mc_gui_ppmm) = g;
        *reinterpret_cast<float *>(mc + mc_ppmm_inv) = 1.0f / ppmm;
        *reinterpret_cast<float *>(mc + mc_gui_ppmm_inv) = 1.0f / g;
    }
    Config cfg = g_createConfig(mc);
    g_gui_onConfigChanged(mc + mc_gui, &cfg);
    if (void *screen = *reinterpret_cast<void **>(mc + off::mc_screen)) {
        g_screen_setSize(screen, (int)(*reinterpret_cast<int *>(mc + off::mc_width) * *g_inv_gui_scale),
                         (int)(*reinterpret_cast<int *>(mc + off::mc_height) * *g_inv_gui_scale));
        GameLib::vcall<void>(screen, vt_screen_setupPositions);
    }
    if (void *holder = *reinterpret_cast<void **>(mc + off::mc_inputHolder))
        GameLib::vcall<void, const Config *>(holder, vt_input_onConfigChanged, &cfg);
}
} // namespace

bool install(const GameLib &game)
{
    g_createConfig = reinterpret_cast<decltype(g_createConfig)>(game.sym("_Z12createConfigP9Minecraft"));
    g_gui_onConfigChanged = reinterpret_cast<decltype(g_gui_onConfigChanged)>(game.sym("_ZN3Gui15onConfigChangedERK6Config"));
    g_screen_setSize = reinterpret_cast<decltype(g_screen_setSize)>(game.sym("_ZN6Screen7setSizeEii"));
    g_gui_scale = static_cast<float *>(game.sym("_ZN3Gui8GuiScaleE"));
    g_inv_gui_scale = static_cast<float *>(game.sym("_ZN3Gui11InvGuiScaleE"));
    if (!g_createConfig || !g_gui_onConfigChanged || !g_screen_setSize || !g_gui_scale || !g_inv_gui_scale) return false;
    g_getFov = reinterpret_cast<decltype(g_getFov)>(hook_trampoline(
        game.base + fn_GameRenderer_getFov, getFov_prologue, reinterpret_cast<void *>(hk_getFov)));
    g_setSize = reinterpret_cast<decltype(g_setSize)>(hook_trampoline(
        game.base + fn_Minecraft_setSize, setSize_prologue, reinterpret_cast<void *>(hk_setSize), setSize_thunk_call));
    return g_getFov && g_setSize;
}
} // namespace tweaks
