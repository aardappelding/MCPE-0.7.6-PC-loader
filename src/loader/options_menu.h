#pragma once
#include "game.h"

// Replaces OptionsScreen::generateOptionScreens (0x134b20) with a PC set:
// the touch-only entries (Lefty, Play with touch, Split controls, D-Pad size,
// vibrate on destroy) and the dead Realms login are left out; View bobbing
// and Limit framerate (shown as VSync, see main.cpp), which the game has but
// never shows, are added, and so are the settings.h values (FOV, max FPS,
// GUI scale, toggle sneak, raw mouse, key bindings).
//
// The game's option widgets ask Options for values by comparing the Option
// pointer against its own list, so the PC options are Option objects of our
// own and Options' getters, setters, toggle and getDescription (the label)
// are wrapped to answer for them.
namespace options_menu {
bool install(const GameLib &game);
} // namespace options_menu
