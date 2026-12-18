// mcpe-loader: runs the Android x86 libminecraftpe.so (MCPE 0.7.6) on Linux.
//
// Usage: mcpe-loader [options] [game_dir]
//   game_dir           folder with lib/x86/libminecraftpe.so and assets/ (default: mcpe076)
//   --dump-vtables     print the AppPlatform/App vtables and exit
//
// Environment:
//   MCPE_DATA=dir          world/options storage (default: ./userdata)
//   MCPE_TOUCH=1           tell the game it has a touchscreen
//   MCPE_SCREENSHOT=N:file write frame N to a PNG (debugging)
//   MCPE_EXIT_AFTER=N      quit after N frames (debugging)
//   MCPE_CLICK=N:x:y[,..]  inject a left click at window coords on frame N (debugging)
#include "elf_patch.h"
#include "game.h"
#include "input.h"
#include "platform.h"
#include "png.h"

#include <SDL.h>
#include <cxxabi.h>
#include <dlfcn.h>
#include <limits.h>
#include <link.h>
#include <signal.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// GameLib
// ---------------------------------------------------------------------------
void *GameLib::sym(const char *name) const
{
    void *p = dlsym(handle, name);
    if (!p) fprintf(stderr, "missing symbol %s\n", name);
    return p;
}

void GameLib::assign_string(void *str_field, const char *s) const
{
    fn<void *(*)(void *, const char *, size_t)>(off::string_assign)(str_field, s, strlen(s));
}

namespace {

// ---------------------------------------------------------------------------
// Utilities
// ---------------------------------------------------------------------------
std::string exe_dir()
{
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return ".";
    buf[n] = 0;
    std::string s(buf);
    return s.substr(0, s.rfind('/'));
}

std::string absolute(const std::string &p)
{
    if (!p.empty() && p[0] == '/') return p;
    char cwd[PATH_MAX];
    return std::string(getcwd(cwd, sizeof cwd) ? cwd : ".") + "/" + p;
}

void mkdirs(const std::string &path)
{
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
}

std::string demangle(const char *name)
{
    int status = 0;
    char *d = abi::__cxa_demangle(name, nullptr, nullptr, &status);
    std::string out = (status == 0 && d) ? d : name;
    free(d);
    return out;
}

// ---------------------------------------------------------------------------
// Crash handler: prints module+offset so addresses can be looked up in Ghidra.
// ---------------------------------------------------------------------------
void describe_addr(const char *label, uintptr_t addr)
{
    Dl_info di{};
    if (dladdr(reinterpret_cast<void *>(addr), &di) && di.dli_fname) {
        dprintf(2, "  %s 0x%08lx  %s+0x%lx", label, (unsigned long)addr, di.dli_fname,
                (unsigned long)(addr - (uintptr_t)di.dli_fbase));
        if (di.dli_sname)
            dprintf(2, "  (%s+0x%lx)", di.dli_sname, (unsigned long)(addr - (uintptr_t)di.dli_saddr));
        dprintf(2, "\n");
    } else {
        dprintf(2, "  %s 0x%08lx  ??\n", label, (unsigned long)addr);
    }
}

void crash_handler(int sig, siginfo_t *si, void *ctx)
{
    auto *uc = static_cast<ucontext_t *>(ctx);
    uintptr_t eip = uc->uc_mcontext.gregs[REG_EIP];
    uintptr_t esp = uc->uc_mcontext.gregs[REG_ESP];
    dprintf(2, "\n*** signal %d, fault address %p\n", sig, si->si_addr);
    describe_addr("eip", eip);
    // Game code has no frame pointers: scan the stack for words that point
    // into code and print them as likely return addresses.
    auto *sp = reinterpret_cast<uintptr_t *>(esp);
    int shown = 0;
    for (int i = 0; i < 2048 && shown < 20; i++) {
        Dl_info di{};
        uintptr_t v = sp[i];
        if (v > 0x10000 && dladdr(reinterpret_cast<void *>(v), &di) && di.dli_sname &&
            v - (uintptr_t)di.dli_saddr < 0x4000 && strstr(di.dli_fname, "libminecraftpe")) {
            describe_addr("stk", v);
            shown++;
        }
    }
    _exit(128 + sig);
}

void install_crash_handler()
{
    struct sigaction sa{};
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    static char altstack[64 * 1024];
    stack_t ss{};
    ss.ss_sp = altstack;
    ss.ss_size = sizeof altstack;
    sigaltstack(&ss, nullptr);
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        sigaction(s, &sa, nullptr);
}

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------
const char *const kShims[] = {
    "libc.so", "libm.so", "libdl.so", "libstdc++.so", "libz.so", "liblog.so",
    "libandroid.so", "libEGL.so", "libGLESv1_CM.so", "libOpenSLES.so",
};

void *g_egl_shim = nullptr;
void *g_sl_shim = nullptr;

bool load_game(const std::string &game_dir, GameLib &game)
{
    std::string shim_dir = exe_dir() + "/shims";
    for (const char *s : kShims) {
        std::string p = shim_dir + "/" + s;
        void *h = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            fprintf(stderr, "failed to load shim %s: %s\n", p.c_str(), dlerror());
            return false;
        }
        if (!strcmp(s, "libEGL.so")) g_egl_shim = h;
        if (!strcmp(s, "libOpenSLES.so")) g_sl_shim = h;
    }

