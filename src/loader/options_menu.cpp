#include "options_menu.h"

#include "hook.h"
#include "settings.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace options_menu {
namespace {
constexpr uintptr_t fn_OptionsScreen_generateOptionScreens = 0x134b20;
constexpr size_t screen_minecraft = 0x14;  // Screen: Minecraft*
constexpr size_t screen_panes = 0x6c;      // OptionsScreen: std::vector<OptionsPane*>, one per tab
constexpr size_t OptionsPane_size = 0x4c;
constexpr size_t vt_group_addOptionItem = 0x48; // OptionsGroup& addOptionItem(const Option*, Minecraft*)
constexpr size_t Option_size = 12;              // { int type; std::string captionId; int ? }

// Options methods we wrap: address, prologue bytes to move, offset of the
// pc-thunk call inside them.
struct Fn { uintptr_t addr; size_t prologue; int thunk; };
constexpr Fn fn_getBooleanValue = {0xed1b0, 5, 0};
constexpr Fn fn_getProgressValue = {0xed3d0, 5, 0};
constexpr Fn fn_getProgrssMax = {0xed110, 5, 0};
constexpr Fn fn_getProgrssMin = {0xed160, 5, 0};
constexpr Fn fn_getIntValue = {0xed430, 5, 0};
constexpr Fn fn_getValues = {0xece50, 17, 12};
constexpr Fn fn_setFloat = {0xed570, 6, 1};
constexpr Fn fn_setInt = {0xed510, 6, 1};
constexpr Fn fn_toggle = {0xf03d0, 17, 12};
constexpr Fn fn_getDescription = {0xed0d0, 17, 12};

const GameLib *g;
void *(*op_new)(size_t);
void (*pane_ctor)(void *);
void (*panes_push)(void *vec, void **pane);              // vector<OptionsPane*>::emplace_back(OptionsPane*&&)
void *(*create_group)(void *pane, void *name);           // OptionsPane::createOptionsGroup(std::string) (by value = pointer)
void (*string_ctor)(void *, const char *, const void *);

// --- our options ---------------------------------------------------------
enum Id { Fov, MaxFps, GuiScale, ToggleSneak, RawMouse, Key0, IdCount = Key0 + settings::ActionCount };

// What the game's types mean to addOptionItem: 0 toggle, 1 progress slider,
// 2 text box, 3 step slider. We copy a game option of the same kind (the
// caption is unused: getDescription answers for ours).
struct PcOption {
    alignas(4) unsigned char obj[Option_size];
};
PcOption g_opts[IdCount];

int id_of(const void *opt)
{
    auto *p = static_cast<const unsigned char *>(opt);
    auto *first = g_opts[0].obj;
    if (p < first || p >= first + sizeof g_opts) return -1;
    return (int)((p - first) / sizeof(PcOption));
}

const std::vector<int> kMaxFpsSteps = {30, 60, 75, 90, 120, 144, 165, 240, 0};
const std::vector<int> kGuiScaleSteps = {0, 1, 2, 3, 4};

struct GStr { char *p; };              // gnustl std::string (one pointer)
struct IntVec { int *begin, *end, *cap; }; // std::vector<int>

bool (*o_getBooleanValue)(void *, const void *);
float (*o_getProgressValue)(void *, const void *);
float (*o_getProgrssMax)(void *, const void *);
float (*o_getProgrssMin)(void *, const void *);
int (*o_getIntValue)(void *, const void *);
IntVec (*o_getValues)(void *, const void *);
void (*o_setFloat)(void *, const void *, float);
void (*o_setInt)(void *, const void *, int);
void (*o_toggle)(void *, const void *, int);
GStr (*o_getDescription)(void *, const void *, GStr *);

bool hk_getBooleanValue(void *o, const void *opt)
{
    switch (id_of(opt)) {
    case -1: return o_getBooleanValue(o, opt);
    case ToggleSneak: return settings::get().toggle_sneak;
    case RawMouse: return settings::get().raw_mouse;
    default: return false; // key buttons stay "off"; the label says what is going on
    }
}

float hk_getProgressValue(void *o, const void *opt)
{
    return id_of(opt) == Fov ? (float)settings::get().fov : o_getProgressValue(o, opt);
}
float hk_getProgrssMax(void *o, const void *opt) { return id_of(opt) == Fov ? 110.0f : o_getProgrssMax(o, opt); }
float hk_getProgrssMin(void *o, const void *opt) { return id_of(opt) == Fov ? 30.0f : o_getProgrssMin(o, opt); }

int hk_getIntValue(void *o, const void *opt)
{
    switch (id_of(opt)) {
    case MaxFps: return settings::get().max_fps;
    case GuiScale: return settings::get().gui_scale;
    default: return o_getIntValue(o, opt);
    }
}

IntVec hk_getValues(void *o, const void *opt)
{
    int id = id_of(opt);
    if (id != MaxFps && id != GuiScale) return o_getValues(o, opt);
    const std::vector<int> &v = id == MaxFps ? kMaxFpsSteps : kGuiScaleSteps;
    // the caller frees it with the game's operator delete
    auto *mem = static_cast<int *>(op_new(v.size() * sizeof(int)));
    memcpy(mem, v.data(), v.size() * sizeof(int));
    return {mem, mem + v.size(), mem + v.size()};
}

void hk_setFloat(void *o, const void *opt, float v)
{
    if (id_of(opt) == Fov) settings::get().fov = (int)lroundf(v);
    else o_setFloat(o, opt, v);
}

void hk_setInt(void *o, const void *opt, int v)
{
    switch (id_of(opt)) {
    case MaxFps: settings::get().max_fps = v; break;
    case GuiScale: settings::get().gui_scale = v; break;
    default: o_setInt(o, opt, v);
    }
}

void hk_toggle(void *o, const void *opt, int by)
{
    int id = id_of(opt);
    if (id == ToggleSneak) settings::get().toggle_sneak ^= 1;
    else if (id == RawMouse) settings::get().raw_mouse ^= 1;
    else if (id >= Key0) settings::begin_capture((settings::Action)(id - Key0));
    else o_toggle(o, opt, by);
}

GStr make_string(const char *s)
{
    GStr r;
    char alloc = 0;
    string_ctor(&r, s, &alloc);
    return r;
}

// The label in front of each option: I18n::get(captionId) passed through
// Options::getDescription.
GStr hk_getDescription(void *o, const void *opt, GStr *caption)
{
    int id = id_of(opt);
    if (id < 0) return o_getDescription(o, opt, caption);
    const settings::Settings &s = settings::get();
    char buf[96];
    switch (id) {
    case Fov:
        if (s.fov == 70) snprintf(buf, sizeof buf, "FOV: Normal (70)");
        else snprintf(buf, sizeof buf, "FOV: %d", s.fov);
        break;
    case MaxFps:
        if (s.max_fps <= 0) snprintf(buf, sizeof buf, "Max FPS: Unlimited");
        else snprintf(buf, sizeof buf, "Max FPS: %d", s.max_fps);
        break;
    case GuiScale:
        if (s.gui_scale <= 0) snprintf(buf, sizeof buf, "GUI Scale: Auto");
        else snprintf(buf, sizeof buf, "GUI Scale: %d", s.gui_scale);
        break;
    case ToggleSneak: snprintf(buf, sizeof buf, "Toggle Sneak"); break;
    case RawMouse: snprintf(buf, sizeof buf, "Raw Mouse Input"); break;
    default: {
        auto a = (settings::Action)(id - Key0);
        if (settings::capturing() == a)
            snprintf(buf, sizeof buf, "%s: > press a key <", settings::action_label(a));
        else
            snprintf(buf, sizeof buf, "%s: %s", settings::action_label(a), settings::key_label(s.keys[a]));
    }
    }
    return make_string(buf);
}

// --- the screen ----------------------------------------------------------
struct Tab {
    const char *group;
    const char *options[12];
};
// Game options: their symbol _ZN7Options6Option<len><NAME>E; ours: "pc:<id>"
const Tab kTabs[][2] = {
    {{"options.group.game", {"4NAME", "10DIFFICULTY", "12THIRD_PERSON", "14SERVER_VISIBLE"}}, {}},
    {{"options.group.input", {"11SENSITIVITY", "12INVERT_MOUSE", "pc:3", "pc:4"}},
     {"options.group.keys", {"pc:5", "pc:6", "pc:7", "pc:8", "pc:9", "pc:10", "pc:11", "pc:12", "pc:13", "pc:14"}}},
    {{"options.group.graphics",
      {"15RENDER_DISTANCE", "pc:0", "pc:2", "8GRAPHICS", "11FANCY_SKIES", "16ANIMATE_TEXTURES", "12VIEW_BOBBING",
       "15LIMIT_FRAMERATE", "pc:1"}},
     {"options.group.graphics.experimental", {"17AMBIENT_OCCLUSION", "8HIDE_GUI"}}},
    {{"options.group.audio", {"5SOUND"}}, {}},
};
static_assert(Key0 == 5 && IdCount == 15, "kTabs lists the PC options by number");

void *option_for(const char *name)
{
    if (strncmp(name, "pc:", 3) == 0) return g_opts[atoi(name + 3)].obj;
    char sym[64];
    snprintf(sym, sizeof sym, "_ZN7Options6Option%sE", name);
    return g->sym(sym);
}

void hk_generate(unsigned char *screen)
{
    settings::finish_capture(SDL_SCANCODE_UNKNOWN);
    void *mc = *reinterpret_cast<void **>(screen + screen_minecraft);
    void *panes = screen + screen_panes;
    for (const auto &tab : kTabs) {
        void *pane = op_new(OptionsPane_size);
        pane_ctor(pane);
        panes_push(panes, &pane);
        for (const Tab &t : tab) {
            if (!t.group) continue;
            alignas(4) unsigned char name[4];
            char alloc = 0;
            string_ctor(name, t.group, &alloc); // the group keeps a copy; ours is a small leak
            void *group = create_group(pane, name);
            for (const char *opt : t.options) {
                if (!opt) break;
                if (void *o = option_for(opt)) GameLib::vcall<void *, const void *, void *>(group, vt_group_addOptionItem, o, mc);
                else fprintf(stderr, "options: no %s\n", opt);
            }
        }
    }
}

template <class F> bool wrap(const GameLib &game, const Fn &fn, F &orig, F hook)
{
    orig = reinterpret_cast<F>(hook_trampoline(game.base + fn.addr, fn.prologue, reinterpret_cast<void *>(hook), fn.thunk));
    return orig != nullptr;
}
} // namespace

