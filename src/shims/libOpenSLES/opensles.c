/*
 * libOpenSLES.so shim: the slice of OpenSL ES that MCPE's SoundSystemSL uses,
 * backed by a small software mixer.
 *
 * Game usage (SoundSystemSL::init / playAt, Ghidra 0xda4e0 / 0xd9f60):
 *   slCreateEngine -> Realize -> GetInterface(ENGINE) -> CreateOutputMix -> Realize
 *   per sound: CreateAudioPlayer(src = Android simple buffer queue + PCM format)
 *     -> Realize -> GetInterface(PLAY, VOLUME, BUFFERQUEUE)
 *     -> Volume.GetMaxVolumeLevel / SetVolumeLevel
 *     -> BufferQueue.RegisterCallback(cb, player) -> Enqueue(pcm, size)
 *     -> Play.SetPlayState(PLAYING)
 *   when the buffer has played, cb(bq, ctx) runs; the game later Destroy()s
 *   the player (SoundSystemSL::removeStoppedSounds).
 *
 * The loader drives output through two exported functions:
 *   mcpe_sl_mix(out, frames, rate)  audio thread: mix into float stereo
 *   mcpe_sl_pump()                  main thread: run finished-buffer callbacks
 * Callbacks run on the main thread so game code never runs inside the audio
 * device lock. If the loader has no audio device it calls
 * mcpe_sl_set_null_output(1), and buffers complete as soon as they are queued.
 *
 * OpenSL interfaces are `const struct XItf_ *const *`: a pointer to a pointer
 * to a table of functions taking that interface as `self`. Each object keeps
 * its interface pointers inside itself so `self` maps back to the object.
 */
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))
typedef uint32_t SLuint32;
typedef int32_t SLint32;
typedef int16_t SLmillibel;
typedef SLuint32 SLresult;
typedef SLuint32 SLboolean;
typedef const struct SLInterfaceID_ { SLuint32 a; unsigned short b, c, d; unsigned char e[6]; } *SLInterfaceID;

#define SL_RESULT_SUCCESS 0x00000000
#define SL_RESULT_PARAMETER_INVALID 0x00000002
#define SL_RESULT_BUFFER_INSUFFICIENT 0x00000007
#define SL_RESULT_FEATURE_UNSUPPORTED 0x0000000C
#define SL_OBJECT_STATE_REALIZED 0x00000002
#define SL_PLAYSTATE_STOPPED 1
#define SL_PLAYSTATE_PAUSED 2
#define SL_PLAYSTATE_PLAYING 3
#define SL_DATAFORMAT_PCM 2
#define MAX_QUEUED 8

