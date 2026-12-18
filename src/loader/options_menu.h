#pragma once
#include "game.h"

// Replaces OptionsScreen::generateOptionScreens (0x134b20) with a PC set:
// the touch-only entries (Lefty, Play with touch, Split controls, D-Pad size,
// vibrate on destroy) and the dead Realms login are left out; View bobbing
// and Limit framerate (vsync, see main.cpp), which the game has but never
// shows, are added.
namespace options_menu {
bool install(const GameLib &game);
} // namespace options_menu