bool install(const GameLib &game)
{
    g = &game;
    op_new = reinterpret_cast<decltype(op_new)>(game.sym("_Znwj"));
    pane_ctor = reinterpret_cast<decltype(pane_ctor)>(game.sym("_ZN11OptionsPaneC1Ev"));
    panes_push = reinterpret_cast<decltype(panes_push)>(
        game.sym("_ZNSt6vectorIP11OptionsPaneSaIS1_EE12emplace_backIIS1_EEEvDpOT_"));
    create_group = reinterpret_cast<decltype(create_group)>(game.sym("_ZN11OptionsPane18createOptionsGroupESs"));
    string_ctor = game.fn<decltype(string_ctor)>(off::string_ctor);
    auto *toggle_tpl = static_cast<unsigned char *>(game.sym("_ZN7Options6Option12VIEW_BOBBINGE"));
    auto *progress_tpl = static_cast<unsigned char *>(game.sym("_ZN7Options6Option11SENSITIVITYE"));
    auto *step_tpl = static_cast<unsigned char *>(game.sym("_ZN7Options6Option15RENDER_DISTANCEE"));
    if (!op_new || !pane_ctor || !panes_push || !create_group || !toggle_tpl || !progress_tpl || !step_tpl) return false;

    for (int i = 0; i < IdCount; i++) {
        const unsigned char *tpl = i == Fov ? progress_tpl : (i == MaxFps || i == GuiScale) ? step_tpl : toggle_tpl;
        memcpy(g_opts[i].obj, tpl, Option_size);
    }
    bool ok = wrap(game, fn_getBooleanValue, o_getBooleanValue, hk_getBooleanValue) &&
              wrap(game, fn_getProgressValue, o_getProgressValue, hk_getProgressValue) &&
              wrap(game, fn_getProgrssMax, o_getProgrssMax, hk_getProgrssMax) &&
              wrap(game, fn_getProgrssMin, o_getProgrssMin, hk_getProgrssMin) &&
              wrap(game, fn_getIntValue, o_getIntValue, hk_getIntValue) &&
              wrap(game, fn_getValues, o_getValues, hk_getValues) &&
              wrap(game, fn_setFloat, o_setFloat, hk_setFloat) &&
              wrap(game, fn_setInt, o_setInt, hk_setInt) &&
              wrap(game, fn_toggle, o_toggle, hk_toggle) &&
              wrap(game, fn_getDescription, o_getDescription, hk_getDescription);
    if (!ok) return false;
    return hook_replace(game.base + fn_OptionsScreen_generateOptionScreens, reinterpret_cast<void *>(hk_generate));
}
} // namespace options_menu
