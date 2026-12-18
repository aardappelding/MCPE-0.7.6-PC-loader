/*
 * libc.so shim: makes glibc look like Android's bionic libc (i386, 2013 era)
 * to libminecraftpe.so.
 *
 * Only symbols that differ between bionic and glibc are defined here.
 * Everything else the game imports falls through to the real glibc.
 *
 * Rules:
 *  - Exported wrappers are declared with BIONIC(), which gives them the
 *    bionic symbol name via an asm label (b_foo is exported as "foo").
 *  - Inside this file, never call a wrapped function by name; use REAL(foo)
 *    to get glibc's version via dlsym on libc.so.6.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <wchar.h>

#define EXPORT __attribute__((visibility("default")))
#define BIONIC(ret, name, params) \
    EXPORT ret b_##name params __asm__(#name); \
    EXPORT ret b_##name params

#define LOG(...) dprintf(2, "[libc-shim] " __VA_ARGS__)

/* ------------------------------------------------------------------ */
/* Access to the real glibc functions                                  */
/* ------------------------------------------------------------------ */
static void *real_sym(const char *name)
{
    static void *libc6;
    if (!libc6)
        libc6 = dlopen("libc.so.6", RTLD_NOW | RTLD_NOLOAD);
    void *p = libc6 ? dlsym(libc6, name) : NULL;
    if (!p) {
        LOG("cannot resolve real %s\n", name);
        abort();
    }
    return p;
}
#define REAL(name) \
    static __typeof__(&name) real_##name; \
    if (!real_##name) real_##name = (__typeof__(&name))real_sym(#name)

/* ------------------------------------------------------------------ */
/* errno, signal, stack protector                                      */
/* ------------------------------------------------------------------ */
BIONIC(int *, __errno, (void)) { return __errno_location(); }

typedef void (*sighandler_fn)(int);
BIONIC(sighandler_fn, bsd_signal, (int sig, sighandler_fn handler))
{
    REAL(signal);
    return real_signal(sig, handler);
}

/* glibc on i386 keeps the guard in TLS and does not export this. */
EXPORT uintptr_t __stack_chk_guard = 0x00000aff;

/* ------------------------------------------------------------------ */
/* stdio: bionic's stdin/stdout/stderr are &__sF[0..2]                 */
/* ------------------------------------------------------------------ */
#define BIONIC_FILE_SIZE 84 /* sizeof(struct __sFILE) on bionic x86 */
EXPORT char __sF[3 * BIONIC_FILE_SIZE];

static FILE *F(void *f)
{
    if (f == (void *)&__sF[0]) return stdin;
    if (f == (void *)&__sF[BIONIC_FILE_SIZE]) return stdout;
    if (f == (void *)&__sF[2 * BIONIC_FILE_SIZE]) return stderr;
    return (FILE *)f;
}

BIONIC(int, fclose, (FILE *f)) { REAL(fclose); return real_fclose(F(f)); }
BIONIC(int, fflush, (FILE *f)) { REAL(fflush); return real_fflush(f ? F(f) : NULL); }
BIONIC(char *, fgets, (char *s, int n, FILE *f)) { REAL(fgets); return real_fgets(s, n, F(f)); }
BIONIC(int, fputc, (int c, FILE *f)) { REAL(fputc); return real_fputc(c, F(f)); }
BIONIC(int, fputs, (const char *s, FILE *f)) { REAL(fputs); return real_fputs(s, F(f)); }
BIONIC(size_t, fread, (void *p, size_t sz, size_t n, FILE *f)) { REAL(fread); return real_fread(p, sz, n, F(f)); }
BIONIC(size_t, fwrite, (const void *p, size_t sz, size_t n, FILE *f)) { REAL(fwrite); return real_fwrite(p, sz, n, F(f)); }
BIONIC(int, fseek, (FILE *f, long off, int whence)) { REAL(fseek); return real_fseek(F(f), off, whence); }
BIONIC(long, ftell, (FILE *f)) { REAL(ftell); return real_ftell(F(f)); }
BIONIC(int, getc, (FILE *f)) { REAL(getc); return real_getc(F(f)); }
BIONIC(int, putc, (int c, FILE *f)) { REAL(putc); return real_putc(c, F(f)); }
BIONIC(int, ungetc, (int c, FILE *f)) { REAL(ungetc); return real_ungetc(c, F(f)); }
BIONIC(int, setvbuf, (FILE *f, char *buf, int mode, size_t sz)) { REAL(setvbuf); return real_setvbuf(F(f), buf, mode, sz); }
BIONIC(wint_t, getwc, (FILE *f)) { REAL(getwc); return real_getwc(F(f)); }
BIONIC(wint_t, putwc, (wchar_t c, FILE *f)) { REAL(putwc); return real_putwc(c, F(f)); }
BIONIC(wint_t, ungetwc, (wint_t c, FILE *f)) { REAL(ungetwc); return real_ungetwc(c, F(f)); }

BIONIC(int, fprintf, (FILE *f, const char *fmt, ...))
{
    REAL(vfprintf);
    va_list ap;
    va_start(ap, fmt);
    int r = real_vfprintf(F(f), fmt, ap);
    va_end(ap);
    return r;
}

BIONIC(int, fscanf, (FILE *f, const char *fmt, ...))
{
    REAL(vfscanf);
    va_list ap;
    va_start(ap, fmt);
    int r = real_vfscanf(F(f), fmt, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ */
/* ctype: BSD-style tables used by bionic's inline isxxx() macros      */
/* ------------------------------------------------------------------ */
#define B_U 0x01
#define B_L 0x02
#define B_N 0x04
#define B_S 0x08
#define B_P 0x10
#define B_C 0x20
#define B_X 0x40
#define B_B 0x80

static char ctype_table[1 + 256];
static short tolower_table[1 + 256];
EXPORT const char *_ctype_ = ctype_table;
EXPORT const short *_tolower_tab_ = tolower_table;

static void init_ctype(void)
{
    tolower_table[0] = -1; /* EOF */
    for (int c = 0; c < 256; c++) {
        char fl = 0;
        if (c < 128) {
            if (c >= 'A' && c <= 'Z') fl |= B_U;
            if (c >= 'a' && c <= 'z') fl |= B_L;
            if (c >= '0' && c <= '9') fl |= B_N;
            if (c == ' ' || (c >= '\t' && c <= '\r')) fl |= B_S;
            if (c > ' ' && c < 127 && !(fl & (B_U | B_L | B_N))) fl |= B_P;
            if (c < ' ' || c == 127) fl |= B_C;
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) fl |= B_X;
            if (c == ' ') fl |= B_B;
        }
        ctype_table[1 + c] = fl;
        tolower_table[1 + c] = (c >= 'A' && c <= 'Z') ? c + 32 : c;
    }
}

/* ------------------------------------------------------------------ */
/* pthread: bionic mutex/cond are 4 bytes, glibc's are 24/48 bytes.    */
/* We store a pointer to a heap-allocated glibc object in the 4 bytes. */
/* ------------------------------------------------------------------ */
typedef struct { volatile intptr_t v; } bmutex_t;
typedef struct { volatile intptr_t v; } bcond_t;
typedef struct { pthread_attr_t *p; } battr_t; /* bionic attr is 24 bytes; we use the first 4 */
typedef long bmutexattr_t;

/* bionic static initializers */
#define BM_INIT_NORMAL     0
#define BM_INIT_RECURSIVE  0x4000
#define BM_INIT_ERRORCHECK 0x8000

static pthread_mutex_t *make_mutex(int type)
{
    REAL(pthread_mutexattr_init);
    REAL(pthread_mutexattr_destroy);
    REAL(pthread_mutex_init);
    pthread_mutex_t *m = malloc(sizeof *m);
    pthread_mutexattr_t a;
    real_pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, type);
    real_pthread_mutex_init(m, &a);
    real_pthread_mutexattr_destroy(&a);
    return m;
}

static pthread_mutex_t *get_mutex(bmutex_t *bm)
{
    intptr_t v = __atomic_load_n(&bm->v, __ATOMIC_ACQUIRE);
    if (v == BM_INIT_NORMAL || v == BM_INIT_RECURSIVE || v == BM_INIT_ERRORCHECK) {
        int type = v == BM_INIT_RECURSIVE ? PTHREAD_MUTEX_RECURSIVE
                 : v == BM_INIT_ERRORCHECK ? PTHREAD_MUTEX_ERRORCHECK
                 : PTHREAD_MUTEX_NORMAL;
        pthread_mutex_t *m = make_mutex(type);
        intptr_t expected = v;
        if (__atomic_compare_exchange_n(&bm->v, &expected, (intptr_t)m, 0,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            v = (intptr_t)m;
        } else { /* another thread won the race */
            REAL(pthread_mutex_destroy);
            real_pthread_mutex_destroy(m);
            free(m);
            v = expected;
        }
    }
    return (pthread_mutex_t *)v;
}

BIONIC(int, pthread_mutexattr_init, (bmutexattr_t *a)) { *a = PTHREAD_MUTEX_NORMAL; return 0; }
BIONIC(int, pthread_mutexattr_destroy, (bmutexattr_t *a)) { *a = 0; return 0; }

BIONIC(int, pthread_mutex_init, (bmutex_t *bm, const bmutexattr_t *a))
{
    int type = a ? (int)(*a & 3) : PTHREAD_MUTEX_NORMAL; /* same values in bionic and glibc */
    bm->v = (intptr_t)make_mutex(type);
    return 0;
}
BIONIC(int, pthread_mutex_destroy, (bmutex_t *bm))
{
    intptr_t v = bm->v;
    if (v != BM_INIT_NORMAL && v != BM_INIT_RECURSIVE && v != BM_INIT_ERRORCHECK) {
        REAL(pthread_mutex_destroy);
        real_pthread_mutex_destroy((pthread_mutex_t *)v);
        free((void *)v);
    }
    bm->v = 0;
    return 0;
}
BIONIC(int, pthread_mutex_lock, (bmutex_t *bm)) { REAL(pthread_mutex_lock); return real_pthread_mutex_lock(get_mutex(bm)); }
BIONIC(int, pthread_mutex_unlock, (bmutex_t *bm)) { REAL(pthread_mutex_unlock); return real_pthread_mutex_unlock(get_mutex(bm)); }

static pthread_cond_t *get_cond(bcond_t *bc)
{
    intptr_t v = __atomic_load_n(&bc->v, __ATOMIC_ACQUIRE);
    if (v == 0) {
        REAL(pthread_cond_init);
        pthread_cond_t *c = malloc(sizeof *c);
        real_pthread_cond_init(c, NULL);
        intptr_t expected = 0;
        if (__atomic_compare_exchange_n(&bc->v, &expected, (intptr_t)c, 0,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            v = (intptr_t)c;
        } else {
            REAL(pthread_cond_destroy);
            real_pthread_cond_destroy(c);
            free(c);
            v = expected;
        }
    }
    return (pthread_cond_t *)v;
}

BIONIC(int, pthread_cond_init, (bcond_t *bc, const void *attr))
{
    REAL(pthread_cond_init);
    pthread_cond_t *c = malloc(sizeof *c);
    real_pthread_cond_init(c, NULL);
    bc->v = (intptr_t)c;
    return 0;
}
BIONIC(int, pthread_cond_destroy, (bcond_t *bc))
{
    if (bc->v) {
        REAL(pthread_cond_destroy);
        real_pthread_cond_destroy((pthread_cond_t *)bc->v);
        free((void *)bc->v);
    }
    bc->v = 0;
    return 0;
}
BIONIC(int, pthread_cond_signal, (bcond_t *bc)) { REAL(pthread_cond_signal); return real_pthread_cond_signal(get_cond(bc)); }
BIONIC(int, pthread_cond_broadcast, (bcond_t *bc)) { REAL(pthread_cond_broadcast); return real_pthread_cond_broadcast(get_cond(bc)); }
BIONIC(int, pthread_cond_wait, (bcond_t *bc, bmutex_t *bm))
{
    REAL(pthread_cond_wait);
    return real_pthread_cond_wait(get_cond(bc), get_mutex(bm));
}
BIONIC(int, pthread_cond_timedwait, (bcond_t *bc, bmutex_t *bm, const struct timespec *abstime))
{
    REAL(pthread_cond_timedwait);
    return real_pthread_cond_timedwait(get_cond(bc), get_mutex(bm), abstime);
}

BIONIC(int, pthread_attr_init, (battr_t *a))
{
    REAL(pthread_attr_init);
    a->p = malloc(sizeof(pthread_attr_t));
    return real_pthread_attr_init(a->p);
}
BIONIC(int, pthread_attr_destroy, (battr_t *a))
{
    if (a->p) {
        REAL(pthread_attr_destroy);
        real_pthread_attr_destroy(a->p);
        free(a->p);
        a->p = NULL;
    }
    return 0;
}
BIONIC(int, pthread_attr_setdetachstate, (battr_t *a, int state))
{
    REAL(pthread_attr_setdetachstate);
    return real_pthread_attr_setdetachstate(a->p, state);
}
BIONIC(int, pthread_attr_setstacksize, (battr_t *a, size_t size))
{
    REAL(pthread_attr_setstacksize);
    return real_pthread_attr_setstacksize(a->p, size);
}
BIONIC(int, pthread_attr_setschedparam, (battr_t *a, const struct sched_param *sp))
{
    REAL(pthread_attr_setschedparam);
    real_pthread_attr_setschedparam(a->p, sp);
    return 0; /* priorities are advisory; ignore failures */
}
BIONIC(int, pthread_create, (pthread_t *t, const battr_t *a, void *(*fn)(void *), void *arg))
{
    REAL(pthread_create);
    return real_pthread_create(t, a ? a->p : NULL, fn, arg);
}

/* ------------------------------------------------------------------ */
/* stat / dirent: bionic x86 layouts equal glibc's 64-bit variants     */
/* ------------------------------------------------------------------ */
_Static_assert(sizeof(struct stat64) == 96, "bionic x86 struct stat is 96 bytes");
/* u64 d_ino, s64 d_off, u16 d_reclen, u8 d_type, char d_name[256]; i386 aligns u64 to 4 */
_Static_assert(sizeof(struct dirent64) == 276, "bionic x86 struct dirent is 276 bytes");

BIONIC(int, fstat, (int fd, struct stat64 *st)) { REAL(fstat64); return real_fstat64(fd, st); }
BIONIC(struct dirent64 *, readdir, (DIR *d)) { REAL(readdir64); return real_readdir64(d); }

/* ------------------------------------------------------------------ */
/* sysconf: bionic _SC_* numbers differ from glibc's                   */
/* TODO: verify these numbers against callers in Ghidra.               */
/* ------------------------------------------------------------------ */
BIONIC(long, sysconf, (int name))
{
    REAL(sysconf);
    switch (name) {
    case 0x06: return real_sysconf(_SC_CLK_TCK);
    case 0x27: /* _SC_PAGESIZE */
    case 0x28: return real_sysconf(_SC_PAGESIZE);
    case 0x60: return real_sysconf(_SC_NPROCESSORS_CONF);
    case 0x61: return real_sysconf(_SC_NPROCESSORS_ONLN);
    case 0x62: return real_sysconf(_SC_PHYS_PAGES);
    case 0x63: return real_sysconf(_SC_AVPHYS_PAGES);
    }
    LOG("sysconf: unknown bionic name 0x%x\n", name);
    errno = EINVAL;
    return -1;
}

/* ------------------------------------------------------------------ */
/* wide chars: bionic mbstate_t is smaller than glibc's, so never let  */
/* glibc write into the caller's state.                                */
/* ------------------------------------------------------------------ */
BIONIC(size_t, mbrtowc, (wchar_t *pwc, const char *s, size_t n, void *ps))
{
    REAL(mbrtowc);
    mbstate_t st;
    memset(&st, 0, sizeof st);
    return real_mbrtowc(pwc, s, n, &st);
}
BIONIC(size_t, wcrtomb, (char *s, wchar_t wc, void *ps))
{
    REAL(wcrtomb);
    mbstate_t st;
    memset(&st, 0, sizeof st);
    return real_wcrtomb(s, wc, &st);
}

/* ------------------------------------------------------------------ */
/* ftime: removed from modern glibc's public ABI                       */
/* ------------------------------------------------------------------ */
struct btimeb { long time; unsigned short millitm; short timezone; short dstflag; };
BIONIC(int, ftime, (struct btimeb *tb))
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    tb->time = tv.tv_sec;
    tb->millitm = (unsigned short)(tv.tv_usec / 1000);
    tb->timezone = 0;
    tb->dstflag = 0;
    return 0;
}

/* ------------------------------------------------------------------ */
__attribute__((constructor)) static void shim_init(void)
{
    init_ctype();
    struct timeval tv;
    gettimeofday(&tv, NULL);
    __stack_chk_guard = (uintptr_t)tv.tv_usec * 2654435761u ^ (uintptr_t)getpid() << 12
                      ^ (uintptr_t)&shim_init;
    __stack_chk_guard &= ~(uintptr_t)0xff; /* low byte 0, like glibc */
}
