// Fix-ups that make an old Android .so loadable by glibc's ld.so.
//
// Old NDK toolchains bracket .init_array / .fini_array with sentinels
// (0xffffffff at the start, 0 at the end). Bionic's linker skips them;
// glibc calls every entry and jumps to 0xffffffff. We rewrite DT_INIT_ARRAY
// / DT_FINI_ARRAY (+SZ) in a copy of the library so they exclude the
// sentinels. The original file is never modified.
#include "elf_patch.h"

#include <elf.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

struct Elf {
    std::vector<unsigned char> d;
    const Elf32_Ehdr *eh() const { return reinterpret_cast<const Elf32_Ehdr *>(d.data()); }
    const Elf32_Phdr *ph(int i) const
    {
        return reinterpret_cast<const Elf32_Phdr *>(d.data() + eh()->e_phoff + i * eh()->e_phentsize);
    }
    // virtual address -> file offset (0 if unmapped)
    size_t off(Elf32_Addr va) const
    {
        for (int i = 0; i < eh()->e_phnum; i++) {
            const Elf32_Phdr *p = ph(i);
            if (p->p_type == PT_LOAD && va >= p->p_vaddr && va < p->p_vaddr + p->p_filesz)
                return p->p_offset + (va - p->p_vaddr);
        }
        return 0;
    }
};

bool is_sentinel(uint32_t v) { return v == 0 || v == 0xffffffffu; }

// Trim sentinels from one array; updates the dynamic entries in place.
int trim_array(Elf &e, Elf32_Dyn *arr, Elf32_Dyn *sz, const char *what)
{
    if (!arr || !sz || sz->d_un.d_val == 0) return 0;
    size_t o = e.off(arr->d_un.d_ptr);
    if (!o) return 0;
    auto *v = reinterpret_cast<uint32_t *>(e.d.data() + o);
    size_t n = sz->d_un.d_val / 4, lo = 0, hi = n;
    while (lo < hi && is_sentinel(v[lo])) lo++;
    while (hi > lo && is_sentinel(v[hi - 1])) hi--;
    if (lo == 0 && hi == n) return 0;
    printf("elf_patch: %s: %zu entries -> %zu (dropped %zu leading, %zu trailing sentinels)\n",
           what, n, hi - lo, lo, n - hi);
    arr->d_un.d_ptr += lo * 4;
    sz->d_un.d_val = (hi - lo) * 4;
    return 1;
}

} // namespace

bool patch_android_so(const std::string &in, const std::string &out)
{
    Elf e;
    {
        std::ifstream f(in, std::ios::binary);
        if (!f) { fprintf(stderr, "elf_patch: cannot read %s\n", in.c_str()); return false; }
        e.d.assign(std::istreambuf_iterator<char>(f), {});
    }
    if (e.d.size() < sizeof(Elf32_Ehdr) || memcmp(e.d.data(), ELFMAG, SELFMAG) != 0 ||
        e.eh()->e_ident[EI_CLASS] != ELFCLASS32 || e.eh()->e_machine != EM_386) {
        fprintf(stderr, "elf_patch: %s is not a 32-bit x86 ELF\n", in.c_str());
        return false;
    }

    Elf32_Dyn *dyn = nullptr;
    for (int i = 0; i < e.eh()->e_phnum; i++)
        if (e.ph(i)->p_type == PT_DYNAMIC)
            dyn = reinterpret_cast<Elf32_Dyn *>(e.d.data() + e.ph(i)->p_offset);
    if (!dyn) { fprintf(stderr, "elf_patch: no PT_DYNAMIC\n"); return false; }

    Elf32_Dyn *ia = nullptr, *ias = nullptr, *fa = nullptr, *fas = nullptr;
    for (Elf32_Dyn *d = dyn; d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
        case DT_INIT_ARRAY: ia = d; break;
        case DT_INIT_ARRAYSZ: ias = d; break;
        case DT_FINI_ARRAY: fa = d; break;
        case DT_FINI_ARRAYSZ: fas = d; break;
        }
    }
    trim_array(e, ia, ias, "init_array");
    trim_array(e, fa, fas, "fini_array");

    // Only rewrite the copy if its content differs.
    {
        std::ifstream old(out, std::ios::binary);
        if (old) {
            std::vector<unsigned char> cur(std::istreambuf_iterator<char>(old), {});
            if (cur == e.d) return true;
        }
    }
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char *>(e.d.data()), (std::streamsize)e.d.size());
    if (!f) { fprintf(stderr, "elf_patch: cannot write %s\n", out.c_str()); return false; }
    printf("elf_patch: wrote %s\n", out.c_str());
    return true;
}
