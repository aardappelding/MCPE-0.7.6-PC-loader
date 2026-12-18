#include "hook.h"

#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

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
