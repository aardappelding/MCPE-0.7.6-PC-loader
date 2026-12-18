#include "settings.h"

#include "game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace settings {
namespace {
Settings g_settings;
Action g_capture = ActionCount;

struct ActionInfo { const char *name, *label; SDL_Scancode def; };
const ActionInfo kActions[ActionCount] = {
    {"forward", "Forward", SDL_SCANCODE_W},
    {"back", "Back", SDL_SCANCODE_S},
    {"left", "Left", SDL_SCANCODE_A},
    {"right", "Right", SDL_SCANCODE_D},
    {"jump", "Jump / fly up", SDL_SCANCODE_SPACE},
    {"sneak", "Sneak / fly down", SDL_SCANCODE_LSHIFT},
    {"inventory", "Inventory", SDL_SCANCODE_E},
    {"drop", "Drop item", SDL_SCANCODE_Q},
    {"chat", "Chat", SDL_SCANCODE_T},
    {"command", "Command", SDL_SCANCODE_SLASH},
};

// Options the game has but does not save
struct GameBool { const char *key; size_t offset; bool def; };
const GameBool kGameBools[] = {
    {"gfx_viewbobbing", off::opt_viewBobbing, true},
    {"gfx_limitframerate", off::opt_limitFramerate, true},
};

int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

std::string serialize(const unsigned char *opts)
{
    const Settings &s = g_settings;
    std::string out;
    char line[96];
    for (const GameBool &b : kGameBools) {
        snprintf(line, sizeof line, "%s:%d\n", b.key, opts[b.offset] ? 1 : 0);
        out += line;
    }
    snprintf(line, sizeof line, "gfx_fov:%d\ngfx_maxfps:%d\ngfx_guiscale:%d\nctrl_togglesneak:%d\nctrl_rawmouse:%d\n",
             s.fov, s.max_fps, s.gui_scale, s.toggle_sneak ? 1 : 0, s.raw_mouse ? 1 : 0);
    out += line;
    for (int a = 0; a < ActionCount; a++) {
        snprintf(line, sizeof line, "key_%s:%s\n", kActions[a].name, SDL_GetScancodeName(s.keys[a]));
        out += line;
    }
    return out;
}
} // namespace

Settings &get() { return g_settings; }
const char *action_name(Action a) { return kActions[a].name; }
const char *action_label(Action a) { return kActions[a].label; }

const char *key_label(SDL_Scancode sc)
{
    if (sc == SDL_SCANCODE_UNKNOWN) return "(none)";
    // The name of the key at that position in the current layout
    const char *n = SDL_GetKeyName(SDL_GetKeyFromScancode(sc));
    return n && *n ? n : SDL_GetScancodeName(sc);
}

Action action_for(SDL_Scancode sc)
{
    if (sc == SDL_SCANCODE_UNKNOWN) return ActionCount;
    for (int a = 0; a < ActionCount; a++)
        if (g_settings.keys[a] == sc) return (Action)a;
    // either Shift sneaks while Shift is the binding
    if (g_settings.keys[Sneak] == SDL_SCANCODE_LSHIFT && sc == SDL_SCANCODE_RSHIFT) return Sneak;
    return ActionCount;
}

void begin_capture(Action a) { g_capture = a; }
Action capturing() { return g_capture; }

void finish_capture(SDL_Scancode sc)
{
    if (g_capture == ActionCount) return;
    if (sc != SDL_SCANCODE_UNKNOWN) {
        // a key does one thing: the action that had it gets this one's old key
        for (int a = 0; a < ActionCount; a++)
            if (a != g_capture && g_settings.keys[a] == sc) g_settings.keys[a] = g_settings.keys[g_capture];
        g_settings.keys[g_capture] = sc;
    }
    g_capture = ActionCount;
}

void load(const std::string &path, unsigned char *opts)
{
    Settings &s = g_settings;
    for (int a = 0; a < ActionCount; a++) s.keys[a] = kActions[a].def;
    for (const GameBool &b : kGameBools) opts[b.offset] = b.def;
    FILE *f = fopen(path.c_str(), "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = 0;
        const char *key = line, *val = colon + 1;
        int n = atoi(val);
        for (const GameBool &b : kGameBools)
            if (strcmp(key, b.key) == 0) opts[b.offset] = n != 0;
        if (strcmp(key, "gfx_fov") == 0) s.fov = clamp(n, 30, 110);
        else if (strcmp(key, "gfx_maxfps") == 0) s.max_fps = n <= 0 ? 0 : clamp(n, 10, 1000);
        else if (strcmp(key, "gfx_guiscale") == 0) s.gui_scale = clamp(n, 0, 4);
        else if (strcmp(key, "ctrl_togglesneak") == 0) s.toggle_sneak = n != 0;
        else if (strcmp(key, "ctrl_rawmouse") == 0) s.raw_mouse = n != 0;
        else if (strncmp(key, "key_", 4) == 0)
            for (int a = 0; a < ActionCount; a++)
                if (strcmp(key + 4, kActions[a].name) == 0) {
                    SDL_Scancode sc = SDL_GetScancodeFromName(val);
                    if (sc != SDL_SCANCODE_UNKNOWN) s.keys[a] = sc;
                }
    }
    fclose(f);
}

void save_if_changed(const std::string &path, const unsigned char *opts)
{
    static std::string last;
    static bool first = true;
    std::string now = serialize(opts);
    if (now == last) return;
    if (!first) { // the first call only records what was loaded
        if (FILE *f = fopen(path.c_str(), "w")) {
            fputs(now.c_str(), f);
            fclose(f);
        }
    }
    first = false;
    last = now;
}

} // namespace settings
