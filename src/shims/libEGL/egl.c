/*
 * libEGL.so shim. The loader owns the real window and GL context (SDL2),
 * so EGL calls are stubs. The loader tells us the window size and a swap
 * callback through mcpe_egl_set_window().
 */
#include <stddef.h>

#define EXPORT __attribute__((visibility("default")))
typedef int EGLint;
typedef unsigned EGLBoolean;
typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext;

#define EGL_TRUE 1
#define EGL_HEIGHT 0x3056
#define EGL_WIDTH 0x3057

static int win_w = 854, win_h = 480;
static void (*swap_cb)(void);
static int fake; /* non-null handle target */

EXPORT void mcpe_egl_set_window(int w, int h, void (*swap)(void))
{
    win_w = w;
    win_h = h;
    swap_cb = swap;
}

EXPORT EGLDisplay eglGetDisplay(void *native) { return &fake; }
EXPORT EGLDisplay eglGetCurrentDisplay(void) { return &fake; }
EXPORT EGLBoolean eglInitialize(EGLDisplay d, EGLint *major, EGLint *minor)
{
    if (major) *major = 1;
    if (minor) *minor = 4;
    return EGL_TRUE;
}
EXPORT EGLBoolean eglTerminate(EGLDisplay d) { return EGL_TRUE; }
EXPORT EGLBoolean eglChooseConfig(EGLDisplay d, const EGLint *attr, EGLConfig *cfgs, EGLint size, EGLint *num)
{
    if (cfgs && size > 0) cfgs[0] = &fake;
    if (num) *num = 1;
    return EGL_TRUE;
}
EXPORT EGLBoolean eglGetConfigAttrib(EGLDisplay d, EGLConfig c, EGLint attr, EGLint *value)
{
    if (value) *value = 0;
    return EGL_TRUE;
}
EXPORT EGLSurface eglCreateWindowSurface(EGLDisplay d, EGLConfig c, void *win, const EGLint *attr) { return &fake; }
EXPORT EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *attr) { return &fake; }
EXPORT EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface s) { return EGL_TRUE; }
EXPORT EGLBoolean eglDestroyContext(EGLDisplay d, EGLContext c) { return EGL_TRUE; }
EXPORT EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface dr, EGLSurface rd, EGLContext c) { return EGL_TRUE; }
EXPORT EGLBoolean eglSwapInterval(EGLDisplay d, EGLint interval) { return EGL_TRUE; }
EXPORT EGLBoolean eglQuerySurface(EGLDisplay d, EGLSurface s, EGLint attr, EGLint *value)
{
    if (!value) return EGL_TRUE;
    if (attr == EGL_WIDTH) *value = win_w;
    else if (attr == EGL_HEIGHT) *value = win_h;
    else *value = 0;
    return EGL_TRUE;
}
EXPORT EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s)
{
    if (swap_cb) swap_cb();
    return EGL_TRUE;
}
