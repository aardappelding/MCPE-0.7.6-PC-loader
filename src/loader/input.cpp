#include "input.h"

#include "hook.h"

#include <cstdio>
#include <cstring>

namespace {
constexpr size_t kMouseDeviceSize = 0x24;
constexpr size_t kMouseActionSize = 12;
constexpr size_t kKeyboardActionSize = 8; // { int state; unsigned char key; }
constexpr int kPointer = 0;               // the emulated finger (touch mode)
constexpr Uint32 kUseRepeatMs = 200;      // right-click held: place again every 4 ticks like PC

// MouseAction button/state values (Android handler, Minecraft::tickInput)
constexpr char kActionMove = 0, kActionLeft = 1, kActionRight = 2, kActionWheel = 3;
constexpr char kUp = 0, kDown = 1;

// ---------------------------------------------------------------------------
// Hooks (desktop mode)
// ---------------------------------------------------------------------------
const GameLib *g_game = nullptr;

// Minecraft::useTouchscreen() -> false: non-touch UI and centre picking.
bool hk_useTouchscreen(void * /*mc*/) { return false; }

// Our ITurnInput. The game's own mouse-look path (MouseHandler::poll ->
// GameRenderer::tick) is tuned for touch: it spreads each delta over the
// next tick with pow(|d|, 1.2) acceleration, about 0.9 degrees per pixel.
// Instead the loader turns the player itself every frame (GameInput::frame)
// and this reports no movement; MouseHandler only needs a non-null input.
struct TurnDelta { float x, y; };

void ti_dtor(void *) {}
void ti_delete(void *self) { reinterpret_cast<void (*)(void *)>(g_game->sym("_ZdlPv"))(self); }
void ti_onConfigChanged(void *, const void *) {}
TurnDelta ti_getTurnDelta(void *) { return {0, 0}; }
uintptr_t g_turn_vtable[4] = {
    reinterpret_cast<uintptr_t>(ti_dtor), reinterpret_cast<uintptr_t>(ti_delete),
    reinterpret_cast<uintptr_t>(ti_onConfigChanged), reinterpret_cast<uintptr_t>(ti_getTurnDelta),
};

// Replacement for Minecraft::_reloadInput() (0xe9eb0). The original builds
// a TouchInputHolder, or for non-touch an Xperia Play gamepad setup. We build
// CustomInputHolder{ KeyboardInput, our mouse-look, IBuildInput (no-op) }.
// Breaking/placing come from the destroy/use key bindings in tickInput.
void hk_reloadInput(unsigned char *mc)
{
    const GameLib &g = *g_game;
    auto op_new = reinterpret_cast<void *(*)(size_t)>(g.sym("_Znwj"));

    void *&holder_slot = *reinterpret_cast<void **>(mc + off::mc_inputHolder);
    if (holder_slot) GameLib::vcall<void>(holder_slot, off::vt_delete);

    auto *move = static_cast<unsigned char *>(op_new(off::KeyboardInput_size));
    reinterpret_cast<void (*)(void *, void *)>(g.sym("_ZN13KeyboardInputC1EP7Options"))(move, mc + off::mc_options);

    auto *turn = static_cast<uintptr_t *>(op_new(sizeof(uintptr_t)));
    turn[0] = reinterpret_cast<uintptr_t>(g_turn_vtable);

    auto *build = static_cast<uintptr_t *>(op_new(sizeof(uintptr_t)));
    build[0] = reinterpret_cast<uintptr_t>(g.sym("_ZTV11IBuildInput")) + 8;

    auto *holder = static_cast<unsigned char *>(op_new(off::CustomInputHolder_size));
    memset(holder, 0, off::CustomInputHolder_size);
    *reinterpret_cast<uintptr_t *>(holder) = reinterpret_cast<uintptr_t>(g.sym("_ZTV17CustomInputHolder")) + 8;
    *reinterpret_cast<void **>(holder + off::holder_move) = move;
    *reinterpret_cast<void **>(holder + off::holder_turn) = turn;
    *reinterpret_cast<void **>(holder + off::holder_build) = build;
    holder_slot = holder;

    reinterpret_cast<void (*)(void *, void *)>(g.sym("_ZN12MouseHandler12setTurnInputEP10ITurnInput"))(
        mc + off::mc_mouseHandler, turn);
    auto *player = *reinterpret_cast<unsigned char **>(mc + off::mc_player);
    if (*reinterpret_cast<void **>(mc + off::mc_level) && player)
        *reinterpret_cast<void **>(player + off::player_moveInput) = move;
}

template <class T> T *field(void *base, size_t off) { return reinterpret_cast<T *>(static_cast<char *>(base) + off); }

void vec_push(void *vec, const void *elem, size_t size, void (*grow)(void *, void *))
{
    struct Vec { char *begin, *end, *cap; } *v = static_cast<Vec *>(vec);
    if (v->end != v->cap) {
        memcpy(v->end, elem, size);
        v->end += size;
    } else {
        grow(vec, const_cast<void *>(elem));
    }
}
} // namespace

