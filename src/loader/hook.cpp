#include "hook.h"

#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

namespace {
bool make_writable(uintptr_t addr, size_t size, bool exec)
{
    long page = sysconf(_SC_PAGESIZE);
    uintptr_t start = addr & ~(uintptr_t)(page - 1);
    size_t len = (addr + size - start + page - 1) & ~(size_t)(page - 1);
    int prot = PROT_READ | PROT_WRITE | (exec ? PROT_EXEC : 0);
    if (mprotect(reinterpret_cast<void *>(start), len, prot) != 0) {
        perror("hook: mprotect");
        return false;
    }
    return true;
}

void write_jmp(unsigned char *at, uintptr_t to)
{
    int32_t rel = (int32_t)(to - (reinterpret_cast<uintptr_t>(at) + 5));
    at[0] = 0xe9;
    memcpy(at + 1, &rel, 4);
}
} // namespace

void *hook_trampoline(uintptr_t target, size_t prologue_len, void *replacement, int pc_thunk_call_at)
{
    if (prologue_len < 5) return nullptr;
    void *stub = mmap(nullptr, 64, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stub == MAP_FAILED) {
        perror("hook: mmap");
        return nullptr;
    }
    auto *code = static_cast<unsigned char *>(stub);
    memcpy(code, reinterpret_cast<void *>(target), prologue_len);
    if (pc_thunk_call_at >= 0) { // call thunk -> mov $return_address, %reg
        const unsigned char *call = reinterpret_cast<const unsigned char *>(target) + pc_thunk_call_at;
        int32_t rel;
        memcpy(&rel, call + 1, 4);
        const unsigned char *thunk = call + 5 + rel;
        while (*thunk == 0x90) thunk++; // the game's thunks sit behind nop padding
        // expect mov (%esp),%reg; ret: 8b <modrm reg,rm=100> 24 c3
        if (call[0] != 0xe8 || thunk[0] != 0x8b || (thunk[1] & 0xc7) != 0x04 || thunk[2] != 0x24 || thunk[3] != 0xc3) {
            fprintf(stderr, "hook: no pc thunk call at %#x+%d\n", (unsigned)target, pc_thunk_call_at);
            munmap(stub, 64);
            return nullptr;
        }
        uint32_t ret = (uint32_t)(target + pc_thunk_call_at + 5);
        code[pc_thunk_call_at] = (unsigned char)(0xb8 + ((thunk[1] >> 3) & 7));
        memcpy(code + pc_thunk_call_at + 1, &ret, 4);
    }
    write_jmp(code + prologue_len, target + prologue_len);
    if (!hook_replace(target, replacement)) return nullptr;
    return stub;
}

void *hook_vtable(void *vtable_symbol, size_t slot_offset, void *replacement)
{
    auto slot = reinterpret_cast<uintptr_t>(vtable_symbol) + 8 + slot_offset;
    if (!make_writable(slot, sizeof(void *), false)) return nullptr;
    void *old = *reinterpret_cast<void **>(slot);
    *reinterpret_cast<void **>(slot) = replacement;
    return old;
}

bool hook_replace(uintptr_t target, void *replacement)
{
    long page = sysconf(_SC_PAGESIZE);
    uintptr_t start = target & ~(uintptr_t)(page - 1);
    size_t len = (target + 5 - start + page - 1) & ~(size_t)(page - 1);
    if (mprotect(reinterpret_cast<void *>(start), len, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        perror("hook: mprotect");
        return false;
    }
    unsigned char jmp[5] = {0xe9};
    int32_t rel = (int32_t)(reinterpret_cast<uintptr_t>(replacement) - (target + 5));
    memcpy(jmp + 1, &rel, 4);
    memcpy(reinterpret_cast<void *>(target), jmp, 5);
    mprotect(reinterpret_cast<void *>(start), len, PROT_READ | PROT_EXEC);
    __builtin___clear_cache(reinterpret_cast<char *>(target), reinterpret_cast<char *>(target + 5));
    return true;
}
