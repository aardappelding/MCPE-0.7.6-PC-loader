#include "input.h"

#include <cstring>

namespace {
constexpr size_t kMouseDeviceSize = 0x24;
constexpr size_t kMouseActionSize = 12;
constexpr int kPointer = 0; // the emulated finger

// MouseAction button/state values used by the Android handler
constexpr char kActionMove = 0, kActionLeft = 1, kActionRight = 2;
constexpr char kUp = 0, kDown = 1;
} // namespace

bool GameInput::init(const GameLib &game, void *app)
{
    app_ = app;
    mouse_feed_ = reinterpret_cast<decltype(mouse_feed_)>(game.sym("_ZN5Mouse4feedEccssss"));
    device_feed_ = reinterpret_cast<decltype(device_feed_)>(game.sym("_ZN11MouseDevice4feedEccssss"));
    action_ctor_ = reinterpret_cast<decltype(action_ctor_)>(game.sym("_ZN11MouseActionC1Eccssc"));
    inputs_grow_ = reinterpret_cast<decltype(inputs_grow_)>(
        game.sym("_ZNSt6vectorI11MouseActionSaIS0_EE19_M_emplace_back_auxIIS0_EEEvDpOT_"));
    inputs_ = static_cast<Vec *>(game.sym("_ZN10Multitouch7_inputsE"));
    pointers_ = static_cast<char *>(game.sym("_ZN10Multitouch9_pointersE"));
    was_pressed_ = static_cast<bool *>(game.sym("_ZN10Multitouch11_wasPressedE"));
    was_pressed_this_ = static_cast<bool *>(game.sym("_ZN10Multitouch21_wasPressedThisUpdateE"));
    was_released_ = static_cast<bool *>(game.sym("_ZN10Multitouch12_wasReleasedE"));
    was_released_this_ = static_cast<bool *>(game.sym("_ZN10Multitouch22_wasReleasedThisUpdateE"));
    return mouse_feed_ && device_feed_ && action_ctor_ && inputs_grow_ && inputs_ && pointers_ &&
           was_pressed_ && was_pressed_this_ && was_released_ && was_released_this_;
}

// Inlined Multitouch::feed from the Android handler (touch-down case at 0xd96d7).
void GameInput::touch(char button, char state, short x, short y, short dx, short dy)
{
    alignas(4) char action[kMouseActionSize];
    action_ctor_(action, button, state, x, y, (char)kPointer);
    if (inputs_->end != inputs_->cap) {
        memcpy(inputs_->end, action, kMouseActionSize);
        inputs_->end += kMouseActionSize;
    } else {
        inputs_grow_(inputs_, action);
    }
    device_feed_(pointers_ + kPointer * kMouseDeviceSize, button, state, x, y, dx, dy);
    if (button != kActionMove) {
        if (state == kDown) {
            was_pressed_[kPointer] = true;
            was_pressed_this_[kPointer] = true;
        } else {
            was_released_[kPointer] = true;
            was_released_this_[kPointer] = true;
        }
    }
}

void GameInput::handle(const SDL_Event &e, float sx, float sy)
{
    switch (e.type) {
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
        char state = e.type == SDL_MOUSEBUTTONDOWN ? kDown : kUp;
        short x = (short)(e.button.x * sx), y = (short)(e.button.y * sy);
        if (e.button.button == SDL_BUTTON_LEFT) {
            left_down_ = state == kDown;
            mouse_feed_(kActionLeft, state, x, y, 0, 0);
            touch(kActionLeft, state, x, y, 0, 0);
        } else if (e.button.button == SDL_BUTTON_RIGHT) {
            mouse_feed_(kActionRight, state, x, y, 0, 0);
        }
        break;
    }
    case SDL_MOUSEMOTION: {
        short x = (short)(e.motion.x * sx), y = (short)(e.motion.y * sy);
        short dx = (short)(e.motion.xrel * sx), dy = (short)(e.motion.yrel * sy);
        mouse_feed_(kActionMove, 0, x, y, dx, dy);
        if (left_down_) touch(kActionMove, 0, x, y, dx, dy); // a finger only moves while down
        break;
    }
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        // Esc = Android back button: App::handleBack(bool isDown), vtable +0x38
        if (e.key.keysym.sym == SDLK_ESCAPE && !e.key.repeat)
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, e.type == SDL_KEYDOWN);
        break;
    }
}