bool GameInput::install_hooks(const GameLib &game, bool touch_mode)
{
    g_game = &game;
    if (touch_mode) return true;
    return hook_replace(game.base + off::fn_Minecraft_useTouchscreen, reinterpret_cast<void *>(hk_useTouchscreen)) &&
           hook_replace(game.base + off::fn_Minecraft_reloadInput, reinterpret_cast<void *>(hk_reloadInput));
}

bool GameInput::init(const GameLib &game, unsigned char *app, bool touch_mode, const std::string &)
{
    game_ = &game;
    app_ = app;
    touch_mode_ = touch_mode;
    auto S = [&](const char *n) { return game.sym(n); };
#define LOAD(var, name) var = reinterpret_cast<decltype(var)>(S(name))
    LOAD(mouse_feed_, "_ZN5Mouse4feedEccssss");
    LOAD(device_feed_, "_ZN11MouseDevice4feedEccssss");
    LOAD(action_ctor_, "_ZN11MouseActionC1Eccssc");
    LOAD(mouse_actions_grow_, "_ZNSt6vectorI11MouseActionSaIS0_EE19_M_emplace_back_auxIIS0_EEEvDpOT_");
    LOAD(key_actions_grow_, "_ZNSt6vectorI14KeyboardActionSaIS0_EE19_M_emplace_back_auxIIS0_EEEvDpOT_");
    LOAD(grab_mouse_, "_ZN9Minecraft9grabMouseEv");
    LOAD(select_slot_, "_ZN9Inventory10selectSlotEi");
    LOAD(get_selected_, "_ZN9Inventory11getSelectedEv");
    LOAD(drop_slot_, "_ZN16FillingContainer8dropSlotEibb");
    LOAD(clear_slot_, "_ZN16FillingContainer9clearSlotEi");
    LOAD(item_copy_, "_ZN12ItemInstanceC1ERKS_");
    LOAD(player_drop_, "_ZN11LocalPlayer4dropEPK12ItemInstanceb");
    LOAD(set_screen_, "_ZN13ScreenChooser9setScreenE8ScreenId");
    LOAD(is_creative_, "_ZN9Minecraft14isCreativeModeEv");
    LOAD(mouse_inputs_, "_ZN10Multitouch7_inputsE");
    LOAD(key_inputs_, "_ZN8Keyboard7_inputsE");
    LOAD(key_states_, "_ZN8Keyboard7_statesE");
    LOAD(pointers_, "_ZN10Multitouch9_pointersE");
    LOAD(was_pressed_, "_ZN10Multitouch11_wasPressedE");
    LOAD(was_pressed_this_, "_ZN10Multitouch21_wasPressedThisUpdateE");
    LOAD(was_released_, "_ZN10Multitouch12_wasReleasedE");
    LOAD(was_released_this_, "_ZN10Multitouch22_wasReleasedThisUpdateE");
#undef LOAD
    void *all[] = {
        (void *)mouse_feed_, (void *)device_feed_, (void *)action_ctor_, (void *)mouse_actions_grow_,
        (void *)key_actions_grow_, (void *)grab_mouse_, (void *)select_slot_, (void *)get_selected_,
        (void *)drop_slot_, (void *)clear_slot_, (void *)item_copy_, (void *)player_drop_, (void *)set_screen_,
        (void *)is_creative_,
        mouse_inputs_, key_inputs_, key_states_, pointers_, was_pressed_, was_pressed_this_, was_released_,
        was_released_this_,
    };
    for (void *p : all)
        if (!p) return false;

    if (!touch_mode_) {
        static const struct { const char *name; size_t off; } keys[] = {
            {"up", off::opt_keyUp}, {"left", off::opt_keyLeft}, {"down", off::opt_keyDown},
            {"right", off::opt_keyRight}, {"jump", off::opt_keyJump}, {"sneak", off::opt_keySneak},
            {"destroy", off::opt_keyDestroy}, {"use", off::opt_keyUse},
        };
        printf("input: game key codes:");
        for (auto &k : keys) printf(" %s=%d", k.name, option_key(k.off));
        printf("\n");
    }
    return true;
}