/* Interface IDs (values from the OpenSL ES 1.0.1 headers) */
static const struct SLInterfaceID_ iid_engine = {0x8d97c260, 0xddd4, 0x11db, 0x958f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_play = {0xef0bd9c0, 0xddd7, 0x11db, 0xbf49, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_volume = {0x09e8ede0, 0xddde, 0x11db, 0xb4f6, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
static const struct SLInterfaceID_ iid_bufferqueue = {0x2bc99cc0, 0xddd4, 0x11db, 0x8d99, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};

EXPORT const SLInterfaceID SL_IID_ENGINE = &iid_engine;
EXPORT const SLInterfaceID SL_IID_PLAY = &iid_play;
EXPORT const SLInterfaceID SL_IID_VOLUME = &iid_volume;
EXPORT const SLInterfaceID SL_IID_BUFFERQUEUE = &iid_bufferqueue;

static int iid_eq(SLInterfaceID a, SLInterfaceID b) { return a && b && !memcmp(a, b, sizeof *a); }

/* ------------------------------------------------------------------ */
/* Interface tables                                                    */
/* ------------------------------------------------------------------ */
struct ObjectItf;
typedef const struct ObjectItf *const *SLObjectItf;
struct ObjectItf {
    SLresult (*Realize)(SLObjectItf self, SLboolean async);
    SLresult (*Resume)(SLObjectItf self, SLboolean async);
    SLresult (*GetState)(SLObjectItf self, SLuint32 *state);
    SLresult (*GetInterface)(SLObjectItf self, SLInterfaceID iid, void *pInterface);
    SLresult (*RegisterCallback)(SLObjectItf self, void *cb, void *ctx);
    void (*AbortAsyncOperation)(SLObjectItf self);
    void (*Destroy)(SLObjectItf self);
    SLresult (*SetPriority)(SLObjectItf self, SLint32 priority, SLboolean preemptable);
    SLresult (*GetPriority)(SLObjectItf self, SLint32 *priority, SLboolean *preemptable);
    SLresult (*SetLossOfControlInterfaces)(SLObjectItf self, short n, SLInterfaceID *ids, SLboolean enabled);
};

struct EngineItf;
typedef const struct EngineItf *const *SLEngineItf;
struct EngineItf {
    SLresult (*CreateLEDDevice)(SLEngineItf, SLObjectItf *, SLuint32, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateVibraDevice)(SLEngineItf, SLObjectItf *, SLuint32, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateAudioPlayer)(SLEngineItf, SLObjectItf *, void *src, void *sink, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateAudioRecorder)(SLEngineItf, SLObjectItf *, void *, void *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateMidiPlayer)(SLEngineItf, SLObjectItf *, void *, void *, void *, void *, void *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateListener)(SLEngineItf, SLObjectItf *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*Create3DGroup)(SLEngineItf, SLObjectItf *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateOutputMix)(SLEngineItf, SLObjectItf *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateMetadataExtractor)(SLEngineItf, SLObjectItf *, void *, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*CreateExtensionObject)(SLEngineItf, SLObjectItf *, void *, SLuint32, SLuint32, const SLInterfaceID *, const SLboolean *);
    SLresult (*QueryNumSupportedInterfaces)(SLEngineItf, SLuint32, SLuint32 *);
    SLresult (*QuerySupportedInterfaces)(SLEngineItf, SLuint32, SLuint32, SLInterfaceID *);
    SLresult (*QueryNumSupportedExtensions)(SLEngineItf, SLuint32 *);
    SLresult (*QuerySupportedExtension)(SLEngineItf, SLuint32, char *, short *);
    SLresult (*IsExtensionSupported)(SLEngineItf, const char *, SLboolean *);
};

struct PlayItf;
typedef const struct PlayItf *const *SLPlayItf;
struct PlayItf {
    SLresult (*SetPlayState)(SLPlayItf, SLuint32);
    SLresult (*GetPlayState)(SLPlayItf, SLuint32 *);
    SLresult (*GetDuration)(SLPlayItf, SLuint32 *);
    SLresult (*GetPosition)(SLPlayItf, SLuint32 *);
    SLresult (*RegisterCallback)(SLPlayItf, void *, void *);
    SLresult (*SetCallbackEventsMask)(SLPlayItf, SLuint32);
    SLresult (*GetCallbackEventsMask)(SLPlayItf, SLuint32 *);
    SLresult (*SetMarkerPosition)(SLPlayItf, SLuint32);
    SLresult (*ClearMarkerPosition)(SLPlayItf);
    SLresult (*GetMarkerPosition)(SLPlayItf, SLuint32 *);
    SLresult (*SetPositionUpdatePeriod)(SLPlayItf, SLuint32);
    SLresult (*GetPositionUpdatePeriod)(SLPlayItf, SLuint32 *);
};

struct VolumeItf;
typedef const struct VolumeItf *const *SLVolumeItf;
struct VolumeItf {
    SLresult (*SetVolumeLevel)(SLVolumeItf, SLmillibel);
    SLresult (*GetVolumeLevel)(SLVolumeItf, SLmillibel *);
    SLresult (*GetMaxVolumeLevel)(SLVolumeItf, SLmillibel *);
    SLresult (*SetMute)(SLVolumeItf, SLboolean);
    SLresult (*GetMute)(SLVolumeItf, SLboolean *);
    SLresult (*EnableStereoPosition)(SLVolumeItf, SLboolean);
    SLresult (*IsEnabledStereoPosition)(SLVolumeItf, SLboolean *);
    SLresult (*SetStereoPosition)(SLVolumeItf, SLmillibel);
    SLresult (*GetStereoPosition)(SLVolumeItf, SLmillibel *);
};

struct BufferQueueItf;
typedef const struct BufferQueueItf *const *SLBufferQueueItf;
typedef void (*BufferQueueCallback)(SLBufferQueueItf caller, void *ctx);
typedef struct { SLuint32 count, playIndex; } SLBufferQueueState;
struct BufferQueueItf {
    SLresult (*Enqueue)(SLBufferQueueItf, const void *buf, SLuint32 size);
    SLresult (*Clear)(SLBufferQueueItf);
    SLresult (*GetState)(SLBufferQueueItf, SLBufferQueueState *);
    SLresult (*RegisterCallback)(SLBufferQueueItf, BufferQueueCallback, void *ctx);
};

/* ------------------------------------------------------------------ */
/* Objects                                                             */
/* ------------------------------------------------------------------ */
enum Kind { KIND_ENGINE, KIND_OUTPUTMIX, KIND_PLAYER };

typedef struct Buffer { const unsigned char *data; SLuint32 size; } Buffer;

typedef struct FakeObject {
    const struct ObjectItf *obj_itf; /* first: SLObjectItf == &obj_itf */
    const struct EngineItf *engine_itf;
    const struct PlayItf *play_itf;
    const struct VolumeItf *volume_itf;
    const struct BufferQueueItf *bq_itf;
    enum Kind kind;

    /* player state (guarded by g_lock) */
    int channels, bits, rate;
    float gain;
    SLuint32 play_state;
    Buffer queue[MAX_QUEUED];
    int q_head, q_count;
    double pos; /* position in frames inside queue[q_head] */
    int pending_callbacks;
    BufferQueueCallback cb;
    void *cb_ctx;
    struct FakeObject *next; /* live player list */
} FakeObject;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static FakeObject *g_players;
static int g_null_output;

#define OBJ(self, field) ((FakeObject *)((char *)(self) - offsetof(FakeObject, field)))

/* ---- object interface ---- */
static SLresult o_ok(SLObjectItf self, SLboolean async) { return SL_RESULT_SUCCESS; }
static SLresult o_getState(SLObjectItf self, SLuint32 *state) { if (state) *state = SL_OBJECT_STATE_REALIZED; return SL_RESULT_SUCCESS; }
static SLresult o_getInterface(SLObjectItf self, SLInterfaceID iid, void *pInterface)
{
    FakeObject *o = OBJ(self, obj_itf);
    void *itf = NULL;
    if (o->kind == KIND_ENGINE && iid_eq(iid, &iid_engine)) itf = &o->engine_itf;
    if (o->kind == KIND_PLAYER && iid_eq(iid, &iid_play)) itf = &o->play_itf;
    if (o->kind == KIND_PLAYER && iid_eq(iid, &iid_volume)) itf = &o->volume_itf;
    if (o->kind == KIND_PLAYER && iid_eq(iid, &iid_bufferqueue)) itf = &o->bq_itf;
    *(void **)pInterface = itf;
    return itf ? SL_RESULT_SUCCESS : SL_RESULT_FEATURE_UNSUPPORTED;
}
static SLresult o_registerCallback(SLObjectItf self, void *cb, void *ctx) { return SL_RESULT_SUCCESS; }
static void o_abort(SLObjectItf self) {}
static void o_destroy(SLObjectItf self)
{
    FakeObject *o = OBJ(self, obj_itf);
    if (o->kind == KIND_PLAYER) {
        pthread_mutex_lock(&g_lock);
        for (FakeObject **pp = &g_players; *pp; pp = &(*pp)->next)
            if (*pp == o) { *pp = o->next; break; }
        pthread_mutex_unlock(&g_lock);
    }
    free(o);
}
static SLresult o_setPriority(SLObjectItf self, SLint32 p, SLboolean pre) { return SL_RESULT_SUCCESS; }
static SLresult o_getPriority(SLObjectItf self, SLint32 *p, SLboolean *pre) { if (p) *p = 0; if (pre) *pre = 0; return SL_RESULT_SUCCESS; }
static SLresult o_setLoss(SLObjectItf self, short n, SLInterfaceID *ids, SLboolean en) { return SL_RESULT_SUCCESS; }
static const struct ObjectItf object_vtbl = {
    o_ok, o_ok, o_getState, o_getInterface, o_registerCallback, o_abort, o_destroy,
    o_setPriority, o_getPriority, o_setLoss,
};

/* ---- play interface ---- */
static SLresult p_setState(SLPlayItf self, SLuint32 s)
{
    FakeObject *o = OBJ(self, play_itf);
    pthread_mutex_lock(&g_lock);
    o->play_state = s;
    if (s == SL_PLAYSTATE_STOPPED) { o->q_head = o->q_count = 0; o->pos = 0; }
    pthread_mutex_unlock(&g_lock);
    return SL_RESULT_SUCCESS;
}
static SLresult p_getState(SLPlayItf self, SLuint32 *s) { if (s) *s = OBJ(self, play_itf)->play_state; return SL_RESULT_SUCCESS; }
static SLresult p_getU32(SLPlayItf self, SLuint32 *v) { if (v) *v = 0; return SL_RESULT_SUCCESS; }
static SLresult p_regCb(SLPlayItf self, void *cb, void *ctx) { return SL_RESULT_SUCCESS; }
static SLresult p_setU32(SLPlayItf self, SLuint32 v) { return SL_RESULT_SUCCESS; }
static SLresult p_clear(SLPlayItf self) { return SL_RESULT_SUCCESS; }
static const struct PlayItf play_vtbl = {
    p_setState, p_getState, p_getU32, p_getU32, p_regCb, p_setU32, p_getU32,
    p_setU32, p_clear, p_getU32, p_setU32, p_getU32,
};

/* ---- volume interface (millibels; max level 0 = unity gain) ---- */
static SLresult v_setLevel(SLVolumeItf self, SLmillibel mb)
{
    FakeObject *o = OBJ(self, volume_itf);
    pthread_mutex_lock(&g_lock);
    o->gain = mb <= -9600 ? 0.0f : powf(10.0f, mb / 2000.0f);
    pthread_mutex_unlock(&g_lock);
    return SL_RESULT_SUCCESS;
}
static SLresult v_getLevel(SLVolumeItf self, SLmillibel *mb)
{
    float g = OBJ(self, volume_itf)->gain;
    if (mb) *mb = g > 0 ? (SLmillibel)(2000.0f * log10f(g)) : -9600;
    return SL_RESULT_SUCCESS;
}
static SLresult v_getMax(SLVolumeItf self, SLmillibel *mb) { if (mb) *mb = 0; return SL_RESULT_SUCCESS; }
static SLresult v_setBool(SLVolumeItf self, SLboolean b) { return SL_RESULT_SUCCESS; }
static SLresult v_getBool(SLVolumeItf self, SLboolean *b) { if (b) *b = 0; return SL_RESULT_SUCCESS; }
static SLresult v_setMb(SLVolumeItf self, SLmillibel mb) { return SL_RESULT_SUCCESS; }
static SLresult v_getMb(SLVolumeItf self, SLmillibel *mb) { if (mb) *mb = 0; return SL_RESULT_SUCCESS; }
static const struct VolumeItf volume_vtbl = {
    v_setLevel, v_getLevel, v_getMax, v_setBool, v_getBool, v_setBool, v_getBool, v_setMb, v_getMb,
};

/* ---- buffer queue interface ---- */
static SLresult bq_enqueue(SLBufferQueueItf self, const void *buf, SLuint32 size)
{
    FakeObject *o = OBJ(self, bq_itf);
    SLresult r = SL_RESULT_SUCCESS;
    pthread_mutex_lock(&g_lock);
    if (g_null_output) {
        o->pending_callbacks++; /* no device: "played" instantly */
    } else if (o->q_count >= MAX_QUEUED) {
        r = SL_RESULT_BUFFER_INSUFFICIENT;
    } else {
        o->queue[(o->q_head + o->q_count) % MAX_QUEUED] = (Buffer){buf, size};
        o->q_count++;
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}
static SLresult bq_clear(SLBufferQueueItf self)
{
    FakeObject *o = OBJ(self, bq_itf);
    pthread_mutex_lock(&g_lock);
    o->q_head = o->q_count = 0;
    o->pos = 0;
    pthread_mutex_unlock(&g_lock);
    return SL_RESULT_SUCCESS;
}
static SLresult bq_getState(SLBufferQueueItf self, SLBufferQueueState *st)
{
    FakeObject *o = OBJ(self, bq_itf);
    if (st) { st->count = (SLuint32)o->q_count; st->playIndex = 0; }
    return SL_RESULT_SUCCESS;
}
static SLresult bq_register(SLBufferQueueItf self, BufferQueueCallback cb, void *ctx)
{
    FakeObject *o = OBJ(self, bq_itf);
    o->cb = cb;
    o->cb_ctx = ctx;
    return SL_RESULT_SUCCESS;
}
static const struct BufferQueueItf bq_vtbl = { bq_enqueue, bq_clear, bq_getState, bq_register };

/* ---- engine interface ---- */
static FakeObject *new_object(enum Kind kind);

#define UNSUPPORTED(pobj) do { if (pobj) *(pobj) = NULL; return SL_RESULT_FEATURE_UNSUPPORTED; } while (0)
static SLresult e_led(SLEngineItf s, SLObjectItf *o, SLuint32 a, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_vibra(SLEngineItf s, SLObjectItf *o, SLuint32 a, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }

typedef struct { void *pLocator; void *pFormat; } SLDataSource;
typedef struct {
    SLuint32 formatType, numChannels, samplesPerSec /* milliHz */, bitsPerSample, containerSize, channelMask, endianness;
} SLDataFormat_PCM;

static SLresult e_player(SLEngineItf s, SLObjectItf *out, void *src, void *sink, SLuint32 n, const SLInterfaceID *i, const SLboolean *r)
{
    if (!out || !src) return SL_RESULT_PARAMETER_INVALID;
    const SLDataFormat_PCM *fmt = ((const SLDataSource *)src)->pFormat;
    if (!fmt || fmt->formatType != SL_DATAFORMAT_PCM || (fmt->bitsPerSample != 8 && fmt->bitsPerSample != 16) ||
        fmt->numChannels < 1 || fmt->numChannels > 2) {
        fprintf(stderr, "[opensles-shim] unsupported audio format\n");
        UNSUPPORTED(out);
    }
    FakeObject *o = new_object(KIND_PLAYER);
    o->channels = (int)fmt->numChannels;
    o->bits = (int)fmt->bitsPerSample;
    o->rate = (int)(fmt->samplesPerSec / 1000);
    if (o->rate <= 0) o->rate = 44100;
    o->gain = 1.0f;
    o->play_state = SL_PLAYSTATE_STOPPED;
    pthread_mutex_lock(&g_lock);
    o->next = g_players;
    g_players = o;
    pthread_mutex_unlock(&g_lock);
    *out = (SLObjectItf)&o->obj_itf;
    return SL_RESULT_SUCCESS;
}
static SLresult e_recorder(SLEngineItf s, SLObjectItf *o, void *a, void *b, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_midi(SLEngineItf s, SLObjectItf *o, void *a, void *b, void *c, void *d, void *e, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_listener(SLEngineItf s, SLObjectItf *o, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_3dgroup(SLEngineItf s, SLObjectItf *o, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_outputmix(SLEngineItf s, SLObjectItf *o, SLuint32 n, const SLInterfaceID *i, const SLboolean *r)
{
    if (!o) return SL_RESULT_PARAMETER_INVALID;
    *o = (SLObjectItf)&new_object(KIND_OUTPUTMIX)->obj_itf;
    return SL_RESULT_SUCCESS;
}
static SLresult e_metadata(SLEngineItf s, SLObjectItf *o, void *a, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_ext(SLEngineItf s, SLObjectItf *o, void *a, SLuint32 b, SLuint32 n, const SLInterfaceID *i, const SLboolean *r) { UNSUPPORTED(o); }
static SLresult e_qnum(SLEngineItf s, SLuint32 a, SLuint32 *n) { if (n) *n = 0; return SL_RESULT_SUCCESS; }
static SLresult e_qsup(SLEngineItf s, SLuint32 a, SLuint32 b, SLInterfaceID *i) { return SL_RESULT_PARAMETER_INVALID; }
static SLresult e_qnumext(SLEngineItf s, SLuint32 *n) { if (n) *n = 0; return SL_RESULT_SUCCESS; }
static SLresult e_qext(SLEngineItf s, SLuint32 a, char *b, short *c) { return SL_RESULT_PARAMETER_INVALID; }
static SLresult e_isext(SLEngineItf s, const char *a, SLboolean *b) { if (b) *b = 0; return SL_RESULT_SUCCESS; }
static const struct EngineItf engine_vtbl = {
    e_led, e_vibra, e_player, e_recorder, e_midi, e_listener, e_3dgroup, e_outputmix,
    e_metadata, e_ext, e_qnum, e_qsup, e_qnumext, e_qext, e_isext,
};

static FakeObject *new_object(enum Kind kind)
{
    FakeObject *o = calloc(1, sizeof *o);
    o->obj_itf = &object_vtbl;
    o->engine_itf = &engine_vtbl;
    o->play_itf = &play_vtbl;
    o->volume_itf = &volume_vtbl;
    o->bq_itf = &bq_vtbl;
    o->kind = kind;
    return o;
}

EXPORT SLresult slCreateEngine(SLObjectItf *engine, SLuint32 numOptions, const void *options,
                               SLuint32 numInterfaces, const SLInterfaceID *ids, const SLboolean *required)
{
    if (!engine) return SL_RESULT_PARAMETER_INVALID;
    *engine = (SLObjectItf)&new_object(KIND_ENGINE)->obj_itf;
    return SL_RESULT_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Loader API                                                          */
/* ------------------------------------------------------------------ */
static float sample_at(const FakeObject *o, const Buffer *b, size_t frame, int ch)
{
    size_t idx = frame * (size_t)o->channels + (size_t)(o->channels == 2 ? ch : 0);
    if (o->bits == 16) {
        int16_t v;
        memcpy(&v, b->data + idx * 2, 2);
        return v / 32768.0f;
    }
    return (b->data[idx] - 128) / 128.0f;
}

/* Mix all playing players into `out` (interleaved stereo float, `frames`
 * frames at `rate` Hz). Called on the audio thread. */
EXPORT void mcpe_sl_mix(float *out, int frames, int rate)
{
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    pthread_mutex_lock(&g_lock);
    for (FakeObject *o = g_players; o; o = o->next) {
        if (o->play_state != SL_PLAYSTATE_PLAYING) continue;
        double step = (double)o->rate / rate;
        for (int f = 0; f < frames && o->q_count > 0; f++) {
            Buffer *b = &o->queue[o->q_head];
            size_t nframes = b->size / (size_t)(o->channels * (o->bits / 8));
            size_t i = (size_t)o->pos;
            if (i >= nframes) {
                o->q_head = (o->q_head + 1) % MAX_QUEUED;
                o->q_count--;
                o->pos = 0;
                o->pending_callbacks++;
                f--; /* retry this output frame with the next buffer */
                continue;
            }
            out[2 * f] += sample_at(o, b, i, 0) * o->gain;
            out[2 * f + 1] += sample_at(o, b, i, 1) * o->gain;
            o->pos += step;
        }
    }
    pthread_mutex_unlock(&g_lock);
    for (int i = 0; i < 2 * frames; i++) /* soft clip */
        out[i] = out[i] > 1.0f ? 1.0f : out[i] < -1.0f ? -1.0f : out[i];
}

/* Run "buffer finished" callbacks. Called on the main thread. */
EXPORT void mcpe_sl_pump(void)
{
    struct { BufferQueueCallback cb; SLBufferQueueItf bq; void *ctx; } calls[64];
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (FakeObject *o = g_players; o && n < 64; o = o->next) {
        while (o->pending_callbacks > 0 && n < 64) {
            o->pending_callbacks--;
            if (o->cb) {
                calls[n].cb = o->cb;
                calls[n].bq = (SLBufferQueueItf)&o->bq_itf;
                calls[n].ctx = o->cb_ctx;
                n++;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    for (int i = 0; i < n; i++) calls[i].cb(calls[i].bq, calls[i].ctx);
}

EXPORT void mcpe_sl_set_null_output(int on) { g_null_output = on; }
