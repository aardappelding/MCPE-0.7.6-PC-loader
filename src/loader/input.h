#pragma once
#include "game.h"

#include <SDL.h>

// Feeds SDL mouse/keyboard events to the game the way the Android input
// handler (0xd90d0) does: Mouse::feed for the mouse, plus Multitouch
// pointer 0 emulated by the left mouse button.
class GameInput {
public:
    bool init(const GameLib &game, void *app);
    // x/y scale: drawable pixels per window coordinate (HiDPI).
    void handle(const SDL_Event &e, float scale_x, float scale_y);

private:
    void touch(char button, char state, short x, short y, short dx, short dy);

    void *app_ = nullptr;
    void (*mouse_feed_)(char, char, short, short, short, short) = nullptr;
    void (*device_feed_)(void *, char, char, short, short, short, short) = nullptr;
    void (*action_ctor_)(void *, char, char, short, short, char) = nullptr;
    void (*inputs_grow_)(void *, void *) = nullptr;
    struct Vec { char *begin, *end, *cap; } *inputs_ = nullptr; // std::vector<MouseAction>
    char *pointers_ = nullptr;                                  // MouseDevice[12], 0x24 each
    bool *was_pressed_ = nullptr, *was_pressed_this_ = nullptr;
    bool *was_released_ = nullptr, *was_released_this_ = nullptr;
    bool left_down_ = false;
};
