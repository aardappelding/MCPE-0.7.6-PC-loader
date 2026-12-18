#include "input.h"

#include "hook.h"
#include "menu_scroll.h"
#include "settings.h"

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

// KeyboardInput gets a copy of its vtable with tick() wrapped: the game's
// version never sets the fly up/down flags (only the touch D-pad does), so
// while flying Space rises and Shift sinks, like PC, without sneaking.
uintptr_t g_kb_vtable[off::KeyboardInput_vtable_slots];
void (*g_kb_tick)(void *, void *) = nullptr;

void kb_tick(unsigned char *self, unsigned char *player)
{
    g_kb_tick(self, player);
    const unsigned char *key = self + off::kbd_keys;
    bool flying = player && player[off::player_flying];
    self[off::move_flyUp] = flying && key[4];
    self[off::move_flyDown] = flying && key[5];
    if (flying && key[5]) { // undo the sneak slowdown and crouch
        self[off::move_sneaking] = 0;
        *reinterpret_cast<float *>(self + off::move_za) = (key[0] ? 1.0f : 0.0f) - (key[1] ? 1.0f : 0.0f);
        *reinterpret_cast<float *>(self + off::move_xa) = (key[2] ? 1.0f : 0.0f) - (key[3] ? 1.0f : 0.0f);
    }
}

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
    if (!g_kb_tick) {
        auto *orig = reinterpret_cast<uintptr_t *>(*reinterpret_cast<uintptr_t *>(move));
        memcpy(g_kb_vtable, orig, sizeof g_kb_vtable);
        g_kb_tick = reinterpret_cast<void (*)(void *, void *)>(orig[off::vt_move_tick / 4]);
        g_kb_vtable[off::vt_move_tick / 4] = reinterpret_cast<uintptr_t>(kb_tick);
    }
    *reinterpret_cast<uintptr_t *>(move) = reinterpret_cast<uintptr_t>(g_kb_vtable);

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
    LOAD(mc_set_screen_, "_ZN9Minecraft9setScreenEP6Screen");
    LOAD(touch_inventory_ctor_, "_ZN5Touch26IngameBlockSelectionScreenC1Ev");
    LOAD(op_new_, "_Znwj");
    LOAD(text_inputs_grow_, "_ZNSt6vectorI17KeyboardTextInputSaIS0_EE19_M_emplace_back_auxIIS0_EEEvDpOT_");
    LOAD(text_inputs_, "_ZN8Keyboard10_inputTextE");
    string_ctor_ = game.fn<void (*)(void *, const char *, const void *)>(off::string_ctor);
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
        (void *)is_creative_, (void *)mc_set_screen_, (void *)touch_inventory_ctor_, (void *)op_new_,
        (void *)text_inputs_grow_, text_inputs_,
        mouse_inputs_, key_inputs_, key_states_, pointers_, was_pressed_, was_pressed_this_, was_released_,
        was_released_this_,
    };
    for (void *p : all)
        if (!p) return false;

    for (const char *vt : {"_ZTV26IngameBlockSelectionScreen", "_ZTVN5Touch26IngameBlockSelectionScreenE",
                           "_ZTV15WorkbenchScreen", "_ZTV18PaneCraftingScreen", "_ZTV17StonecutterScreen",
                           "_ZTV11ChestScreen", "_ZTV13FurnaceScreen", "_ZTV11ArmorScreen"})
        if (void *p = S(vt)) container_vtables_.push_back(reinterpret_cast<uintptr_t>(p) + 8);
    if (void *p = S("_ZTV10ChatScreen")) chat_vtable_ = reinterpret_cast<uintptr_t>(p) + 8;

    if (!touch_mode_) {
        static const struct { const char *name; size_t off; } keys[] = {
            {"up", off::opt_keyUp}, {"left", off::opt_keyLeft}, {"down", off::opt_keyDown},
            {"right", off::opt_keyRight}, {"jump", off::opt_keyJump}, {"sneak", off::opt_keySneak},
            {"destroy", off::opt_keyDestroy}, {"use", off::opt_keyUse}, {"craft", off::opt_keyCraft},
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
// The game's key for a movement action (its Options hold Android key codes)
static size_t movement_option(settings::Action a)
{
    switch (a) {
    case settings::Forward: return off::opt_keyUp;
    case settings::Back: return off::opt_keyDown;
    case settings::Left: return off::opt_keyLeft;
    case settings::Right: return off::opt_keyRight;
    case settings::Jump: return off::opt_keyJump;
    case settings::Sneak: return off::opt_keySneak;
    default: return 0;
    }
}

bool GameInput::flying() const
{
    auto *p = static_cast<unsigned char *>(player());
    return p && p[off::player_flying];
}

void GameInput::set_movement_key(SDL_Scancode sc, bool down)
{
    settings::Action a = settings::action_for(sc);
    size_t opt = movement_option(a);
    if (!opt) return;
    if (a == settings::Sneak && settings::get().toggle_sneak && !flying()) {
        if (!down) return; // toggle on press (flying: hold Shift to sink, as before)
        sneak_toggled_ = !sneak_toggled_;
        feed_key(option_key(opt), sneak_toggled_);
        return;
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

// The touch inventory: in non-touch mode ScreenId 6 gives the old Xperia
// Play screen, which has no Craft button.
void GameInput::open_inventory()
{
    void *s = op_new_(off::TouchInventoryScreen_size);
    touch_inventory_ctor_(s);
    mc_set_screen_(app_, s);
}

bool GameInput::screen_is_container() const
{
    void *s = screen();
    if (!s) return false;
    uintptr_t vt = *static_cast<uintptr_t *>(s);
    for (uintptr_t c : container_vtables_)
        if (vt == c) return true;
    return false;
}

// Like MainActivity.nativeTypeCharacter: one KeyboardTextInput{text, false}
// per character into Keyboard::_inputText; the open screen's TextBox reads it.
void GameInput::type_text(const char *utf8)
{
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(utf8); *p;) {
        int n = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 1;
        char ch[5] = {};
        for (int i = 0; i < n && p[i]; i++) ch[i] = (char)p[i];
        p += strlen(ch) ? strlen(ch) : 1;
        alignas(4) unsigned char input[8] = {}; // { std::string text; bool replaceLast; }
        char alloc = 0;
        string_ctor_(input, ch, &alloc);
        // moved into the vector (gnustl COW string: the pointer is the string)
        vec_push(text_inputs_, input, sizeof input, text_inputs_grow_);
    }
}

void GameInput::handle_game_key(const SDL_KeyboardEvent &k)
{
    bool down = k.type == SDL_KEYDOWN;
    SDL_Keycode sym = k.keysym.sym;
    SDL_Scancode sc = k.keysym.scancode;
    using settings::action_for;

    // Options > Controls > Key Bindings waits for a key
    if (settings::capturing() != settings::ActionCount) {
        if (down && !k.repeat) {
            settings::finish_capture(sym == SDLK_ESCAPE ? SDL_SCANCODE_UNKNOWN : sc);
            swallow_text_frames_ = 2;
            swallow_key_up_ = sc; // the game acts on Esc when it is released
        }
        return;
    }
    if (!down && sc == swallow_key_up_) {
        swallow_key_up_ = SDL_SCANCODE_UNKNOWN;
        return;
    }

    // Keys that work everywhere
    if (down && !k.repeat) {
        if (sym == SDLK_F3) { show_debug_ = !show_debug_; return; }
        if (sym == SDLK_F2) { want_screenshot_ = true; return; }
        if (sym == SDLK_F1) { app_[off::mc_hideGui] ^= 1; return; }
        if (sym == SDLK_F11 && window_) {
            bool full = SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN;
            SDL_SetWindowFullscreen(window_, full ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            return;
        }
    }
    // Esc = Android back button: App::handleBack(bool isDown)
    if (sym == SDLK_ESCAPE) {
        if (!k.repeat) GameLib::vcall<bool, bool>(app_, off::vt_handleBack, down);
        return;
    }
    if (touch_mode_) return;

    // Text editing keys go to the open screen (TextBox, chat)
    if (screen() && (sym == SDLK_BACKSPACE || sym == SDLK_RETURN || sym == SDLK_KP_ENTER)) {
        int key = sym == SDLK_BACKSPACE ? off::key_backspace : off::key_enter;
        if (down) feed_key(key, true); // repeats too, for holding backspace
        else feed_key(key, false);
        // Like PC: Enter sends and closes the chat (MCPE keeps it open)
        if (down && key == off::key_enter && *static_cast<uintptr_t *>(screen()) == chat_vtable_)
            close_chat_at_ = SDL_GetTicks() + 150; // screens read keys once per 50 ms tick
        return;
    }
    // E: open the inventory in game; close inventory/container screens
    // (other screens may have a text box that wants the letter)
    if (action_for(sc) == settings::Inventory) {
        if (!down || k.repeat) return;
        if (in_game()) {
            open_inventory();
            swallow_text_frames_ = 2;
        } else if (screen_is_container()) {
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, true);
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, false);
            swallow_text_frames_ = 2;
        }
        return;
    }
    if (!in_game()) return;

    // T: chat; "/": chat starting with "/" (its text event is kept)
    settings::Action act = action_for(sc);
    if (down && !k.repeat && (act == settings::Chat || act == settings::Command)) {
        set_screen_(app_ + off::mc_screenChooser, off::screen_chat);
        if (act == settings::Chat) swallow_text_frames_ = 2;
        return;
    }

    if (k.repeat) return;
    set_movement_key(sc, down);
    if (!down) return;
    if (sym >= SDLK_1 && sym <= SDLK_9) {
        int slot = sym - SDLK_1;
        int usable = *field<int>(app_ + off::mc_gui, off::gui_numSlots) - 1; // last one is "..."
        if (slot < usable) select_slot_(*field<void *>(player(), off::player_inventory), slot);
    } else if (act == settings::Drop) {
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

    case SDL_TEXTINPUT:
        if (!touch_mode_ && screen() && swallow_text_frames_ == 0) type_text(e.text.text);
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
        if (e.wheel.y != 0) {
            int y = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
            if (in_game()) mouse_feed_(kActionWheel, 0, 0, 0, 0, (short)(y > 0 ? 1 : -1));
            else if (screen()) menu_scroll::wheel(y);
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

// Raw Mouse Input on: SDL's relative mode reads unaccelerated motion (X11:
// XInput2 raw events; Wayland: the unaccelerated relative pointer). Off:
// the desktop's pointer speed/acceleration applies (X11: SDL warps the
// cursor and reads normal motion; Wayland: system scale hint).
void GameInput::apply_raw_mouse()
{
    int raw = settings::get().raw_mouse ? 1 : 0;
    if (raw == raw_mouse_) return;
    raw_mouse_ = raw;
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_WARP, raw ? "0" : "1");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, raw ? "0" : "1");
    if (grabbed_) { // the hints are read when relative mode starts
        SDL_SetRelativeMouseMode(SDL_FALSE);
        SDL_SetRelativeMouseMode(SDL_TRUE);
    }
}

void GameInput::frame(SDL_Window *window)
{
    window_ = window;
    if (touch_mode_) return;
    if (swallow_text_frames_ > 0) swallow_text_frames_--;
    if (close_chat_at_ && SDL_TICKS_PASSED(SDL_GetTicks(), close_chat_at_)) {
        close_chat_at_ = 0;
        if (screen() && *static_cast<uintptr_t *>(screen()) == chat_vtable_) {
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, true);
            GameLib::vcall<bool, bool>(app_, off::vt_handleBack, false);
        }
    }
    bool ig = in_game();

    // Leaving the game (screen opened): drop held keys. Coming back: re-press
    // movement keys that are still physically held.
    if (was_in_game_ && !ig) release_held_keys();
    // (a little later: closing the screen releases the keys again)
    if (!was_in_game_ && ig) repress_at_ = SDL_GetTicks() + 120;
    if (!ig) repress_at_ = 0;
    if (repress_at_ && SDL_TICKS_PASSED(SDL_GetTicks(), repress_at_)) {
        repress_at_ = 0;
        const Uint8 *ks = SDL_GetKeyboardState(nullptr);
        const settings::Settings &s = settings::get();
        for (int a = settings::Forward; a <= settings::Sneak; a++) {
            if (a == settings::Sneak && s.toggle_sneak && !flying()) {
                if (sneak_toggled_) feed_key(option_key(off::opt_keySneak), true);
                continue;
            }
            if (ks[s.keys[a]]) feed_key(option_key(movement_option((settings::Action)a)), true);
        }
    }
    // Toggle sneak does not carry into flying (Shift sinks there)
    if (ig && sneak_toggled_ && (!settings::get().toggle_sneak || flying())) {
        sneak_toggled_ = false;
        feed_key(option_key(off::opt_keySneak), false);
    }
    was_in_game_ = ig;

    // Holding right: place/use again every few ticks.
    if (ig && use_held_ && SDL_TICKS_PASSED(SDL_GetTicks(), next_use_repeat_)) {
        feed_key(option_key(off::opt_keyUse), true);
        next_use_repeat_ = SDL_GetTicks() + kUseRepeatMs;
    }

    // Capture the cursor while playing (the game grabs on setScreen(null)).
    bool want = ig && focused_ && *field<bool>(app_, off::mc_mouseGrabbed);
    apply_raw_mouse();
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