    std::string patched_dir = exe_dir() + "/patched";
    mkdir(patched_dir.c_str(), 0755);
    std::string lib_path = patched_dir + "/libminecraftpe.so";
    if (!patch_android_so(game_dir + "/lib/x86/libminecraftpe.so", lib_path)) return false;

    // RTLD_DEEPBIND: the game's symbol lookups search its own dependencies
    // (our shims) before the global scope (glibc), so bionic wrappers win.
    game.handle = dlopen(lib_path.c_str(), RTLD_NOW | RTLD_DEEPBIND);
    if (!game.handle) {
        fprintf(stderr, "failed to load %s:\n  %s\n", lib_path.c_str(), dlerror());
        return false;
    }
    Dl_info di{};
    dladdr(dlsym(game.handle, "android_main"), &di);
    game.base = reinterpret_cast<uintptr_t>(di.dli_fbase);
    printf("loaded libminecraftpe.so at 0x%08lx\n", (unsigned long)game.base);
    return true;
}

// ---------------------------------------------------------------------------
// --dump-vtables
// ---------------------------------------------------------------------------
struct Range { uintptr_t lo, hi; };
struct PhdrQuery { uintptr_t base; std::vector<Range> exec; };

int phdr_cb(dl_phdr_info *info, size_t, void *data)
{
    auto *q = static_cast<PhdrQuery *>(data);
    if (info->dlpi_addr != q->base) return 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const auto &ph = info->dlpi_phdr[i];
        if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X))
            q->exec.push_back({info->dlpi_addr + ph.p_vaddr, info->dlpi_addr + ph.p_vaddr + ph.p_memsz});
    }
    return 1;
}

void dump_vtable(const GameLib &game, const char *mangled)
{
    auto *vt = static_cast<uintptr_t *>(game.sym(mangled));
    if (!vt) return;
    PhdrQuery q{game.base, {}};
    dl_iterate_phdr(phdr_cb, &q);
    auto in_code = [&](uintptr_t p) {
        for (auto &r : q.exec) if (p >= r.lo && p < r.hi) return true;
        return false;
    };
    printf("\n%s  (file offset 0x%lx)\n", demangle(mangled).c_str(), (unsigned long)((uintptr_t)vt - game.base));
    for (int i = 2; i < 2 + 128; i++) {
        uintptr_t fn = vt[i];
        if (!in_code(fn)) break;
        Dl_info fi{};
        std::string name = "?";
        if (dladdr(reinterpret_cast<void *>(fn), &fi) && fi.dli_sname) {
            name = demangle(fi.dli_sname);
            if ((uintptr_t)fi.dli_saddr != fn)
                name += " +0x" + std::to_string(fn - (uintptr_t)fi.dli_saddr) + " (nearest)";
        }
        printf("  [%2d] +0x%02x  0x%06lx  %s\n", i - 2, (i - 2) * 4, (unsigned long)(fn - game.base), name.c_str());
    }
}

