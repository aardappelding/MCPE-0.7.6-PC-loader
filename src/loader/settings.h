#pragma once
#include <SDL.h>

#include <string>

// PC-only settings: shown in the game's options screen by options_menu.cpp,
// used by input.cpp, tweaks.cpp and main.cpp, kept in options_pc.txt next to
// the game's options.txt (the game would not save them).
namespace settings {

enum Action {
    Forward, Back, Left, Right, Jump, Sneak, Inventory, Drop, Chat, Command,
    ActionCount
};

struct Settings {
    int fov = 70;             // degrees, 30..110 (the game's own is 70)
    int max_fps = 0;          // 0 = no cap
    int gui_scale = 0;        // 0 = automatic (the game picks from the width)
    bool toggle_sneak = false;
    bool raw_mouse = true;    // relative mouse without desktop acceleration
    SDL_Scancode keys[ActionCount];
};

Settings &get();
const char *action_name(Action a);  // key in options_pc.txt
const char *action_label(Action a); // shown in the menu
const char *key_label(SDL_Scancode sc);
Action action_for(SDL_Scancode sc);  // ActionCount if none

// Key binding capture: the menu starts it, the next key press ends it.
void begin_capture(Action a);
Action capturing();                  // ActionCount if not capturing
void finish_capture(SDL_Scancode sc); // SDL_SCANCODE_UNKNOWN cancels

// opts: the game's Options (view bobbing / limit framerate live there).
void load(const std::string &path, unsigned char *opts);
// Writes the file when something changed since the last call.
void save_if_changed(const std::string &path, const unsigned char *opts);

} // namespace settings