// ---------------------------------------------------------------------------
// Low-level feeders
// ---------------------------------------------------------------------------
int GameInput::option_key(size_t opt) const { return *field<int>(app_ + off::mc_options, opt); }

void *GameInput::screen() const { return *field<void *>(app_, off::mc_screen); }
void *GameInput::player() const { return *field<void *>(app_, off::mc_player); }
bool GameInput::in_game() const { return player() && *field<void *>(app_, off::mc_level) && !screen(); }

// Same as the Android handler: Keyboard::_inputs.push_back({down, key}); _states[key] = down.
void GameInput::feed_key(int key, bool down)
{
    if (key <= 0 || key > 255) return;
    alignas(4) unsigned char action[kKeyboardActionSize] = {};
    int state = down ? 1 : 0;
    memcpy(action, &state, 4);
    action[4] = (unsigned char)key;
    vec_push(key_inputs_, action, kKeyboardActionSize, key_actions_grow_);
    key_states_[key] = state;
}

// Inlined Multitouch::feed from the Android handler (touch-down case at 0xd96d7).
void GameInput::touch(char button, char state, short x, short y, short dx, short dy)
{
    alignas(4) char action[kMouseActionSize];
    action_ctor_(action, button, state, x, y, (char)kPointer);
    vec_push(mouse_inputs_, action, kMouseActionSize, mouse_actions_grow_);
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

// ---------------------------------------------------------------------------
// Game actions
// ---------------------------------------------------------------------------
void GameInput::set_movement_key(SDL_Keycode sym, bool down)
{
    size_t opt = 0;
    switch (sym) {
    case SDLK_w: opt = off::opt_keyUp; break;
    case SDLK_s: opt = off::opt_keyDown; break;
    case SDLK_a: opt = off::opt_keyLeft; break;
    case SDLK_d: opt = off::opt_keyRight; break;
    case SDLK_SPACE: opt = off::opt_keyJump; break;
    case SDLK_LSHIFT: case SDLK_RSHIFT: opt = off::opt_keySneak; break;
    default: return;
    }
    feed_key(option_key(opt), down);
}

// Release everything we hold, e.g. when a screen opens or focus is lost.
// Key-ups that arrive while a screen is open never reach the player, so the
// move input is reset directly as well.
void GameInput::release_held_keys()
{
    for (size_t opt : {off::opt_keyUp, off::opt_keyDown, off::opt_keyLeft, off::opt_keyRight,
                       off::opt_keyJump, off::opt_keySneak, off::opt_keyDestroy, off::opt_keyUse}) {
        int k = option_key(opt);
        if (k > 0 && k < 256 && key_states_[k]) feed_key(k, false);
    }
    destroy_held_ = use_held_ = false;
    if (void *p = player())
        if (void *move = *field<void *>(p, off::player_moveInput))
            GameLib::vcall<void>(move, off::vt_move_releaseAllKeys);
}

// Q: drop one item, Ctrl+Q: the whole stack. In creative the hotbar links
// into the infinite creative inventory, so drop a copy and change nothing.
void GameInput::drop_selected(bool whole_stack)
{
    void *inv = *field<void *>(player(), off::player_inventory);
    int slot = *field<int>(inv, off::inv_selected);
    auto *item = static_cast<int *>(get_selected_(inv)); // ItemInstance: count is the first int
    if (!item || *item <= 0) return;
    bool creative = is_creative_(app_);
    if (whole_stack && !creative) {
        drop_slot_(inv, slot, false, false); // what Gui does for the touch drop gesture
        return;
    }
    alignas(8) unsigned char copy[128];
    item_copy_(copy, item);
    *reinterpret_cast<int *>(copy) = whole_stack ? 64 : 1;
    player_drop_(player(), copy, false);
    if (!creative && --*item <= 0) clear_slot_(inv, slot);
}

void GameInput::handle_game_key(const SDL_KeyboardEvent &k)
{
    bool down = k.type == SDL_KEYDOWN;
    SDL_Keycode sym = k.keysym.sym;

    // Keys that work everywhere
    if (down && !k.repeat) {
        if (sym == SDLK_F3) { show_debug_ = !show_debug_; return; }
        if (sym == SDLK_F2) { want_screenshot_ = true; return; }
        if (sym == SDLK_F1) { app_[off::mc_hideGui] ^= 1; return; }
    }
    // Esc = Android back button: App::handleBack(bool isDown)
    if (sym == SDLK_ESCAPE) {
        if (!k.repeat) GameLib::vcall<bool, bool>(app_, off::vt_handleBack, down);
        return;
    }
    // E: open the inventory in game, close any screen otherwise (like Esc)
    if (sym == SDLK_e && !touch_mode_) {
        if (!down || k.repeat) return;
        if (in_game()) {
            set_screen_(app_ + off::mc_screenChooser, off::screen_inventory);
        } else if (screen()) {
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, true);
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, false);
        }
        return;
    }
    if (!in_game() || touch_mode_) return;

    if (k.repeat) return;
    set_movement_key(sym, down);
    if (!down) return;
    if (sym >= SDLK_1 && sym <= SDLK_9) {
        int slot = sym - SDLK_1;
        int usable = *field<int>(app_ + off::mc_gui, off::gui_numSlots) - 1; // last one is "..."
        if (slot < usable) select_slot_(*field<void *>(player(), off::player_inventory), slot);
    } else if (sym == SDLK_q) {
        drop_selected((k.keysym.mod & KMOD_CTRL) != 0);
    }
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------
void GameInput::handle(const SDL_Event &e, float sx, float sy)
{
    switch (e.type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        handle_game_key(e.key);
        break;

    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
        bool down = e.type == SDL_MOUSEBUTTONDOWN;
        short x = (short)(e.button.x * sx), y = (short)(e.button.y * sy);
        if (!touch_mode_ && in_game()) {
            if (!grabbed_) { // e.g. after focus loss: a click grabs again
                if (down) grab_mouse_(app_);
                break;
            }
            // Left = destroy key, right = use key; tickInput does the rest
            // (handleBuildAction on press, continuous breaking while held).
            if (e.button.button == SDL_BUTTON_LEFT) {
                destroy_held_ = down;
                feed_key(option_key(off::opt_keyDestroy), down);
            } else if (e.button.button == SDL_BUTTON_RIGHT) {
                use_held_ = down;
                next_use_repeat_ = SDL_GetTicks() + kUseRepeatMs;
                feed_key(option_key(off::opt_keyUse), down);
            }
            break;
        }
        char state = down ? kDown : kUp;
        if (e.button.button == SDL_BUTTON_LEFT) {
            mouse_feed_(kActionLeft, state, x, y, 0, 0);
            if (touch_mode_) {
                left_down_ = down;
                touch(kActionLeft, state, x, y, 0, 0);
            }
        } else if (e.button.button == SDL_BUTTON_RIGHT) {
            mouse_feed_(kActionRight, state, x, y, 0, 0);
        }
        break;
    }

    case SDL_MOUSEMOTION: {
        if (!touch_mode_ && grabbed_) {
            look_dx_ += e.motion.xrel;
            look_dy_ += e.motion.yrel;
            break;
        }
        short x = (short)(e.motion.x * sx), y = (short)(e.motion.y * sy);
        short dx = (short)(e.motion.xrel * sx), dy = (short)(e.motion.yrel * sy);
        mouse_feed_(kActionMove, 0, x, y, dx, dy);
        if (touch_mode_ && left_down_) touch(kActionMove, 0, x, y, dx, dy);
        break;
    }

    case SDL_MOUSEWHEEL:
        // Minecraft::tickInput: wheel event -> Inventory::selectSlot(sel - dy)
        if (in_game() && e.wheel.y != 0) {
            int y = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
            mouse_feed_(kActionWheel, 0, 0, 0, 0, (short)(y > 0 ? 1 : -1));
        }
        break;

    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            focused_ = false;
            if (!touch_mode_) release_held_keys();
        } else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
            focused_ = true;
        }
        break;
    }
}