// ---------------------------------------------------------------------------
// Window, frame hook
// ---------------------------------------------------------------------------
SDL_Window *g_window = nullptr;
long g_frame = 0;
long g_shot_frame = -1;
std::string g_shot_path;

void on_swap()
{
    g_frame++;
    if (g_frame == g_shot_frame) {
        int w, h;
        SDL_GL_GetDrawableSize(g_window, &w, &h);
        auto read_pixels = reinterpret_cast<void (*)(int, int, int, int, unsigned, unsigned, void *)>(
            SDL_GL_GetProcAddress("glReadPixels"));
        std::vector<unsigned char> px((size_t)w * h * 4);
        read_pixels(0, 0, w, h, 0x1908 /*GL_RGBA*/, 0x1401 /*GL_UNSIGNED_BYTE*/, px.data());
        if (png_write(g_shot_path, w, h, px.data(), true))
            printf("screenshot: frame %ld -> %s\n", g_frame, g_shot_path.c_str());
    }
    SDL_GL_SwapWindow(g_window);
}

void set_egl_window(int w, int h)
{
    auto fn = reinterpret_cast<void (*)(int, int, void (*)())>(dlsym(g_egl_shim, "mcpe_egl_set_window"));
    if (fn) fn(w, h, on_swap);
}

// ---------------------------------------------------------------------------
// Audio: the OpenSL shim mixes, SDL plays.
// ---------------------------------------------------------------------------
void (*g_sl_mix)(float *, int, int) = nullptr;
void (*g_sl_pump)() = nullptr;
int g_audio_rate = 44100;

void audio_callback(void *, Uint8 *stream, int len)
{
    g_sl_mix(reinterpret_cast<float *>(stream), len / (int)(2 * sizeof(float)), g_audio_rate);
}

