#pragma once
#include "game.h"

#include <string>

// Our AppPlatform. Layout seen by the game: [vptr][bool keyboardVisible]...
// The vtable is a copy of the game's own `vtable for AppPlatform` (so every
// default implementation is the game's code) with some slots replaced.
struct LinuxPlatform {
    void *vptr;
    bool keyboardVisible; // AppPlatform field at +4 (isKeyboardVisible)
    char base_pad[0x3c];  // unknown base fields, if any: keep zeroed

    // ---- ours (never touched by game code) ----
    std::string assets_dir;
    int width = 854;
    int height = 480;
    float pixels_per_mm = 4.0f;
    bool touchscreen = false;
    bool want_finish = false;
};

// Build the vtable from the game's and construct the platform.
LinuxPlatform *create_platform(const GameLib &game, const std::string &assets_dir);
