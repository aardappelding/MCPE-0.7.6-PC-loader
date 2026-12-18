// mcpe-loader: loads the Android x86 libminecraftpe.so on Linux.
//
// Milestone 0 (this file): load every shim, load the game with all symbols
// resolved, and dump the vtables we must match. Next: SDL2 window,
// AppPlatform_linux, construct and drive NinecraftApp.
//
// Usage: mcpe-loader [game_dir]   (default: ./mcpe076, containing
//        lib/x86/libminecraftpe.so and assets/)
#include "elf_patch.h"

#include <cxxabi.h>
#include <dlfcn.h>
#include <link.h>
#include <limits.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {

std::string exe_dir()
{
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return ".";
    buf[n] = 0;
    std::string s(buf);
    return s.substr(0, s.rfind('/'));
}

// Shims, loaded in this order. Their sonames match the game's DT_NEEDED
// entries, so when the game is loaded the dynamic linker reuses them.
const char *const kShims[] = {
    "libc.so", "libm.so", "libdl.so", "libstdc++.so", "libz.so", "liblog.so",
    "libandroid.so", "libEGL.so", "libGLESv1_CM.so", "libOpenSLES.so",
};

std::string demangle(const char *name)
{
    int status = 0;
    char *d = abi::__cxa_demangle(name, nullptr, nullptr, &status);
    std::string out = (status == 0 && d) ? d : name;
    free(d);
    return out;
}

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

// Print the virtual functions in a vtable: [offset_to_top][typeinfo][fn0]...
void dump_vtable(void *game, const char *mangled)
{
    auto *vt = static_cast<uintptr_t *>(dlsym(game, mangled));
    if (!vt) {
        printf("  %s: not found\n", mangled);
        return;
    }
    Dl_info info{};
    dladdr(vt, &info);
    PhdrQuery q{reinterpret_cast<uintptr_t>(info.dli_fbase), {}};
    dl_iterate_phdr(phdr_cb, &q);
    auto in_code = [&](uintptr_t p) {
        for (auto &r : q.exec) if (p >= r.lo && p < r.hi) return true;
        return false;
    };

    printf("\n%s  (file offset 0x%lx)\n", demangle(mangled).c_str(),
           (unsigned long)((uintptr_t)vt - q.base));
    for (int i = 2; i < 2 + 128; i++) {
        uintptr_t fn = vt[i];
        if (!in_code(fn)) break; // reached the next vtable / typeinfo
        Dl_info fi{};
        std::string name = "?";
        if (dladdr(reinterpret_cast<void *>(fn), &fi) && fi.dli_sname) {
            name = demangle(fi.dli_sname);
            if ((uintptr_t)fi.dli_saddr != fn)
                name += " +0x" + std::to_string(fn - (uintptr_t)fi.dli_saddr) + " (nearest, likely pure virtual or local)";
        }
        printf("  [%2d] +0x%02x  0x%06lx  %s\n", i - 2, (i - 2) * 4,
               (unsigned long)(fn - q.base), name.c_str());
    }
}

// Print "module+offset (symbol)" for an address, using only async-signal-tolerant calls.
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
    uintptr_t ebp = uc->uc_mcontext.gregs[REG_EBP];
    dprintf(2, "\n*** signal %d, fault address %p\n", sig, si->si_addr);
    describe_addr("eip", eip);
    // Frame-pointer walk; game code may omit frame pointers, so this can stop early.
    for (int i = 0; i < 16 && ebp && (ebp & 3) == 0; i++) {
        uintptr_t *frame = reinterpret_cast<uintptr_t *>(ebp);
        if (!frame[1]) break;
        describe_addr("ret", frame[1]);
        if (frame[0] <= ebp) break;
        ebp = frame[0];
    }
    _exit(128 + sig);
}

void install_crash_handler()
{
    struct sigaction sa{};
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        sigaction(s, &sa, nullptr);
}

} // namespace

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    install_crash_handler();

    std::string game_dir = argc > 1 ? argv[1] : "mcpe076";
    std::string shim_dir = exe_dir() + "/shims";
    std::string orig_lib = game_dir + "/lib/x86/libminecraftpe.so";
    std::string patched_dir = exe_dir() + "/patched";
    mkdir(patched_dir.c_str(), 0755);
    std::string lib_path = patched_dir + "/libminecraftpe.so";
    if (!patch_android_so(orig_lib, lib_path)) return 1;
    setenv("MCPE_ASSETS", (game_dir + "/assets").c_str(), 0);

    for (const char *s : kShims) {
        std::string p = shim_dir + "/" + s;
        if (!dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL)) {
            fprintf(stderr, "failed to load shim %s: %s\n", p.c_str(), dlerror());
            return 1;
        }
    }
    printf("loaded %zu shims from %s\n", sizeof kShims / sizeof *kShims, shim_dir.c_str());

    // RTLD_DEEPBIND: the game's symbol lookups search its own dependencies
    // (our shims) before the global scope (glibc), so bionic wrappers win.
    void *game = dlopen(lib_path.c_str(), RTLD_NOW | RTLD_DEEPBIND);
    if (!game) {
        fprintf(stderr, "failed to load %s:\n  %s\n", lib_path.c_str(), dlerror());
        return 1;
    }
    printf("loaded %s: all imports resolved\n", lib_path.c_str());

    dump_vtable(game, "_ZTV11AppPlatform");
    dump_vtable(game, "_ZTV19AppPlatform_android");
    dump_vtable(game, "_ZTV3App");
    dump_vtable(game, "_ZTV12NinecraftApp");
    return 0;
}