void init_audio()
{
    g_sl_mix = reinterpret_cast<decltype(g_sl_mix)>(dlsym(g_sl_shim, "mcpe_sl_mix"));
    g_sl_pump = reinterpret_cast<decltype(g_sl_pump)>(dlsym(g_sl_shim, "mcpe_sl_pump"));
    auto set_null = reinterpret_cast<void (*)(int)>(dlsym(g_sl_shim, "mcpe_sl_set_null_output"));
    SDL_AudioSpec want{}, have{};
    want.freq = 44100;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_callback;
    SDL_AudioDeviceID dev = 0;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
        dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!dev) {
        fprintf(stderr, "audio: no device (%s); running silent\n", SDL_GetError());
        set_null(1);
        return;
    }
    g_audio_rate = have.freq;
    printf("audio: %d Hz stereo\n", have.freq);
    SDL_PauseAudioDevice(dev, 0);
}

} // namespace

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    install_crash_handler();

    bool dump = false;
    std::string game_dir = "mcpe076";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dump-vtables")) dump = true;
        else game_dir = argv[i];
    }
    game_dir = absolute(game_dir);
    std::string assets = game_dir + "/assets";
    setenv("MCPE_ASSETS", assets.c_str(), 0);

    GameLib game;
    if (!load_game(game_dir, game)) return 1;
    if (dump) {
        for (const char *v : {"_ZTV11AppPlatform", "_ZTV19AppPlatform_android", "_ZTV3App", "_ZTV12NinecraftApp"})
            dump_vtable(game, v);
        return 0;
    }

    if (const char *s = getenv("MCPE_SCREENSHOT")) {
        g_shot_frame = atol(s);
        const char *c = strchr(s, ':');
        g_shot_path = c ? c + 1 : "screenshot.png";
    }
    long exit_after = getenv("MCPE_EXIT_AFTER") ? atol(getenv("MCPE_EXIT_AFTER")) : -1;

    // ---- window + GL context (desktop GL 2.1 compatibility ~ GLES 1.x) ----
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    int win_w = 854, win_h = 480;
    g_window = SDL_CreateWindow("Minecraft PE 0.7.6", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!g_window || !SDL_GL_CreateContext(g_window)) {
        fprintf(stderr, "window/GL context: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    SDL_GL_GetDrawableSize(g_window, &win_w, &win_h);
    printf("GL: %s\n", reinterpret_cast<const char *(*)(unsigned)>(SDL_GL_GetProcAddress("glGetString"))(0x1F02));
    set_egl_window(win_w, win_h);

    init_audio();

    // ---- platform ----
    LinuxPlatform *platform = create_platform(game, assets);
    if (!platform) return 1;
    platform->width = win_w;
    platform->height = win_h;
    platform->touchscreen = getenv("MCPE_TOUCH") && atoi(getenv("MCPE_TOUCH"));

    // ---- NinecraftApp, set up the way android_main does ----
    auto op_new = reinterpret_cast<void *(*)(size_t)>(game.sym("_Znwj"));
    auto ctor = reinterpret_cast<void (*)(void *)>(game.sym("_ZN12NinecraftAppC1Ev"));
    if (!op_new || !ctor) return 1;
    auto *app = static_cast<unsigned char *>(op_new(off::NinecraftApp_size));
    ctor(app);

    std::string data_dir = absolute(getenv("MCPE_DATA") ? getenv("MCPE_DATA") : "userdata");
    mkdirs(data_dir);
    game.assign_string(app + off::Minecraft_externalStoragePath, data_dir.c_str());
    game.assign_string(app + off::Minecraft_externalCacheStoragePath, data_dir.c_str());

    static int fake_egl; // non-null handles; the EGL shim ignores them
    *reinterpret_cast<void **>(app + off::App_ctx_display) = &fake_egl;
    *reinterpret_cast<void **>(app + off::App_ctx_context) = &fake_egl;
    *reinterpret_cast<void **>(app + off::App_ctx_surface) = &fake_egl;
    *reinterpret_cast<void **>(app + off::App_ctx_platform) = platform;
    app[off::App_ctx_doRender] = 1;

    printf("NinecraftApp::init()\n");
    GameLib::vcall<void>(app, off::vt_init);
    app[off::App_inited] = 1;
    GameLib::vcall<void, int, int>(app, off::vt_setSize, win_w, win_h);
    printf("entering main loop (data: %s)\n", data_dir.c_str());

    GameInput input;
    if (!input.init(game, app)) {
        fprintf(stderr, "input: missing game symbols\n");
        return 1;
    }

    // ---- scripted clicks for automated testing ----
    struct Click { long frame; int x, y; };
    std::vector<Click> clicks;
    if (const char *s = getenv("MCPE_CLICK")) {
        for (const char *p = s; p && *p;) {
            Click c{};
            if (sscanf(p, "%ld:%d:%d", &c.frame, &c.x, &c.y) == 3) clicks.push_back(c);
            p = strchr(p, ',');
            if (p) p++;
        }
    }
    auto push_click = [](int x, int y, bool down) {
        SDL_Event ev{};
        ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.state = down ? SDL_PRESSED : SDL_RELEASED;
        ev.button.x = x;
        ev.button.y = y;
        SDL_PushEvent(&ev);
    };

    // ---- main loop ----
    bool running = true;
    while (running) {
        for (const Click &c : clicks) {
            if (g_frame == c.frame) push_click(c.x, c.y, true);
            if (g_frame == c.frame + 2) push_click(c.x, c.y, false);
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = false; break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    SDL_GL_GetDrawableSize(g_window, &win_w, &win_h);
                    platform->width = win_w;
                    platform->height = win_h;
                    set_egl_window(win_w, win_h);
                    GameLib::vcall<void, int, int>(app, off::vt_setSize, win_w, win_h);
                }
                break;
            default: {
                int ww, wh;
                SDL_GetWindowSize(g_window, &ww, &wh);
                input.handle(e, ww ? (float)win_w / ww : 1.0f, wh ? (float)win_h / wh : 1.0f);
            }
            }
        }
        GameLib::vcall<void>(app, off::vt_update); // renders and calls eglSwapBuffers
        g_sl_pump();                               // finished-sound callbacks
        if (GameLib::vcall<bool>(app, off::vt_wantToQuit) || platform->want_finish) running = false;
        if (exit_after >= 0 && g_frame >= exit_after) running = false;
    }

    printf("exiting after %ld frames\n", g_frame);
    // The game's teardown is not exercised yet; skip destructors for now.
    SDL_Quit();
    _exit(0);
}
