#include "options_menu.h"

#include "hook.h"

#include <cstdio>

namespace options_menu {
namespace {
constexpr uintptr_t fn_OptionsScreen_generateOptionScreens = 0x134b20;
constexpr size_t screen_minecraft = 0x14;  // Screen: Minecraft*
constexpr size_t screen_panes = 0x6c;      // OptionsScreen: std::vector<OptionsPane*>, one per tab
constexpr size_t OptionsPane_size = 0x4c;
constexpr size_t vt_group_addOptionItem = 0x48; // OptionsGroup& addOptionItem(const Option*, Minecraft*)

const GameLib *g;
void *(*op_new)(size_t);
void (*pane_ctor)(void *);
void (*panes_push)(void *vec, void **pane);              // vector<OptionsPane*>::emplace_back(OptionsPane*&&)
void *(*create_group)(void *pane, void *name);           // OptionsPane::createOptionsGroup(std::string) (by value = pointer)
void (*string_ctor)(void *, const char *, const void *);

struct Tab {
    const char *group;
    const char *options[8];
};
// Option symbols are _ZN7Options6Option<len><NAME>E
const Tab kTabs[][2] = {
    {{"options.group.game", {"4NAME", "10DIFFICULTY", "12THIRD_PERSON", "14SERVER_VISIBLE"}}, {}},
    {{"options.group.input", {"11SENSITIVITY", "12INVERT_MOUSE"}}, {}},
    {{"options.group.graphics",
      {"15RENDER_DISTANCE", "8GRAPHICS", "11FANCY_SKIES", "16ANIMATE_TEXTURES", "12VIEW_BOBBING", "15LIMIT_FRAMERATE"}},
     {"options.group.graphics.experimental", {"17AMBIENT_OCCLUSION", "8HIDE_GUI"}}},
    {{"options.group.audio", {"5SOUND"}}, {}},
};

void hk_generate(unsigned char *screen)
{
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
                char sym[64];
                snprintf(sym, sizeof sym, "_ZN7Options6Option%sE", opt);
                if (void *o = g->sym(sym)) GameLib::vcall<void *, const void *, void *>(group, vt_group_addOptionItem, o, mc);
                else fprintf(stderr, "options: no %s\n", sym);
            }
        }
    }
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
    if (!op_new || !pane_ctor || !panes_push || !create_group) return false;
    return hook_replace(game.base + fn_OptionsScreen_generateOptionScreens, reinterpret_cast<void *>(hk_generate));
}
} // namespace options_menu
