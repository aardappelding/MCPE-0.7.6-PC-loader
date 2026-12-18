#include "menu_scroll.h"

#include "hook.h"

#include <SDL.h>

#include <cstdio>
#include <cstdlib>

namespace menu_scroll {
namespace {
// ---- game layout (see docs/re-notes.md) ----
// ScrollingPane::render(int, int, float): only the visible panes draw (all
// option tabs tick). Prologue: push ebp/edi/esi/ebx; call pc_thunk_bx
constexpr uintptr_t fn_ScrollingPane_render = 0x10b930;
constexpr size_t ScrollingPane_render_prologue = 9;
constexpr int ScrollingPane_render_thunk_call = 4;
constexpr size_t sp_scale = 0x2c;                 // float: mouse pixels -> pane units
constexpr size_t sp_x0 = 0x68, sp_x1 = 0x6c, sp_y0 = 0x70, sp_y1 = 0x74; // float bounds
constexpr size_t sp_offsetX = 0xe4, sp_offsetY = 0xe8;  // float, <= 0
constexpr size_t sp_minX = 0x12c, sp_minY = 0x130;      // float, offset limits used by snap
constexpr size_t sp_viewW = 0x16c, sp_viewH = 0x170;    // int, visible size
constexpr size_t sp_contentW = 0x1e8, sp_contentH = 0x1ec; // int, set by adjustContentSize()
constexpr size_t rl_itemSize = 0x14;              // int
constexpr size_t rl_pos = 0x30, rl_pos0 = 0x34, rl_velocity = 0x38, rl_prevPos = 0x58; // float
constexpr size_t rl_vt_cap = 0x0c;                // capX/YPosition()
constexpr size_t rl_vt_tick = 0x10;
constexpr size_t twl_tweening = 0xc8;             // Touch::TouchWorldSelectionList: int
constexpr Uint32 kFresh = 100;                    // ms: widget counts as on screen

template <class T> T &at(void *base, size_t off) { return *reinterpret_cast<T *>(static_cast<char *>(base) + off); }

unsigned char *g_mc;
void (*g_sp_render)(void *, int, int, float);
void (*g_set_offset)(void *, float, float);
void (*g_snap)(void *, bool);
void (*g_adjust_size)(void *);
short (*g_mouse_x)();
short (*g_mouse_y)();

struct Seen { void *obj; void *screen; Uint32 time; };
Seen g_panes[16];
Seen g_list;                     // the last rolled list that ticked
bool g_list_is_touch_worlds;

void *current_screen() { return at<void *>(g_mc, off::mc_screen); }

void remember_pane(void *pane)
{
    Uint32 now = SDL_GetTicks();
    Seen *slot = &g_panes[0];
    for (Seen &s : g_panes) {
        if (s.obj == pane) { slot = &s; break; }
        if (s.time < slot->time) slot = &s; // reuse the oldest
    }
    *slot = {pane, current_screen(), now};
}

bool fresh(const Seen &s)
{
    return s.obj && s.screen == current_screen() && SDL_GetTicks() - s.time < kFresh;
}

void hk_sp_render(void *pane, int mx, int my, float a)
{
    remember_pane(pane);
    g_sp_render(pane, mx, my, a);
}

void (*g_touch_worlds_tick)(void *);
void (*g_games_tick)(void *);
void hk_touch_worlds_tick(void *list)
{
    g_list = {list, current_screen(), SDL_GetTicks()};
    g_list_is_touch_worlds = true;
    g_touch_worlds_tick(list);
}
void hk_games_tick(void *list)
{
    g_list = {list, current_screen(), SDL_GetTicks()};
    g_list_is_touch_worlds = false;
    g_games_tick(list);
}

bool under_mouse(void *p)
{
    float scale = at<float>(p, sp_scale);
    float mx = g_mouse_x() * scale, my = g_mouse_y() * scale;
    return mx >= at<float>(p, sp_x0) && mx <= at<float>(p, sp_x1) && my >= at<float>(p, sp_y0) &&
           my <= at<float>(p, sp_y1);
}

void scroll_pane(void *p, int notches)
{
    g_adjust_size(p); // the scroll limits are only computed when a drag starts
    // offsets run from 0 down to view - content (as beginTracking computes)
    float minX = (float)(at<int>(p, sp_viewW) - at<int>(p, sp_contentW));
    float minY = (float)(at<int>(p, sp_viewH) - at<int>(p, sp_contentH));
    if (minX >= 0 && minY >= 0) return; // everything fits
    bool vertical = minY < 0;
    int view = vertical ? at<int>(p, sp_viewH) : at<int>(p, sp_viewW);
    int step = view / 6 < 12 ? 12 : view / 6 > 40 ? 40 : view / 6;
    float x = at<float>(p, sp_offsetX), y = at<float>(p, sp_offsetY);
    auto clamp = [](float v, float lo) { return v > 0 ? 0 : (v < lo ? lo : v); };
    if (vertical) y = clamp(y + notches * step, minY);
    else x = clamp(x + notches * step, minX);
    at<float>(p, sp_minX) = minX; // as beginTracking() stores them; snap clamps with these
    at<float>(p, sp_minY) = minY;
    at<unsigned char>(p, 0xe1) = 0; // stopDecelerationAnimation()
    at<unsigned char>(p, 0x214) = 0;
    g_set_offset(p, x, y);
    g_snap(p, false);
    if (getenv("MCPE_DEBUG_SCROLL"))
        printf("  -> pane %p want %.1f,%.1f now %.1f,%.1f min %.1f,%.1f step %d\n", p, x, y, at<float>(p, sp_offsetX),
               at<float>(p, sp_offsetY), minX, minY, step);
}

void scroll_list(void *l, int notches)
{
    int size = at<int>(l, rl_itemSize);
    if (size <= 0) return;
    float pos = at<float>(l, rl_pos) - notches * size;
    if (g_list_is_touch_worlds) at<int>(l, twl_tweening) = 0;
    at<float>(l, rl_pos) = pos;
    at<float>(l, rl_pos0) = pos;
    at<float>(l, rl_prevPos) = pos;
    at<float>(l, rl_velocity) = 0;
    GameLib::vcall<void>(l, rl_vt_cap);
}
} // namespace

bool install(const GameLib &game, unsigned char *mc)
{
    g_mc = mc;
    g_set_offset = reinterpret_cast<decltype(g_set_offset)>(game.sym("_ZN13ScrollingPane16setContentOffsetEff"));
    g_snap = reinterpret_cast<decltype(g_snap)>(game.sym("_ZN13ScrollingPane25snapContentOffsetToBoundsEb"));
    g_adjust_size = reinterpret_cast<decltype(g_adjust_size)>(game.sym("_ZN13ScrollingPane17adjustContentSizeEv"));
    g_mouse_x = reinterpret_cast<decltype(g_mouse_x)>(game.sym("_ZN5Mouse4getXEv"));
    g_mouse_y = reinterpret_cast<decltype(g_mouse_y)>(game.sym("_ZN5Mouse4getYEv"));
    void *vt_worlds = game.sym("_ZTVN5Touch23TouchWorldSelectionListE");
    void *vt_games = game.sym("_ZTVN5Touch18AvailableGamesListE");
    if (!g_set_offset || !g_snap || !g_adjust_size || !g_mouse_x || !g_mouse_y || !vt_worlds || !vt_games) return false;
    g_sp_render = reinterpret_cast<decltype(g_sp_render)>(
        hook_trampoline(game.base + fn_ScrollingPane_render, ScrollingPane_render_prologue,
                        reinterpret_cast<void *>(hk_sp_render), ScrollingPane_render_thunk_call));
    g_touch_worlds_tick = reinterpret_cast<decltype(g_touch_worlds_tick)>(
        hook_vtable(vt_worlds, rl_vt_tick, reinterpret_cast<void *>(hk_touch_worlds_tick)));
    g_games_tick = reinterpret_cast<decltype(g_games_tick)>(
        hook_vtable(vt_games, rl_vt_tick, reinterpret_cast<void *>(hk_games_tick)));
    return g_sp_render && g_touch_worlds_tick && g_games_tick;
}

void wheel(int notches)
{
    if (!notches || !current_screen()) return;
    if (getenv("MCPE_DEBUG_SCROLL")) printf("scroll %d at %d,%d\n", notches, g_mouse_x(), g_mouse_y());
    // newest pane under the cursor first
    Seen *best = nullptr;
    for (Seen &s : g_panes)
        if (fresh(s) && (!best || s.time > best->time) && under_mouse(s.obj)) best = &s;
    if (best) {
        scroll_pane(best->obj, notches);
        return;
    }
    if (fresh(g_list)) scroll_list(g_list.obj, notches);
}
} // namespace menu_scroll
