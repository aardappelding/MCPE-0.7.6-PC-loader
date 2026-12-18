/* liblog.so shim: Android logging -> stderr. */
#include <stdarg.h>
#include <stdio.h>

#define EXPORT __attribute__((visibility("default")))

static char prio_char(int prio)
{
    /* ANDROID_LOG_VERBOSE=2 ... FATAL=7 */
    static const char c[] = "??VDIWEFS";
    return (prio >= 0 && prio < 9) ? c[prio] : '?';
}

EXPORT int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%c/%s: ", prio_char(prio), tag ? tag : "");
    int r = vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return r;
}
