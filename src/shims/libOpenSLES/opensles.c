/*
 * libOpenSLES.so shim. For now audio is disabled: slCreateEngine fails, so
 * the game should run silently. Later: implement a minimal OpenSL engine
 * on top of SDL audio.
 */
#include <stddef.h>

#define EXPORT __attribute__((visibility("default")))
typedef unsigned SLuint32;
typedef SLuint32 SLresult;
typedef const struct SLInterfaceID_ { SLuint32 a; unsigned short b, c, d; unsigned char e[6]; } *SLInterfaceID;

#define SL_RESULT_FEATURE_UNSUPPORTED 0x0000000C

static const struct SLInterfaceID_ iid_engine = {0x8d97c260, 0xddd4, 0x11db, 0x958f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_play = {0xef0bd9c0, 0xddd7, 0x11db, 0xbf49, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_volume = {0x09e8ede0, 0xddde, 0x11db, 0xb4f6, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_bufferqueue = {0x2bc99cc0, 0xddd4, 0x11db, 0x8d99, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};

EXPORT const SLInterfaceID SL_IID_ENGINE = &iid_engine;
EXPORT const SLInterfaceID SL_IID_PLAY = &iid_play;
EXPORT const SLInterfaceID SL_IID_VOLUME = &iid_volume;
EXPORT const SLInterfaceID SL_IID_BUFFERQUEUE = &iid_bufferqueue;

EXPORT SLresult slCreateEngine(void **engine, SLuint32 numOptions, const void *options,
                               SLuint32 numInterfaces, const SLInterfaceID *ids, const unsigned *required)
{
    if (engine) *engine = NULL;
    return SL_RESULT_FEATURE_UNSUPPORTED;
}
