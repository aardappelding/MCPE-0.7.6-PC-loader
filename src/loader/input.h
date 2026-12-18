#pragma once
#include "game.h"

#include <SDL.h>

#include <string>
#include <vector>

// Keyboard + mouse for the game.
//
// Desktop mode (default): Minecraft::useTouchscreen() is hooked to return
// false, so the game uses its non-touch paths (centre-of-screen picking, no
// touch D-pad), and Minecraft::_reloadInput() is replaced so the player is
// driven by the game's KeyboardInput plus our mouse-look turn input.
// Key presses go into Keyboard::_inputs like the Android handler does; the
// game's Minecraft::tickInput turns them into movement, break and place.
//
// Touch mode (MCPE_TOUCH=1): no hooks; left mouse = finger 0.
class GameInput {
public:
    // Before NinecraftApp::init: installs the hooks in desktop mode.
    static bool install_hooks(const GameLib &game, bool touch_mode);

    bool init(const GameLib &game, unsigned char *app, bool touch_mode, const std::string &screenshot_dir);
    // Scale: drawable pixels per window coordinate (HiDPI).
    void handle(const SDL_Event &e, float scale_x, float scale_y);
    // Once per frame before update(): mouse grab, held-key bookkeeping.
    void frame(SDL_Window *window);

    bool in_game() const;
    bool overlay_enabled() const { return show_debug_; }
    bool take_screenshot() { bool t = want_screenshot_; want_screenshot_ = false; return t; }

private:
    void touch(char button, char state, short x, short y, short dx, short dy);
    void feed_key(int key, bool down);
    int option_key(size_t opt) const;
    void handle_game_key(const SDL_KeyboardEvent &k);
    void set_movement_key(SDL_Scancode sc, bool down);
    bool flying() const;
    void apply_raw_mouse();
    void release_held_keys();
    void drop_selected(bool whole_stack);
    void open_inventory();
    bool screen_is_container() const;
    void type_text(const char *utf8);
    void *screen() const;
    void *player() const;

    const GameLib *game_ = nullptr;
    unsigned char *app_ = nullptr;
    bool touch_mode_ = false;

    // game functions / globals
    void (*mouse_feed_)(char, char, short, short, short, short) = nullptr;
    void (*device_feed_)(void *, char, char, short, short, short, short) = nullptr;
    void (*action_ctor_)(void *, char, char, short, short, char) = nullptr;
    void (*mouse_actions_grow_)(void *, void *) = nullptr;
    void (*key_actions_grow_)(void *, void *) = nullptr;
    void (*grab_mouse_)(void *) = nullptr;
    void (*select_slot_)(void *, int) = nullptr;
    void *(*get_selected_)(void *) = nullptr;
    void (*drop_slot_)(void *, int, bool, bool) = nullptr;
    void (*clear_slot_)(void *, int) = nullptr;
    void (*item_copy_)(void *, const void *) = nullptr;
    void (*player_drop_)(void *, const void *, bool) = nullptr;
    void *(*set_screen_)(void *, int) = nullptr;
    void (*mc_set_screen_)(void *, void *) = nullptr;
    void (*touch_inventory_ctor_)(void *) = nullptr;
    void *(*op_new_)(size_t) = nullptr;
    void (*string_ctor_)(void *, const char *, const void *) = nullptr;
    void (*text_inputs_grow_)(void *, void *) = nullptr;
    std::vector<uintptr_t> container_vtables_; // screens that E closes
    bool (*is_creative_)(void *) = nullptr;
    struct Vec { char *begin, *end, *cap; };
    Vec *mouse_inputs_ = nullptr;   // Multitouch::_inputs (std::vector<MouseAction>)
    Vec *key_inputs_ = nullptr;     // Keyboard::_inputs (std::vector<KeyboardAction>)
    Vec *text_inputs_ = nullptr;    // Keyboard::_inputText (std::vector<KeyboardTextInput>)
    int *key_states_ = nullptr;     // Keyboard::_states[256]
    char *pointers_ = nullptr;      // Multitouch::_pointers: MouseDevice[12]
    bool *was_pressed_ = nullptr, *was_pressed_this_ = nullptr;
    bool *was_released_ = nullptr, *was_released_this_ = nullptr;

    // state
    bool left_down_ = false;        // touch mode: finger 0 down
    bool destroy_held_ = false, use_held_ = false;
    Uint32 next_use_repeat_ = 0;
    bool grabbed_ = false;
    bool sneak_toggled_ = false;
    Uint32 repress_at_ = 0;         // back in game: press movement keys still held
    SDL_Scancode swallow_key_up_ = SDL_SCANCODE_UNKNOWN; // release of the key that ended a binding capture    // Toggle Sneak: sneaking until the key is pressed again
    int raw_mouse_ = -1;            // the Raw Mouse Input setting the SDL hints were set for
    SDL_Window *window_ = nullptr;
    int look_dx_ = 0, look_dy_ = 0; // relative motion since the last frame
    bool focused_ = true;
    bool was_in_game_ = false;
    bool show_debug_ = false;
    bool want_screenshot_ = false;
    int swallow_text_frames_ = 0;
    Uint32 close_chat_at_ = 0;      // Enter in chat: close it once the game has read the key
    uintptr_t chat_vtable_ = 0;   // drop the text event of the key that opened chat
};
