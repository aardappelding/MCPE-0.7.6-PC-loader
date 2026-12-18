/*
 * libandroid.so shim.
 *  - AAsset*: served from the extracted APK assets folder ($MCPE_ASSETS).
 *  - AConfiguration*: fixed en/US.
 *  - Input queue / looper / native window: stubs (we bypass android_main).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))

/* ---------------- Assets ---------------- */
typedef struct AAsset { void *data; long len; } AAsset;
typedef struct AAssetManager AAssetManager;

EXPORT AAsset *AAssetManager_open(AAssetManager *mgr, const char *name, int mode)
{
    const char *root = getenv("MCPE_ASSETS");
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", root ? root : "assets", name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "[libandroid-shim] asset not found: %s\n", name);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    AAsset *a = malloc(sizeof *a);
    a->data = malloc(len > 0 ? len : 1);
    a->len = (long)fread(a->data, 1, len, f);
    fclose(f);
    return a;
}
EXPORT const void *AAsset_getBuffer(AAsset *a) { return a ? a->data : NULL; }
EXPORT long AAsset_getLength(AAsset *a) { return a ? a->len : 0; }
EXPORT void AAsset_close(AAsset *a)
{
    if (!a) return;
    free(a->data);
    free(a);
}

/* ---------------- Configuration ---------------- */
typedef struct AConfiguration { int dummy; } AConfiguration;
EXPORT AConfiguration *AConfiguration_new(void) { return calloc(1, sizeof(AConfiguration)); }
EXPORT void AConfiguration_delete(AConfiguration *c) { free(c); }
EXPORT void AConfiguration_fromAssetManager(AConfiguration *c, AAssetManager *m) {}
EXPORT void AConfiguration_getLanguage(AConfiguration *c, char *out) { out[0] = 'e'; out[1] = 'n'; }
EXPORT void AConfiguration_getCountry(AConfiguration *c, char *out) { out[0] = 'U'; out[1] = 'S'; }

/* ---------------- Looper / input (unused: android_main is bypassed) ---------------- */
static int dummy_looper;
EXPORT void *ALooper_prepare(int opts) { return &dummy_looper; }
EXPORT int ALooper_addFd(void *l, int fd, int ident, int events, void *cb, void *data) { return 1; }
EXPORT int ALooper_pollAll(int timeout, int *fd, int *events, void **data) { return -3; /* TIMEOUT */ }

EXPORT void AInputQueue_attachLooper(void *q, void *l, int ident, void *cb, void *data) {}
EXPORT void AInputQueue_detachLooper(void *q) {}
EXPORT int AInputQueue_getEvent(void *q, void **ev) { return -1; }
EXPORT int AInputQueue_preDispatchEvent(void *q, void *ev) { return 0; }
EXPORT void AInputQueue_finishEvent(void *q, void *ev, int handled) {}

EXPORT int AInputEvent_getType(const void *ev) { return 0; }
EXPORT int AInputEvent_getSource(const void *ev) { return 0; }
EXPORT int AInputEvent_getDeviceId(const void *ev) { return 0; }
EXPORT int AKeyEvent_getAction(const void *ev) { return 0; }
EXPORT int AKeyEvent_getKeyCode(const void *ev) { return 0; }
EXPORT int AKeyEvent_getMetaState(const void *ev) { return 0; }
EXPORT int AKeyEvent_getRepeatCount(const void *ev) { return 0; }
EXPORT int AMotionEvent_getAction(const void *ev) { return 0; }
EXPORT unsigned AMotionEvent_getPointerCount(const void *ev) { return 0; }
EXPORT int AMotionEvent_getPointerId(const void *ev, unsigned i) { return 0; }
EXPORT float AMotionEvent_getX(const void *ev, unsigned i) { return 0.0f; }
EXPORT float AMotionEvent_getY(const void *ev, unsigned i) { return 0.0f; }

EXPORT void ANativeActivity_finish(void *activity) {}
EXPORT int ANativeWindow_setBuffersGeometry(void *w, int width, int height, int format) { return 0; }