void GameInput::frame(SDL_Window *)
{
    if (touch_mode_) return;
    bool ig = in_game();

    // Leaving the game (screen opened): drop held keys. Coming back: re-press
    // movement keys that are still physically held.
    if (was_in_game_ && !ig) release_held_keys();
    if (!was_in_game_ && ig) {
        const Uint8 *ks = SDL_GetKeyboardState(nullptr);
        for (SDL_Keycode sym : {SDLK_w, SDLK_a, SDLK_s, SDLK_d, SDLK_SPACE, SDLK_LSHIFT})
            if (ks[SDL_GetScancodeFromKey(sym)]) set_movement_key(sym, true);
    }
    was_in_game_ = ig;

    // Holding right: place/use again every few ticks.
    if (ig && use_held_ && SDL_TICKS_PASSED(SDL_GetTicks(), next_use_repeat_)) {
        feed_key(option_key(off::opt_keyUse), true);
        next_use_repeat_ = SDL_GetTicks() + kUseRepeatMs;
    }

    // Capture the cursor while playing (the game grabs on setScreen(null)).
    bool want = ig && focused_ && *field<bool>(app_, off::mc_mouseGrabbed);
    if (want != grabbed_) {
        SDL_SetRelativeMouseMode(want ? SDL_TRUE : SDL_FALSE);
        grabbed_ = want;
        look_dx_ = look_dy_ = 0;
    }

    // Mouse-look, PC Java formula: f = s*0.6+0.2; turn(dx*f^3*8, dy*f^3*8),
    // and Entity::turn multiplies by 0.15 (0.15 degrees/pixel at s = 0.5).
    if (grabbed_ && (look_dx_ || look_dy_)) {
        unsigned char *opts = app_ + off::mc_options;
        float f = *field<float>(opts, off::opt_sensitivity) * 0.6f + 0.2f;
        float k = f * f * f * 8.0f;
        float dy = look_dy_ * k * (*field<bool>(opts, off::opt_invertMouse) ? 1.0f : -1.0f);
        GameLib::vcall<void, float, float>(player(), off::vt_entity_turn, look_dx_ * k, dy);
    }
    look_dx_ = look_dy_ = 0;
}
