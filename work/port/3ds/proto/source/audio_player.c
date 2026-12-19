/* 3DS audio playback layer on libctru NDSP (track: audioplayer).  See audio_player.h, qa/AUDIOPLAYER.md and
 * qa/integration/AUDIO-WIRE.md.  Untested on hardware.  Host builds compile this file to nothing. */
#include "audio_player.h"
#include "music_fade.h"
#include "sfx_engine.h"
#include "audio_engine_layers.h"

#ifdef __3DS__
#include <3ds.h>
#include <math.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Compile-time master mute: ON unless the build explicitly allows sound (make AUDIO_ALLOW_SOUND=1). */
#if defined(AUDIO_ALLOW_SOUND) && !defined(AUDIO_FORCE_MUTE)
#define AUDIO_COMPILED_MUTE 0
#else
#define AUDIO_COMPILED_MUTE 1
#endif

#define CH_MUSIC 0
#define CH_ENGINE 1
#define CH_SFX 3
#define SFX_VOICES 8
#define ENGINE_PAIR_VOICES 2          /* layers 0 and 1, on channels 1 and 2 */
/* The six-layer engine keeps channels 1 and 2 and takes the last four generic SFX channels (7..10); the SFX ring then has
 * the first four.  Port allocation choice: every other channel id stays where the asset stack put it. */
#define PROFILE_SFX_VOICES (SFX_VOICES - (AUDIO_ENGINE_LAYER_COUNT - ENGINE_PAIR_VOICES))
/* The engine's other voices (A2-8..A2-12). All 24 DSP channels have an owner, so they come out of the four-channel ring
 * that the layered engine leaves to one-shots: each of the three loops borrows a ring channel while it sounds (an idle one,
 * else the one-shot that ends first, counted as stolen) and the ring skips it; the pop is a one-shot like any other. Three
 * loops at most, so one channel always stays for one-shots. The original has 64 voices and never has to choose. */
enum { EXTRA_REVERSE, EXTRA_LIMITER, EXTRA_TURBO, EXTRA_LOOPS };
_Static_assert(EXTRA_LOOPS < PROFILE_SFX_VOICES, "one ring channel must stay for one-shots");
#define CH_MUSIC2 (CH_SFX + SFX_VOICES)
#define CH_TYRE (CH_MUSIC2 + 1)
#define CH_SCRAPE (CH_TYRE + 1)
#define CH_RAIN (CH_SCRAPE + 1)
#define CH_RAIN_ACCENT (CH_RAIN + 2)
#define CH_CITY (CH_RAIN_ACCENT + 1)
#define CITY_VOICES 7
#define RECEPTION_CITY_BASE 0
_Static_assert(CITY_VOICES >= 2, "reception static borrows from the city pool");
#define CH_COUNT (CH_CITY + CITY_VOICES)
_Static_assert(CH_COUNT <= AUDIO_TAP_CHANNELS, "PCM tap must cover every audio channel");
#define MUSIC_VOICES 2
/* Music stream queue depth, per voice (D32, 13 Dec): the save commit at the end of a race stalls the game thread 751 to 799 ms
 * (console log 12 Dec), longer than the 4 buffers of 4096 frames at 44100 Hz that the radio had (278 to 372 ms), so BOTH music
 * voices queue 10 (836 to 929 ms, +96 KiB linear each for a stereo clip). Voice 1 is not test-only: the race radio plays its
 * second channel (RADIO_CH_B) on voice 1, so it can be playing at the save commit. Host tests override with -DSTREAM_BUFS_V0=n /
 * -DSTREAM_BUFS_V1=n. */
#ifndef STREAM_BUFS_V0
#define STREAM_BUFS_V0 10
#endif
#ifndef STREAM_BUFS_V1
#define STREAM_BUFS_V1 10
#endif
/* The stream queues of both voices are allocated ONCE, in audioPlayerInit (race load or frontend entry), never from a music open: an
 * open during a race must not touch the linear heap (D32, 13 Dec; qa/evidence/E52-audio-linear-alloc-audit.md). The block is sized for
 * a STEREO clip (a mono clip uses the first half of it). The depths above are the preferred ones; when a voice's block does not fit,
 * that voice is retried at STREAM_BUFS_FALLBACK buffers (the pre-D32 depth) and one "AUDIO stream queue" line says so. */
#define STREAM_BUFS_FALLBACK 4
#define STREAM_BUFS_MAX (STREAM_BUFS_V0 > STREAM_BUFS_V1 ? STREAM_BUFS_V0 : STREAM_BUFS_V1)
_Static_assert(STREAM_BUFS_V0 >= 1 && STREAM_BUFS_V1 >= 1, "a music voice needs a buffer");
#define STREAM_FRAMES 4096
#define PREFETCH_BUFS 2
#define MUSIC_JOIN_NS 5000000000ULL      /* audioPlayerExit only: nothing is playing any more */
#define MUSIC_STOP_SLICE_NS 4000000ULL   /* race loop: how long a stop may wait for the reader; then it is retired */
#define MUSIC_OPEN_WAIT_NS 50000000ULL   /* race loop: how long an open may wait for a still-running retired reader */
#define HITCH_MS 50                      /* a music stop or open longer than this is counted and logged */

typedef struct { uint8_t *data; size_t size; uint32_t count, doff, dsz; int soundSet; bool pending; int failRc; } Bank;   /* pending: a helper thread is reading it; failRc: why the last async load of this slot failed */
enum { OPP_LAYER_SKID, OPP_LAYER_IMPACT, OPP_LAYER_HORN, OPP_LAYERS };

/* One voiced opponent car (audioPlayerOpponentTick): its two looped voices and the mixer state of sfxOppEngine. */
typedef struct {
    int state, car;                   /* OPP_FREE / OPP_ON / OPP_FADE; retail list index */
    SfxOppState st;
    float rpm, throttle, dist;
    int pitch[2], vol[2];
    unsigned spatial, pan, rate[2];
    ndspWaveBuf wb[2][2];
    AudioOppLayerState lay;           /* A2 layers (skid, impact, horn): laws in audio_engine_layers.c */
    struct { int ring, vol, pitch; unsigned rate; float near; } lv[OPP_LAYERS];   /* ring voice -1 = none */
} OppSlot;

enum { MUSIC_READING, MUSIC_EOF, MUSIC_READ_ERROR };
/* The worker owns the stream and publishes PCM in order. Keep this storage
 * alive across player resets in case a stopped reader is still inside I/O. */
typedef struct {
    Thread thread;
    LightEvent wake;
    FILE *file;
    AudioStream stream;
    u32 written, consumed, stopping, result;
    /* Async open (radio clips): the reader thread opens `path` itself, so fopen, the header read and the first decode never
     * run on the game thread. path[0] == 0 means the clip was opened synchronously by musicOpen. */
    char path[224];
    int loop, openRc;
    u32 openState;                    /* OPEN_* below; written by the reader with release, read by update with acquire */
    AudioMusicHeader hdr;             /* valid once openState == OPEN_READY */
    struct { int16_t pcm[STREAM_FRAMES * 2]; u32 frames; } chunks[PREFETCH_BUFS];
} MusicReader;
enum { OPEN_NONE, OPEN_PENDING, OPEN_READY, OPEN_FAILED };
/* Two slots per voice: a stop that cannot join within one slice retires its slot (the reader finishes its I/O and exits
 * on its own; update reaps it) and the voice carries on with the spare, so the game thread never waits on the SD card. */
#define READER_SLOTS 2
static MusicReader musicReaders[MUSIC_VOICES][READER_SLOTS];
static int musicActive[MUSIC_VOICES];
static int ndspKept;               /* ndspInit is still up after audioPlayerRelease (or audioPlayerPrewarm): the next audioPlayerInit reuses it */
/* audio.cfg as audioPlayerPrewarm read it (game thread only, outside A so that audioPlayerInit's memset leaves it). It serves every
 * audioPlayerInit for the same root until audioPlayerExit. Without a prewarm it is never filled and nothing changes. */
static struct { int valid; char file[200]; char buf[2048]; size_t n; } cfgSnap;

typedef struct {
    int on, channels, paused;
    bool starved;
    bool opening;                     /* async open in flight: on == 1, but no channel set-up or buffers until the reader is ready */
    int flushFails;                   /* consecutive DSP_FlushDataCache failures on this voice */
    int16_t *mem;
    size_t memBytes;                  /* the init block: depth * STREAM_FRAMES * 2 channels * 2 bytes (0 when it could not be allocated) */
    int depth;                        /* queue depth in buffers: the preferred one, STREAM_BUFS_FALLBACK after a fallback, 0 = cannot stream */
    ndspWaveBuf wb[STREAM_BUFS_MAX];  /* the first musicDepth(voice) are used */
    int nullQueue[STREAM_BUFS_MAX], nullHead, nullCount;
    double nullOwed;
    u64 lastTick;
    u32 submittedFrames, reportedFrames;
    float rate, gain;
} MusicVoice;

static struct {
    int up, ndspUp, sink, userMute;
    AudioSettings settings;
    AudioOutputPlan plan;
    float masterApplied, masterMax, mixMax;
    char root[160];
    char status[112];
    bool paused;
    bool hold;                 /* race menu (pause, results) is up: engine and ambience silent */
    MusicVoice music[MUSIC_VOICES];
    Bank banks[AUDIO_MAX_BANKS];
    ndspWaveBuf sfxWb[SFX_VOICES][2];
    ndspWaveBuf tyreWb[2];
    bool tyreOn, tyreReleasing;        /* the tyre channel is sounding; after its note-off */
    AudioTyre tyre;                    /* the original cue state (audio_codec.h) */
    unsigned tyreRate;                 /* Hz of the keyed sample at pitch 0x100 */
    float tyreGain, tyreReleaseDb;     /* last level written; attenuation since the note-off */
    int nextVoice;
    bool glancing, normalImpact;
    ndspWaveBuf scrapeWb[2];
    int scrapeRelease;
    struct {
        ndspWaveBuf buffers[2][2];
        int bank, state, gain, drift;
        unsigned rate, jitter;
        uint32_t rng;
        bool playing[2];
        ndspWaveBuf accentBuffers[2];
        unsigned accentInterval, accentDelay, accentLeft;
        bool accentRising;
        float accentGain, accentDecay;
    } rain;
    uint32_t contactRng;
    int engineSlot, engineOn;
    unsigned sfxByte, engineByte;      /* MASTER SFX and PLAYER ENGINE sliders as bytes; 255 until audioPlayerSetRaceLevels */
    unsigned engineSet;                /* the engine slider's byte; engineByte is it under the race start ramp */
    unsigned musicSetting;             /* player's music volume 0..10 (retail default 7); music_fade.h maps it to a gain */
    float streamGain;                  /* gain of the single music stream (voice 0); the radio sets its voices itself */
    int engineLayerStatus;             /* audioPlayerEngineLayerStatus: >0 six-layer mixer active; else engine silent: 0 no table, <0 refused */
    AudioEngineProfile engineProfile;
    AudioEngineLayerState engineLayerState;
    AudioShiftTrim shift; int shiftTrim;   /* the player row's gear-shift trim (0x8c026b10): state and this tick's byte, also read by the opponents */
    float engineMaxRpm;
    int engineLayerEntry[AUDIO_ENGINE_LAYER_COUNT];
    bool engineLayerLive[AUDIO_ENGINE_LAYER_COUNT];
    uint8_t engineDipMask;             /* bit v: layer v keeps the pop's half-speed dip until the frame ends (A2-8) */
    ndspWaveBuf engineLayerWb[AUDIO_ENGINE_LAYER_COUNT][2];
    AudioWheelImpactState wheelImpact; uint8_t engineEffect; uint32_t wheelRng; uint32_t wheelCues;
    AudioEngineCarInput engineCar;     /* speed, turbo and driver of the car the extra voices follow */
    struct { int ring; uint32_t rate; ndspWaveBuf wb[2]; } extra[EXTRA_LOOPS];   /* ring: borrowed ring voice, or -1 */
    struct {
        uint8_t *data;
        AudioCityTable table;
        int bank, commonBank, activeLayout;
        uint32_t rng;
        float right[3], forward[3];
        struct {
            unsigned tick, period, duration, fade, note, nextNote;
            int sequence;
        } timing[AUDIO_CITY_MAX_EMITTERS];
        struct {
            int emitter;
            unsigned life, spatial, pan;
            ndspWaveBuf buffers[2];
        } voices[CITY_VOICES];
        uint32_t layer2Keys, layer2Missing;   /* second program layers keyed, and dropped for want of a free city voice */
    } city;
    struct {                          /* opponent engines (D17): slot s owns city channels 5-2s and 6-2s */
        OppSlot slot[AUDIO_OPP_SLOTS];
        int challenger;                   /* list index + 1 of the car that has been clearly nearer, 0 = none */
        unsigned rng;                     /* the layers' rand(): the original's LCG, so the sim's own stream is never touched */
        int8_t ringTag[SFX_VOICES];       /* ring voice -> slot * OPP_LAYERS + layer + 1 while a layer owns it, 0 otherwise */
        unsigned challengeTicks, cityTaken, dead;   /* dead: bit per list index whose samples are missing (until OpponentStop) */
    } opp;
    struct {                          /* E3-16 tunnel static: borrows up to 2 channels from bottom of city pool */
        int voices;
        ndspWaveBuf buffers[2][2];
    } reception;
    AudioTap tap;
    int tapOn;                        /* hash every buffer (host, test runs, audio_tap=1); off on a console run */
    uint32_t adds, underruns, ndspFallback;
    /* Accumulate at the refill site. Never format text or write to the card
     * on an underrun. These counts cover one audio-player lifetime. */
    struct {
        u32 count, emptyReader, firstQueue, longUpdate, peakMs;
    } gap[MUSIC_VOICES];
    struct {                          /* per-race cue counters for the AUDIO cues log line (see audioPlayerLog) */
        uint32_t engUpdates, engStarts;
        uint32_t engPops, engExtra[EXTRA_LOOPS], engExtraMissing, engExtraStolen;
        float engPitchMin, engPitchMax, engGainMax;
        uint32_t tyreStarts, tyreStops, tyreFreed, tyreTicks, tyreReleaseTicks, tyreProg15, tyreProg25;
        uint32_t tyreBin[4];          /* active ticks by summed slip: 0.5-1, 1-2, 2-4, above 4 */
        unsigned tyreByteMin, tyreByteMax;   /* volume bytes written after key-on */
        float tyreSlipMax, tyreGainMax, tyreRateMin, tyreRateMax;
        uint32_t scrapeStarts, glanceStarts, impactStarts, sfxPlays;
        uint32_t busFrames, busOver;
        uint32_t oppLayerKeys[3], oppLayerMissing;   /* A2 layers keyed (skid, impact, horn) and dropped for want of a program */
        uint32_t oppTicks, oppKeys, oppSwaps, oppMissing, oppUnvoiced, oppCityDenied, chMask;
        unsigned oppPeakCars, oppInRangeMax, chPeak, chCityPeak, chOppPeak;
        float busMax, busMaxTyre, boundMax, kMin;
    } cue;
    float mixNow[CH_COUNT][2];        /* gain asked for each channel, before the headroom factor (0 after chClear) */
    u64 chEnd[CH_COUNT];              /* tick after which a one-shot is silent; 0 = looped, streamed or empty */
    float headroom;                   /* the common factor k (audioHeadroomStep) */
    u64 headroomTick, musicTick;
    uint32_t flushFailures, readersRetired, hitches, hitchMaxMs;
    int readerPrio, readerCore;       /* what the last music reader thread was created with (-1 = none yet) */
    int depthNote[MUSIC_VOICES];      /* stream queue at init: 0 = preferred depth, 1 = fell back to STREAM_BUFS_FALLBACK, 2 = no queue */
#define DEPTH_SINKS 4
    void (*depthSink[DEPTH_SINKS])(const char *text);   /* the audioPlayerLog callbacks that already got the "AUDIO stream queue" lines (once per init per callback: the CSV footer and msr.log are different callbacks) */
    int depthSinkN;
    uint32_t ndspResult;              /* raw ndspInit() result when it failed (0 = ok / not tried) */
    char notice[96];                  /* player-visible reason for silence, "" when sound can play */
    float rateCache[CH_COUNT], mixCache[CH_COUNT][2];   /* last values written to the DSP; NAN = unknown */
} A;

/* Category volume bytes (qa/evidence/T2-audio-settings.md S-1, S-2). They live outside A so that audioPlayerInit keeps
 * what audio_settings.c read from the save. catSet is the slider's byte, cat the working byte the voices use: they differ
 * only while a race start raises categories 0..3 (S-5). Category 0's pair is A.engineSet and A.engineByte, from the port's
 * own engine slider. */
static unsigned g_catSet[AUDIO_CATEGORIES] = {255u, 255u, 255u, 255u, 255u, 255u};
static unsigned g_cat[AUDIO_CATEGORIES] = {255u, 255u, 255u, 255u, 255u, 255u};
static unsigned g_raceRamp = 255u;     /* ceiling of categories 0..3 */
static int g_stereo = 1;               /* the profile's sound mode (S-9) */

static void applyCategories(void)
{
    for (unsigned c = AUDIO_CAT_PLAYER_CAR; c < AUDIO_CATEGORIES; c++)
        g_cat[c] = c <= AUDIO_CAT_AMBIENT && g_catSet[c] > g_raceRamp ? g_raceRamp : g_catSet[c];
    A.engineByte = A.engineSet > g_raceRamp ? g_raceRamp : A.engineSet;
}

static void setStatus(const char *s) { snprintf(A.status, sizeof(A.status), "%s", s); }

static void path(char *out, size_t n, const char *rel) { snprintf(out, n, "%s%s", A.root, rel); }

/* Music reader thread SD time (E52): every fopen, fread and fseek the reader thread makes is timed with svcGetSystemTick and added to
 * three counters, so a console log can show how long the reader sat in the SD stack across a save commit (audioPlayerReaderIoTicks).
 * The reader threads are the only writers (lock-free: __atomic add / compare-exchange, relaxed: the numbers are statistics); the game
 * thread reads. Storage outside A, like musicReaders, so audioPlayerInit does not reset it. Calls made on the game thread (the
 * synchronous audioPlayerMusicOpen) are not counted: a thread-local flag marks the reader. u32 ticks (268 MHz) wrap after 16 s: take
 * differences with unsigned arithmetic. */
static _Thread_local bool tlsMusicReader;
static u32 readerIoTicks, readerIoMaxTicks, readerIoReads;
static void readerIoNote(u64 t0)
{
    const u32 dt = (u32)(svcGetSystemTick() - t0);
    __atomic_fetch_add(&readerIoTicks, dt, __ATOMIC_RELAXED);
    __atomic_fetch_add(&readerIoReads, 1u, __ATOMIC_RELAXED);
    u32 mx = __atomic_load_n(&readerIoMaxTicks, __ATOMIC_RELAXED);
    while (dt > mx && !__atomic_compare_exchange_n(&readerIoMaxTicks, &mx, dt, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}
void audioPlayerReaderIoTicks(AudioReaderIo *o, int resetMax)
{
    o->ticks = __atomic_load_n(&readerIoTicks, __ATOMIC_RELAXED);
    o->reads = __atomic_load_n(&readerIoReads, __ATOMIC_RELAXED);
    o->maxTicks = resetMax ? __atomic_exchange_n(&readerIoMaxTicks, 0u, __ATOMIC_RELAXED) : __atomic_load_n(&readerIoMaxTicks, __ATOMIC_RELAXED);
}
static size_t fileRead(void *ctx, void *dst, size_t n)
{
    if (!tlsMusicReader) return fread(dst, 1, n, (FILE *)ctx);
    const u64 t0 = svcGetSystemTick();
    const size_t got = fread(dst, 1, n, (FILE *)ctx);
    readerIoNote(t0);
    return got;
}
static int fileSeek(void *ctx, uint32_t off)
{
    if (!tlsMusicReader) return fseek((FILE *)ctx, (long)off, SEEK_SET) ? -1 : 0;
    const u64 t0 = svcGetSystemTick();
    const int rc = fseek((FILE *)ctx, (long)off, SEEK_SET) ? -1 : 0;
    readerIoNote(t0);
    return rc;
}

/* ---------------------------------------------------------------- sink gate: every NDSP call goes through here */
static int hw(void) { return A.sink == AUDIO_SINK_NDSP && A.ndspUp; }

static void applyMaster(float v)
{
    if (A.plan.muteReasons || A.userMute || !(v > 0.0f)) v = 0.0f;   /* any lock (or NaN) -> 0 */
    if (v > 1.0f) v = 1.0f;   /* same rule as audioGateMaster (audio_codec.c, host-tested); kept inline for check_audio_wire */
    A.masterApplied = v;
    if (v > A.masterMax) A.masterMax = v;
    if (hw()) ndspSetMasterVol(A.paused ? 0.0f : v);
}

static void chReset(int ch)
{
    if (ch >= 0 && ch < CH_COUNT) { A.rateCache[ch] = NAN; A.mixCache[ch][0] = A.mixCache[ch][1] = NAN; }
    if (hw()) ndspChnReset(ch);
}
static void chInterp(int ch, ndspInterpType t) { if (hw()) ndspChnSetInterp(ch, t); }
static void chFormat(int ch, u16 f) { if (hw()) ndspChnSetFormat(ch, f); }
static void chRate(int ch, float r)
{
    if (!hw()) return;
    if (ch >= 0 && ch < CH_COUNT) { if (A.rateCache[ch] == r) return; A.rateCache[ch] = r; }
    ndspChnSetRate(ch, r);
}

/* ---- headroom (a port design choice, audio_codec.h): mixNow holds what each channel asked for; the DSP gets k times it. */
static float mixSum(void)
{
    const u64 now = svcGetSystemTick();
    float left = 0.0f, right = 0.0f;
    for (int ch = 0; ch < CH_COUNT; ch++) {
        if (A.chEnd[ch] && now >= A.chEnd[ch]) continue;
        left += A.mixNow[ch][0];
        right += A.mixNow[ch][1];
    }
    return left > right ? left : right;
}

static void sendMix(int ch)
{
    float mix[12];
    const float left = A.mixNow[ch][0] * A.headroom, right = A.mixNow[ch][1] * A.headroom;
    if (left > A.mixMax) A.mixMax = left;
    if (right > A.mixMax) A.mixMax = right;
    if (!hw()) return;
    if (A.mixCache[ch][0] == left && A.mixCache[ch][1] == right) return;
    A.mixCache[ch][0] = left; A.mixCache[ch][1] = right;
    memset(mix, 0, sizeof(mix));
    mix[0] = left; mix[1] = right;
    ndspChnSetMix(ch, mix);
}

static void headroomStep(float ticks)
{
    const float k = audioHeadroomStep(A.headroom, mixSum(), ticks);
    if (k == A.headroom) return;
    A.headroom = k;
    for (int ch = 0; ch < CH_COUNT; ch++) sendMix(ch);
}

static void setMix(int ch, float left, float right)
{
    if (ch < 0 || ch >= CH_COUNT) return;
    A.mixNow[ch][0] = left; A.mixNow[ch][1] = right;
    headroomStep(0.0f);               /* k falls before the louder mix is heard */
    sendMix(ch);
}

static int musicChannel(int voice) { return voice ? CH_MUSIC2 : CH_MUSIC; }

/* Queue depth of a voice (buffers of STREAM_FRAMES frames): the runtime depth the init allocation gave it. */
static int musicDepth(const MusicVoice *m) { return m->depth; }

static MusicVoice *channelMusic(int ch)
{
    if (ch == CH_MUSIC) return &A.music[0];
    if (ch == CH_MUSIC2) return &A.music[1];
    return NULL;
}

static void chClear(int ch)
{
    if (ch >= 0 && ch < CH_COUNT) { A.mixNow[ch][0] = A.mixNow[ch][1] = 0.0f; A.chEnd[ch] = 0; }
    if (hw()) { ndspChnWaveBufClear(ch); return; }
    MusicVoice *m = channelMusic(ch);
    if (m) {
        for (int i = 0; i < musicDepth(m); i++) m->wb[i].status = NDSP_WBUF_DONE;
        m->nullHead = m->nullCount = 0;
        m->nullOwed = 0.0;
    }
}

/* samples = int16 values in the buffer (frames * channels). */
static void chAdd(int ch, ndspWaveBuf *wb, uint32_t samples)
{
    if (A.tapOn) audioTapFeed(&A.tap, ch, wb->data_pcm16, samples);
    A.adds++;
    if (hw()) { ndspChnWaveBufAdd(ch, wb); return; }
    wb->status = NDSP_WBUF_QUEUED;
    MusicVoice *m = channelMusic(ch);
    if (m && m->nullCount < musicDepth(m)) {
        m->nullQueue[(m->nullHead + m->nullCount) % musicDepth(m)] = (int)(wb - m->wb);
        m->nullCount++;
    }
}

/* NULL sink clock: an empty queue drops owed time, like an underrun. */
static void nullAdvance(MusicVoice *m)
{
    u64 now = svcGetSystemTick();
    u64 dt = now - m->lastTick;
    m->lastTick = now;
    if (hw() || !m->on || m->paused || A.paused) return;
    if (dt > (u64)SYSCLOCK_ARM11) dt = (u64)SYSCLOCK_ARM11;
    m->nullOwed += (double)dt * (double)m->rate / (double)SYSCLOCK_ARM11;
    while (m->nullCount) {
        ndspWaveBuf *wb = &m->wb[m->nullQueue[m->nullHead]];
        if (m->nullOwed < (double)wb->nsamples) break;
        m->nullOwed -= (double)wb->nsamples;
        wb->status = NDSP_WBUF_DONE;
        m->nullHead = (m->nullHead + 1) % musicDepth(m);
        m->nullCount--;
    }
    if (!m->nullCount) m->nullOwed = 0.0;
}

static void loadSettings(int *ndspRequested, int *cfgTap)
{
    char p[200], buf[2048];
    size_t n = 0;
#ifdef MSR_HW_BUILD
    /* HOTFIX-3.1 hardware variant (make HW=1): the player's bottom-screen sound toggle is the gate (runtime mute,
     * default ON = silent, persisted in the save, see main.c). audio.cfg can set levels but cannot mute this build or
     * drop NDSP; the test-run lock still pins every automated run to 0. */
    const int hwBuild = 1;
#else
    const int hwBuild = 0;                   /* default/emulator build: compiled + config (+ test) locks, as before */
#endif
    path(p, sizeof(p), "audio/audio.cfg");
    if (cfgSnap.valid && !strcmp(cfgSnap.file, p)) {   /* read at boot by audioPlayerPrewarm: no SD access on the entry */
        n = cfgSnap.n;
        memcpy(buf, cfgSnap.buf, n);
    } else {
        FILE *f = fopen(p, "rb");
        if (f) { n = fread(buf, 1, sizeof(buf), f); fclose(f); }
    }
    audioSettingsForBuild(&A.settings, ndspRequested, buf, n, hwBuild);   /* n == 0: no file */
    *cfgTap = n ? audioConfigInt(buf, n, "audio_tap", 0) != 0 : 0;        /* QA: ask a console build for the PCM tap */
}

static void formatStatus(void)
{
    char fail[40] = "";
    if (A.ndspFallback) snprintf(fail, sizeof fail, "(ndspInit failed 0x%08lx)", (unsigned long)A.ndspResult);
    snprintf(A.status, sizeof(A.status), "audio %s sink=%s%s master=%d%% mute=0x%x",
             A.masterApplied > 0.0f ? "ON" : "muted", A.sink == AUDIO_SINK_NDSP ? "ndsp" : "null",
             fail, (int)(A.masterApplied * 100.0f + 0.5f),
             A.plan.muteReasons | (A.userMute ? 0x8u : 0u));
}

static void cueStatsReset(void)
{
    memset(&A.cue, 0, sizeof(A.cue));
    A.cue.engPitchMin = A.cue.tyreRateMin = 1.0e9f;
    A.cue.tyreByteMin = 255u;
    A.cue.kMin = AUDIO_MIX_K0;
}

static void cueRange(float v, float *lo, float *hi)
{
    if (v < *lo) *lo = v;
    if (v > *hi) *hi = v;
}

/* Boot-time work for the frontend entry (qa/evidence/A-boot-prefetch.md): the audio.cfg read (23 ms on the console) and, when the
 * config asks for the DSP, ndspInit (16.4 ms, first entry only). Game thread, outside any frame loop. */
int audioPlayerPrewarm(const char *root)
{
    int did = 0, ndspRequested;
    if (A.up) return AUDIO_PREWARM_PLAYER_OPEN;   /* a player is open: it owns its settings and its DSP state */
    char file[200], buf[sizeof cfgSnap.buf];
    size_t n = 0;
    snprintf(file, sizeof file, "%saudio/audio.cfg", root ? root : "sdmc:/3ds/msr3ds/");
    if (!cfgSnap.valid || strcmp(cfgSnap.file, file)) {
        FILE *f = fopen(file, "rb");
        if (f) { n = fread(buf, 1, sizeof buf, f); fclose(f); }
        memcpy(cfgSnap.buf, buf, n);
        cfgSnap.n = n;
        snprintf(cfgSnap.file, sizeof cfgSnap.file, "%s", file);
        cfgSnap.valid = 1;
        did |= AUDIO_PREWARM_CFG;
    }
    n = cfgSnap.n;
    memcpy(buf, cfgSnap.buf, n);
    AudioSettings s;
#ifdef MSR_HW_BUILD
    audioSettingsForBuild(&s, &ndspRequested, buf, n, 1);
#else
    audioSettingsForBuild(&s, &ndspRequested, buf, n, 0);
#endif
    if (ndspRequested && !ndspKept) {
        /* ndspKept is the state audioPlayerRelease leaves: the next audioPlayerInit takes the DSP over (or gives it back when that
         * run wants the NULL sink). A failure leaves nothing behind: audioPlayerInit tries again and falls back as it always did. */
        if (R_FAILED(ndspInit())) did |= AUDIO_PREWARM_DSP_FAILED;
        else { ndspKept = 1; did |= AUDIO_PREWARM_DSP; }
    }
    return did;
}

static void musicQueueInit(void);

static bool shutdownPlayer(bool keepNdsp);

int audioPlayerInit(const char *root, unsigned flags)
{
    int ndspRequested, cfgTap;
    if (A.up) shutdownPlayer(true);          /* init without exit: release the queues, banks and readers first (the memset below would leak them); NDSP stays up for the reuse below */
    const int reuseNdsp = ndspKept;          /* a previous owner released the player but left NDSP running */
    memset(&A, 0, sizeof(A));
    A.readerPrio = A.readerCore = -1;
    A.engineSlot = -1;
    for (int i = 0; i < EXTRA_LOOPS; i++) A.extra[i].ring = -1;
    A.sfxByte = A.engineByte = A.engineSet = 255u;
    g_raceRamp = 255u;
    applyCategories();
    A.streamGain = 1.0f;
    A.headroom = AUDIO_MIX_K0;
    A.musicTick = A.headroomTick = svcGetSystemTick();
    A.musicSetting = MUSIC_LEVEL_DEFAULT;
    A.contactRng = (uint32_t)svcGetSystemTick();
    A.wheelRng = A.contactRng ^ 0x5bd1e995u;
    A.tyre.rng = A.contactRng;
    A.rain.rng = A.contactRng;
    A.rain.bank = -1;
    A.city.bank = A.city.commonBank = A.city.activeLayout = -1;
    A.city.rng = A.contactRng;
    for (int voice = 0; voice < CITY_VOICES; ++voice) A.city.voices[voice].emitter = -1;
    audioTapReset(&A.tap);
    snprintf(A.root, sizeof(A.root), "%s", root ? root : "sdmc:/3ds/msr3ds/");
    loadSettings(&ndspRequested, &cfgTap);   /* decide the volume and the sink before the DSP starts */
#ifdef MSR_HW_BUILD
    A.tapOn = audioTapWanted(1, (flags & AUDIO_INIT_TEST) != 0, cfgTap || (flags & AUDIO_INIT_TAP) != 0);
#else
    A.tapOn = audioTapWanted(0, (flags & AUDIO_INIT_TEST) != 0, cfgTap || (flags & AUDIO_INIT_TAP) != 0);
#endif
    audioOutputPlan(&A.settings, ndspRequested, AUDIO_COMPILED_MUTE, (flags & AUDIO_INIT_TEST) != 0, &A.plan);
    A.sink = A.plan.sink;
    if (reuseNdsp) {
        ndspKept = 0;
        if (A.sink == AUDIO_SINK_NDSP) A.ndspUp = 1;      /* one ndspInit for the app lifetime */
        else ndspExit();                                  /* this run wants the NULL sink: give the DSP back */
    } else if (A.sink == AUDIO_SINK_NDSP) {
        Result rc = ndspInit();
        if (R_FAILED(rc)) {
            /* Keep running silent on the NULL sink (decode path and timing unchanged) and tell the player why. */
            A.sink = AUDIO_SINK_NULL; A.ndspFallback = 1; A.ndspResult = (uint32_t)rc;
            const char *why = audioPlayerPreflightNotice();
            if (why) snprintf(A.notice, sizeof A.notice, "%s", why);
            else snprintf(A.notice, sizeof A.notice, "No sound: DSP init failed (0x%08lx)", (unsigned long)rc);
        } else A.ndspUp = 1;
    }
    A.up = 1;
    A.userMute = (flags & AUDIO_INIT_MUTED) != 0;
    applyMaster(0.0f);                       /* muted first; nothing is queued yet */
    if (hw()) { ndspSetOutputMode(g_stereo ? NDSP_OUTPUT_STEREO : NDSP_OUTPUT_MONO); ndspSetClippingMode(NDSP_CLIP_SOFT); }
    /* After every ndspChnReset the channel loses its format, rate and mix: set all three (and the interpolation). */
    for (int ch = 0; ch < CH_COUNT; ch++) {
        chReset(ch); chInterp(ch, NDSP_INTERP_LINEAR); chFormat(ch, NDSP_FORMAT_MONO_PCM16); chRate(ch, 32728.0f);
        setMix(ch, 0.0f, 0.0f);
    }
    A.mixMax = 0.0f;
    cueStatsReset();
    applyMaster(A.plan.master);              /* 0 while any lock holds */
    for (int voice = 0; voice < MUSIC_VOICES; voice++) A.music[voice].gain = 1.0f;
    musicQueueInit();
    formatStatus();
    return 0;
}

void audioPlayerSetRaceLevels(unsigned music, unsigned effects, unsigned engine)
{
    A.musicSetting = music <= 10 ? music : MUSIC_LEVEL_DEFAULT;
    A.sfxByte = audioSliderByte(effects);
    A.engineSet = audioSliderByte(engine);
    applyCategories();
}

void audioPlayerLevels(unsigned *music, unsigned *effectsByte, unsigned *engineByte)
{
    if (!A.up) return;
    *music = A.musicSetting;
    *effectsByte = A.sfxByte;
    *engineByte = A.engineSet;
}

void audioPlayerSetCategoryByte(unsigned category, unsigned byte)
{
    if (category == AUDIO_CAT_ENGINE || category >= AUDIO_CATEGORIES) return;
    g_catSet[category] = byte > 255u ? 255u : byte;
    applyCategories();
}

void audioPlayerSetStereo(int stereo)
{
    g_stereo = stereo != 0;
    if (A.up && hw()) ndspSetOutputMode(g_stereo ? NDSP_OUTPUT_STEREO : NDSP_OUTPUT_MONO);
}

void audioPlayerRaceFadeStart(void)
{
    g_raceRamp = 0u;
    applyCategories();
}

void audioPlayerRaceFadeTick(void)
{
    if (g_raceRamp >= 255u) return;
    g_raceRamp = g_raceRamp + 8u > 255u ? 255u : g_raceRamp + 8u;
    applyCategories();
}

void audioPlayerSetMuted(int muted)
{
    if (!A.up) return;
    A.userMute = muted ? 1 : 0;
    applyMaster(A.plan.master);
    formatStatus();
}

float audioPlayerMasterVolume(void) { return A.masterApplied; }
float audioPlayerMasterAppliedMax(void) { return A.masterMax; }
float audioPlayerHeadroom(void) { return A.headroom; }   /* the common factor k in every ndspChnSetMix value (read only; A5 render driver) */
/* Lifecycle (lane 6.3, hand-merged MRG4): silence the sink without touching the lock-gated masterApplied;
   resume re-applies masterApplied, which is already 0 while any mute lock is held. */
/* Hard stop (menus, pause, teardown); the cue's own note-off is in audioPlayerTyreTick. */
void audioPlayerTyreStop(void)
{
    audioTyreReset(&A.tyre);
    if (!A.tyreOn) return;
    chClear(CH_TYRE);
    if (!A.tyreReleasing) A.cue.tyreStops++;
    A.tyreOn = A.tyreReleasing = false;
}

void audioPlayerTyreSeed(uint32_t seed) { A.tyre.rng = seed; A.tyre.jitter = 0; }

void audioPlayerContactStop(void)
{
    if (A.scrapeRelease) chClear(CH_SCRAPE);
    A.scrapeRelease = 0;
    A.glancing = A.normalImpact = false;
}

void audioPlayerPause(void)
{
    if (!A.up) return;
    for (int voice = 0; voice < MUSIC_VOICES; voice++) audioPlayerMusicVoiceFrames(voice);
    A.paused = true;
    audioPlayerTyreStop();
    audioPlayerContactStop();
    audioPlayerRainStop();
    audioPlayerCityStop();
    audioPlayerReceptionStop();
    if (hw()) {
        ndspSetMasterVol(0.0f);
        for (int voice = 0; voice < MUSIC_VOICES; voice++)
            ndspChnSetPaused(musicChannel(voice), true);
    }
}
void audioPlayerResume(void)
{
    if (!A.up) return;
    A.paused = false;
    for (int voice = 0; voice < MUSIC_VOICES; voice++) {
        A.music[voice].lastTick = svcGetSystemTick();
        if (hw()) ndspChnSetPaused(musicChannel(voice), A.music[voice].paused);
    }
    if (hw()) ndspSetMasterVol(A.masterApplied);
}
const char *audioPlayerPreflightNotice(void)
{
    FILE *fw = fopen("sdmc:/3ds/dspfirm.cdc", "rb");
    if (fw) { fclose(fw); return NULL; }
    return "No sound: /3ds/dspfirm.cdc missing - run DSP1 once";
}
const char *audioPlayerNotice(void) { return A.up && A.notice[0] ? A.notice : NULL; }
const char *audioPlayerStatus(void) { return A.status[0] ? A.status : "audio not initialised"; }
const AudioTap *audioPlayerTap(void) { return &A.tap; }

void audioPlayerStats(AudioPlayerStats *o)
{
    memset(o, 0, sizeof(*o));
    o->sink = A.sink; o->muteReasons = A.plan.muteReasons | (A.userMute ? 0x8u : 0u);
    o->masterApplied = A.masterApplied; o->masterAppliedMax = A.masterMax; o->mixMax = A.mixMax;
    o->adds = A.adds; o->underruns = A.underruns; o->ndspFallback = A.ndspFallback;
    o->digest = audioTapDigest(&A.tap);
    o->tapOn = A.tapOn;
    o->flushFailures = A.flushFailures; o->readersRetired = A.readersRetired; o->hitches = A.hitches;
    o->readerPriority = A.readerPrio; o->readerCore = A.readerCore;
}

void audioPlayerLog(void (*line)(const char *text))
{
    char s[160];
    if (!line || !A.up) return;
    for (int ch = 0; ch < AUDIO_TAP_CHANNELS; ch++) {
        const AudioTapChannel *c = &A.tap.ch[ch];
        if (!c->buffers) continue;
        snprintf(s, sizeof(s), "AUDIO tap ch=%d buffers=%lu samples=%llu fnv=%016llx peak=%ld", ch, (unsigned long)c->buffers,
                 (unsigned long long)c->samples, (unsigned long long)c->hash, (long)c->peak);
        line(s);
    }
    if (A.tapOn)
        snprintf(s, sizeof(s), "AUDIO summary sink=%s master_applied=%.3f master_applied_max=%.3f mix_max=%.3f mute=0x%x adds=%lu underruns=%lu digest=%016llx",
                 A.sink == AUDIO_SINK_NDSP ? "ndsp" : "null", (double)A.masterApplied, (double)A.masterMax, (double)A.mixMax,
                 A.plan.muteReasons | (A.userMute ? 0x8u : 0u), (unsigned long)A.adds, (unsigned long)A.underruns,
                 (unsigned long long)audioTapDigest(&A.tap));
    else
        snprintf(s, sizeof(s), "AUDIO summary sink=%s master_applied=%.3f master_applied_max=%.3f mix_max=%.3f mute=0x%x adds=%lu underruns=%lu tap=off",
                 A.sink == AUDIO_SINK_NDSP ? "ndsp" : "null", (double)A.masterApplied, (double)A.masterMax, (double)A.mixMax,
                 A.plan.muteReasons | (A.userMute ? 0x8u : 0u), (unsigned long)A.adds, (unsigned long)A.underruns);
    line(s);
    for (int v = 0; v < MUSIC_VOICES; ++v) if (A.gap[v].count) {
        snprintf(s, sizeof(s), "AUDIO gaps voice=%d count=%lu reader_empty=%lu early=%lu delayed=%lu peak_ms=%lu",
                 v, (unsigned long)A.gap[v].count, (unsigned long)A.gap[v].emptyReader,
                 (unsigned long)A.gap[v].firstQueue, (unsigned long)A.gap[v].longUpdate, (unsigned long)A.gap[v].peakMs);
        line(s);
    }
    if (A.cue.engUpdates || A.cue.tyreTicks || A.cue.sfxPlays || A.cue.oppTicks) {
        char c[320];
        const float noMin = 1.0e8f;
        snprintf(c, sizeof(c), "AUDIO cues engine updates=%lu starts=%lu pitch_min=%.3f pitch_max=%.3f gain_max=%.3f pops=%lu limiter=%lu reverse=%lu turbo=%lu turbo_car=%d extra_missing=%lu extra_stolen=%lu",
                 (unsigned long)A.cue.engUpdates, (unsigned long)A.cue.engStarts,
                 (double)(A.cue.engPitchMin > noMin ? 0.0f : A.cue.engPitchMin), (double)A.cue.engPitchMax,
                 (double)A.cue.engGainMax, (unsigned long)A.cue.engPops,
                 (unsigned long)A.cue.engExtra[EXTRA_LIMITER], (unsigned long)A.cue.engExtra[EXTRA_REVERSE],
                 (unsigned long)A.cue.engExtra[EXTRA_TURBO], (int)A.engineCar.turbo,
                 (unsigned long)A.cue.engExtraMissing, (unsigned long)A.cue.engExtraStolen);
        line(c);
        snprintf(c, sizeof(c), "AUDIO cues tyre ticks=%lu starts=%lu stops=%lu freed=%lu release_ticks=%lu prog15=%lu prog25=%lu byte_min=%u byte_max=%u rate_min_hz=%.0f rate_max_hz=%.0f slip_max=%.3f gain_max=%.4f",
                 (unsigned long)A.cue.tyreTicks, (unsigned long)A.cue.tyreStarts, (unsigned long)A.cue.tyreStops,
                 (unsigned long)A.cue.tyreFreed,
                 (unsigned long)A.cue.tyreReleaseTicks, (unsigned long)A.cue.tyreProg15, (unsigned long)A.cue.tyreProg25,
                 A.cue.tyreByteMax ? A.cue.tyreByteMin : 0u, A.cue.tyreByteMax,
                 (double)(A.cue.tyreRateMin > noMin ? 0.0f : A.cue.tyreRateMin), (double)A.cue.tyreRateMax,
                 (double)A.cue.tyreSlipMax, (double)A.cue.tyreGainMax);
        line(c);
        snprintf(c, sizeof(c), "AUDIO cues tyre slip_ticks 0.5-1=%lu 1-2=%lu 2-4=%lu above4=%lu",
                 (unsigned long)A.cue.tyreBin[0], (unsigned long)A.cue.tyreBin[1],
                 (unsigned long)A.cue.tyreBin[2], (unsigned long)A.cue.tyreBin[3]);
        line(c);
        /* gain_sum: before the headroom factor; bound: after it, the worst case at full-scale samples. */
        snprintf(c, sizeof(c), "AUDIO cues bus frames=%lu gain_sum_max=%.3f bound_max=%.3f k_min=%.3f gain_sum_max_with_tyre=%.3f over_full_scale_frames=%lu master=%.3f",
                 (unsigned long)A.cue.busFrames, (double)A.cue.busMax, (double)A.cue.boundMax, (double)A.cue.kMin,
                 (double)A.cue.busMaxTyre, (unsigned long)A.cue.busOver, (double)A.settings.masterPercent / 100.0);
        line(c);
        snprintf(c, sizeof(c), "AUDIO cues opp slots=%d ticks=%lu keys=%lu swaps=%lu missing=%lu peak_cars=%u in_range_max=%u unvoiced_car_ticks=%lu city_key_denied=%lu chan_peak=%u city_chan_peak=%u opp_chan_peak=%u chan_mask=%06lx",
                 AUDIO_OPP_SLOTS, (unsigned long)A.cue.oppTicks, (unsigned long)A.cue.oppKeys, (unsigned long)A.cue.oppSwaps,
                 (unsigned long)A.cue.oppMissing, A.cue.oppPeakCars, A.cue.oppInRangeMax, (unsigned long)A.cue.oppUnvoiced,
                 (unsigned long)A.cue.oppCityDenied, A.cue.chPeak, A.cue.chCityPeak, A.cue.chOppPeak, (unsigned long)A.cue.chMask);
        line(c);
        snprintf(c, sizeof(c), "AUDIO cues oplay skid=%lu impact=%lu horn=%lu missing=%lu",
                 (unsigned long)A.cue.oppLayerKeys[0], (unsigned long)A.cue.oppLayerKeys[1], (unsigned long)A.cue.oppLayerKeys[2],
                 (unsigned long)A.cue.oppLayerMissing);
        line(c);
        snprintf(c, sizeof(c), "AUDIO cues contact scrape=%lu glance=%lu impact=%lu sfx_plays=%lu wheel=%lu",
                 (unsigned long)A.cue.scrapeStarts, (unsigned long)A.cue.glanceStarts,
                 (unsigned long)A.cue.impactStarts, (unsigned long)A.cue.sfxPlays, (unsigned long)A.wheelCues);
        line(c);
        /* 255 = setting 10, the original's default; a save from an older build keeps 8 (204). */
        snprintf(c, sizeof(c), "AUDIO cues levels effects_byte=%u engine_byte=%u car_byte=%u ambient_byte=%u event_byte=%u menu_byte=%u stereo=%d",
                 A.sfxByte, A.engineByte, g_cat[AUDIO_CAT_PLAYER_CAR], g_cat[AUDIO_CAT_AMBIENT], g_cat[AUDIO_CAT_EVENT],
                 g_cat[AUDIO_CAT_MENU], g_stereo);
        line(c);
    }
    if (A.city.layer2Keys || A.city.layer2Missing) {   /* London program 6's second layer (A2-19) */
        snprintf(s, sizeof(s), "AUDIO cues city layer2_keys=%lu layer2_missing=%lu",
                 (unsigned long)A.city.layer2Keys, (unsigned long)A.city.layer2Missing);
        line(s);
    }
    {   /* "AUDIO stream queue" lines: once per init per callback. audioPlayerLog runs from several places (the render-test CSV footer, the
         * msr.log diag line, the 1800-frame race tick): a single "logged" flag let whichever callback came first (the CSV) swallow the line. */
        int seen = 0;
        while (seen < A.depthSinkN && A.depthSink[seen] != line) seen++;
        if (seen == A.depthSinkN && A.depthSinkN < DEPTH_SINKS) {
            A.depthSink[A.depthSinkN++] = line;
            for (int voice = 0; voice < MUSIC_VOICES; voice++) {
                if (!A.depthNote[voice]) continue;
                snprintf(s, sizeof(s), "AUDIO stream queue voice=%d depth=%d %s", voice, A.depthNote[voice] == 1 ? STREAM_BUFS_FALLBACK : 0,
                         A.depthNote[voice] == 1 ? "fallback" : "failed");
                line(s);
            }
        }
    }
    if (A.flushFailures || A.readersRetired || A.hitches || A.readerPrio >= 0) {
        snprintf(s, sizeof(s), "AUDIO music flush_failures=%lu readers_retired=%lu hitches=%lu hitch_max_ms=%lu reader_prio=%d reader_core=%d",
                 (unsigned long)A.flushFailures, (unsigned long)A.readersRetired, (unsigned long)A.hitches,
                 (unsigned long)A.hitchMaxMs, A.readerPrio, A.readerCore);
        line(s);
    }
}

/* ---------------------------------------------------------------- music */
/* Does the init block of this voice hold `channels` channels at its depth? (0 depth or no block: no.) */
static bool musicQueueFits(const MusicVoice *m, int channels)
{
    return m->mem && m->depth > 0 && channels >= 1 && channels <= 2 &&
           (size_t)m->depth * STREAM_FRAMES * (size_t)channels * sizeof(int16_t) <= m->memBytes;
}

/* audioPlayerInit: allocate both voices' stream queues, once. Preferred depth first; if linearAlloc refuses, STREAM_BUFS_FALLBACK
 * (only when that is smaller); if that fails too the voice cannot stream (depth 0: every open reports "music: no linear memory").
 * Order: voice 0, then voice 1. The outcome is logged once by audioPlayerLog, never silently. */
static void musicQueueInit(void)
{
    for (int voice = 0; voice < MUSIC_VOICES; voice++) {
        MusicVoice *m = &A.music[voice];
        const int preferred = voice ? STREAM_BUFS_V1 : STREAM_BUFS_V0;
        int depth = preferred;
        m->mem = NULL; m->memBytes = 0; m->depth = 0;
        for (;;) {
            const size_t bytes = (size_t)depth * STREAM_FRAMES * 2 * sizeof(int16_t);
            m->mem = (int16_t *)linearAlloc(bytes);
            if (m->mem) { m->memBytes = bytes; m->depth = depth; break; }
            if (depth > STREAM_BUFS_FALLBACK) depth = STREAM_BUFS_FALLBACK; else break;
        }
        A.depthNote[voice] = !m->mem ? 2 : m->depth != preferred ? 1 : 0;
    }
}

static u32 musicStreamResult(const MusicReader *r)
{
    const AudioStream *s = &r->stream;
    if (s->error) return MUSIC_READ_ERROR;
    return !s->loop && s->pos >= s->h.frames ? MUSIC_EOF : MUSIC_READING;
}

static void closeMusicSource(MusicReader *r)
{
    if (r->file) { fclose(r->file); r->file = NULL; }
}

/* Reader thread, async clips only: what musicOpen does on the game thread for a synchronous open. */
static bool openMusicSource(MusicReader *r)
{
    uint8_t hb[AUDIO_HEADER_SIZE];
    AudioMusicHeader h;
    int rc = -2;
    u64 t0 = svcGetSystemTick();
    r->file = fopen(r->path, "rb");
    readerIoNote(t0);
    if (r->file) {
        rc = -3;
        t0 = svcGetSystemTick();
        const size_t hgot = fread(hb, 1, sizeof(hb), r->file);
        readerIoNote(t0);
        if (hgot == sizeof(hb) && audioParseMusicHeader(hb, sizeof(hb), &h) == 0 &&
            audioStreamOpen(&r->stream, &h, fileRead, fileSeek, r->file, r->loop) == 0) {
            r->hdr = h;
            rc = 0;
        }
    }
    r->openRc = rc;
    __atomic_store_n(&r->openState, rc == 0 ? OPEN_READY : OPEN_FAILED, __ATOMIC_RELEASE);
    return rc == 0;
}

static void prefetchMusic(void *arg)
{
    MusicReader *r = arg;
    u32 written = 0;
    u32 result = MUSIC_READING;
    tlsMusicReader = true;
    if (r->path[0] && !openMusicSource(r)) result = MUSIC_READ_ERROR;
    while (result == MUSIC_READING) {
        LightEvent_Wait(&r->wake);
        while (!__atomic_load_n(&r->stopping, __ATOMIC_ACQUIRE)) {
            u32 consumed = __atomic_load_n(&r->consumed, __ATOMIC_ACQUIRE);
            if (written - consumed >= PREFETCH_BUFS) break;
            unsigned slot = written % PREFETCH_BUFS;
            u32 n = audioStreamRead(&r->stream, r->chunks[slot].pcm, STREAM_FRAMES);
            if (n) {
                r->chunks[slot].frames = n;
                __atomic_store_n(&r->written, ++written, __ATOMIC_RELEASE);
            }
            result = musicStreamResult(r);
            if (result != MUSIC_READING) break;
        }
        if (__atomic_load_n(&r->stopping, __ATOMIC_ACQUIRE)) break;
    }
    __atomic_store_n(&r->result, result, __ATOMIC_RELEASE);
    closeMusicSource(r);
}

static void requestMusicStop(MusicReader *r)
{
    if (!r->thread) return;
    __atomic_store_n(&r->stopping, 1, __ATOMIC_RELEASE);
    LightEvent_Signal(&r->wake);
}

enum { QUEUE_OK, QUEUE_RETRY, QUEUE_FATAL };
/* QUEUE_RETRY: the DSP cache flush failed but the stream is kept; the caller leaves the chunk unconsumed and tries again on
 * the next update (AUDIO_FLUSH_RETRY_FRAMES consecutive failures end the stream). */
static int queueMusic(int ch, MusicVoice *m, MusicReader *r, int slot, u32 frames)
{
    ndspWaveBuf *wb = &m->wb[slot];
    u32 samples = frames * (u32)m->channels;
    if (hw() && DSP_FlushDataCache(wb->data_pcm16, samples * sizeof(int16_t)) != 0) {
        A.flushFailures++;
        m->flushFails++;
        if (audioFlushShouldRetry(m->flushFails)) return QUEUE_RETRY;
        setStatus("music: DSP cache flush failed");
        chClear(ch);
        m->on = 0;
        requestMusicStop(r);
        return QUEUE_FATAL;
    }
    m->flushFails = 0;
    wb->nsamples = frames;
    wb->looping = false;
    chAdd(ch, wb, samples);
    m->submittedFrames += frames;
    return QUEUE_OK;
}

static u32 elapsedMs(u64 since) { return (u32)(((svcGetSystemTick() - since) * 1000ull) / SYSCLOCK_ARM11); }

static void noteHitch(u64 since)
{
    u32 ms = elapsedMs(since);
    if (ms < HITCH_MS) return;
    A.hitches++;
    if (ms > A.hitchMaxMs) A.hitchMaxMs = ms;
}

static void pollBankLoad(void);

static MusicReader *voiceReader(int voice) { return &musicReaders[voice][musicActive[voice]]; }
static MusicReader *retiredReader(int voice) { return &musicReaders[voice][!musicActive[voice]]; }

/* Stops the reader and waits at most timeoutNs for its thread. On success the thread is freed and the file closed. */
static bool joinMusicReader(MusicReader *r, u64 timeoutNs)
{
    if (r->thread) {
        requestMusicStop(r);
        if (threadJoin(r->thread, timeoutNs) != 0) return false;
        threadFree(r->thread);
        r->thread = NULL;
    }
    closeMusicSource(r);
    return true;
}

/* Polls (never blocks) for a retired reader that has finished. */
static void reapRetiredReader(int voice)
{
    MusicReader *r = retiredReader(voice);
    if (r->thread && threadJoin(r->thread, 0) == 0) {
        threadFree(r->thread);
        r->thread = NULL;
        closeMusicSource(r);
    }
}

/* Race-loop stop: one short slice, then the reader is retired instead of making the game thread wait on the SD card. */
static void stopMusicReader(int voice)
{
    MusicReader *r = voiceReader(voice);
    if (!r->thread) { closeMusicSource(r); return; }
    u64 t0 = svcGetSystemTick();
    bool done = joinMusicReader(r, MUSIC_STOP_SLICE_NS);
    if (!done) {
        reapRetiredReader(voice);
        MusicReader *spare = retiredReader(voice);
        if (spare->thread && !joinMusicReader(spare, MUSIC_OPEN_WAIT_NS)) { noteHitch(t0); return; }   /* both busy: open fails -5 */
        musicActive[voice] = !musicActive[voice];       /* r now finishes on its own; the voice owns the idle spare */
        A.readersRetired++;
    }
    noteHitch(t0);
}

static bool validMusicVoice(int voice) { return voice >= 0 && voice < MUSIC_VOICES; }

void audioPlayerMusicVoiceStop(int voice)
{
    if (!A.up || !validMusicVoice(voice)) return;
    chClear(musicChannel(voice));
    MusicVoice *m = &A.music[voice];
    m->on = 0;
    m->opening = false;
    m->rate = 0.0f;
    m->submittedFrames = m->reportedFrames = 0;
    stopMusicReader(voice);
}

void audioPlayerMusicStop(void) { audioPlayerMusicVoiceStop(0); }

/* Reader thread: same priority as the game thread and, on a New 3DS, core 2 (see audioReaderPlan), so a busy frame cannot
 * starve it; if core 2 is refused it falls back to the default core. Cached model check: APT is not queried per clip. */
static void readerPlanNow(AudioReaderPlan *plan)
{
    static int newModel = -1;
    s32 mainPriority = 0x30;
    if (newModel < 0) { bool n3 = false; newModel = R_SUCCEEDED(APT_CheckNew3DS(&n3)) && n3 ? 1 : 0; }
    if (R_FAILED(svcGetThreadPriority(&mainPriority, CUR_THREAD_HANDLE))) mainPriority = 0x30;
    audioReaderPlan((int)mainPriority, newModel, plan);
}

__attribute__((noinline)) static Thread createReaderThread(MusicReader *r)   // host-hitch names this site; keep it a call
{
    AudioReaderPlan plan;
    readerPlanNow(&plan);
    Thread t = threadCreate(prefetchMusic, r, plan.stack, plan.priority, plan.core, false);
    if (!t && plan.core != AUDIO_READER_DEFAULT_CORE) {
        plan.core = AUDIO_READER_DEFAULT_CORE;
        t = threadCreate(prefetchMusic, r, plan.stack, plan.priority, plan.core, false);
    }
    if (t) { A.readerPrio = plan.priority; A.readerCore = plan.core; }
    return t;
}

static int musicOpenAsync(int voice, const char *root, const char *rel, int loop)
{
    if (!A.up || !validMusicVoice(voice) || !root || !rel) return -1;
    MusicVoice *m = &A.music[voice];
    const u64 openStart = svcGetSystemTick();
    audioPlayerMusicVoiceStop(voice);
    MusicReader *r = voiceReader(voice);
    if (r->thread) return -5;
    int npath = snprintf(r->path, sizeof(r->path), "%s%s", root, rel);
    if (npath < 0 || (size_t)npath >= sizeof(r->path)) { r->path[0] = 0; return -2; }
    r->loop = loop;
    r->openRc = 0;
    r->written = r->consumed = r->stopping = 0;
    r->result = MUSIC_READING;
    __atomic_store_n(&r->openState, OPEN_PENDING, __ATOMIC_RELEASE);
    /* The voice reads as busy (the radio runner waits on it) but silent until updateMusic has the header. */
    m->rate = 0.0f;
    m->channels = 0;
    m->flushFails = 0;
    m->submittedFrames = m->reportedFrames = 0;
    memset(m->wb, 0, sizeof(m->wb));
    m->nullHead = m->nullCount = 0; m->nullOwed = 0.0;
    m->starved = true;
    LightEvent_Init(&r->wake, RESET_ONESHOT);
    r->thread = createReaderThread(r);
    if (!r->thread) { r->path[0] = 0; setStatus("music: reader unavailable"); return -5; }
    m->on = 1;
    m->opening = true;
    m->lastTick = svcGetSystemTick();
    LightEvent_Signal(&r->wake);
    noteHitch(openStart);
    return 0;
}

/* The level of a music channel. It is 0 unless the voice is playing: the radio writes the master level to idle voices
 * too, and a silent channel must not count in the headroom sum. */
static void musicMix(int voice)
{
    const MusicVoice *m = &A.music[voice];
    const float v = m->on && !m->opening ? m->gain * (float)A.settings.musicPercent / 100.0f : 0.0f;
    setMix(musicChannel(voice), v, v);   /* master is applied by the gate */
}

/* updateMusic, game thread: completes an async open once the reader has primed the queue (the DSP calls stay on this thread).
 * Returns true when the voice is ready to take buffers. A failed clip stops the voice; the radio runner then sees a voice
 * that went idle having played nothing (radio_audio.c e_status), like a missing clip. */
static bool finishMusicOpen(int voice, MusicVoice *m, MusicReader *r, int ch)
{
    const u32 state = __atomic_load_n(&r->openState, __ATOMIC_ACQUIRE);
    if (state == OPEN_PENDING) return false;
    if (state != OPEN_READY) {
        setStatus(r->openRc == -2 ? "music: file missing" : "music: bad .msa");
        audioPlayerMusicVoiceStop(voice);
        return false;
    }
    /* Prime both reader slots before handing the first chunk to the DSP.
     * Poll again next frame if the SD read is still in progress. A short
     * clip (or read error) may finish with fewer than two slots filled. */
    if (musicDepth(m) > 1 && __atomic_load_n(&r->written, __ATOMIC_ACQUIRE) < PREFETCH_BUFS &&
        __atomic_load_n(&r->result, __ATOMIC_ACQUIRE) == MUSIC_READING) return false;
    const AudioMusicHeader h = r->hdr;
    /* The stream queue was allocated at init (musicQueueInit) for a stereo clip: an open never allocates. */
    if (!musicQueueFits(m, h.channels)) { audioPlayerMusicVoiceStop(voice); setStatus("music: no linear memory"); return false; }
    m->channels = h.channels;
    m->rate = (float)h.rate;
    chReset(ch);
    chInterp(ch, NDSP_INTERP_POLYPHASE);
    chRate(ch, (float)h.rate);
    chFormat(ch, h.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    m->opening = false;
    musicMix(voice);
    if (hw()) ndspChnSetPaused(ch, m->paused || A.paused);
    for (int i = 0; i < musicDepth(m); i++) m->wb[i].data_pcm16 = m->mem + (size_t)i * STREAM_FRAMES * (size_t)m->channels;
    m->lastTick = svcGetSystemTick();
    return true;
}

static int musicOpen(int voice, const char *root, const char *rel, int loop)
{
    char p[224]; uint8_t hb[AUDIO_HEADER_SIZE]; AudioMusicHeader h;
    if (!A.up || !validMusicVoice(voice) || !root || !rel) return -1;
    MusicVoice *m = &A.music[voice];
    int ch = musicChannel(voice);
    const u64 openStart = svcGetSystemTick();
    audioPlayerMusicVoiceStop(voice);
    MusicReader *r = voiceReader(voice);
    if (r->thread) return -5;
    int npath = snprintf(p, sizeof(p), "%s%s", root, rel);
    if (npath < 0 || (size_t)npath >= sizeof(p)) return -2;
    r->file = fopen(p, "rb");
    if (!r->file) { setStatus("music: file missing"); return -2; }
    if (fread(hb, 1, sizeof(hb), r->file) != sizeof(hb) || audioParseMusicHeader(hb, sizeof(hb), &h) ||
        audioStreamOpen(&r->stream, &h, fileRead, fileSeek, r->file, loop)) {
        setStatus("music: bad .msa"); audioPlayerMusicVoiceStop(voice); return -3;
    }
    /* The stream queue was allocated at init (musicQueueInit) for a stereo clip; a mono clip uses the first half of it. */
    if (!musicQueueFits(m, h.channels)) { setStatus("music: no linear memory"); audioPlayerMusicVoiceStop(voice); return -4; }
    m->channels = h.channels;
    m->flushFails = 0;
    m->rate = (float)h.rate;
    chReset(ch);
    chInterp(ch, NDSP_INTERP_POLYPHASE);
    chRate(ch, (float)h.rate);
    chFormat(ch, h.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float v = m->gain * (float)A.settings.musicPercent / 100.0f;   /* master is applied by the gate */
    setMix(ch, v, v);
    if (hw()) ndspChnSetPaused(ch, m->paused || A.paused);
    m->submittedFrames = m->reportedFrames = 0;
    memset(m->wb, 0, sizeof(m->wb));
    m->nullHead = m->nullCount = 0; m->nullOwed = 0.0;
    for (int i = 0; i < musicDepth(m); i++) m->wb[i].data_pcm16 = m->mem + (size_t)i * STREAM_FRAMES * (size_t)m->channels;
    m->starved = false;
    r->written = r->consumed = r->stopping = 0;
    r->path[0] = 0;
    /* Prime the sink during loading, then transfer the same decoder and file. */
    for (int i = 0; i < musicDepth(m) && musicStreamResult(r) == MUSIC_READING; i++) {
        u32 n = audioStreamRead(&r->stream, m->wb[i].data_pcm16, STREAM_FRAMES);
        if (!n) break;
        int qr;
        while ((qr = queueMusic(ch, m, r, i, n)) == QUEUE_RETRY) {}   /* bounded: the failure count ends it with QUEUE_FATAL */
        if (qr != QUEUE_OK) { audioPlayerMusicVoiceStop(voice); return -6; }
        m->on = 1;
    }
    if (!m->on) setMix(ch, 0.0f, 0.0f);   /* nothing was queued: a silent voice is not in the headroom sum */
    r->result = musicStreamResult(r);
    if (r->result == MUSIC_READING) {
        LightEvent_Init(&r->wake, RESET_ONESHOT);
        r->thread = createReaderThread(r);
        if (!r->thread) {
            audioPlayerMusicVoiceStop(voice); setStatus("music: reader unavailable"); return -5;
        }
        LightEvent_Signal(&r->wake);
    } else {
        closeMusicSource(r);
        if (r->result == MUSIC_READ_ERROR) {
            setStatus("music: read error");
            if (!m->on) return -3;
        }
    }
    m->lastTick = svcGetSystemTick();
    noteHitch(openStart);
    return 0;
}

int audioPlayerMusicOpen(const char *rel, int loop)
{
    if (A.up) A.music[0].gain = A.streamGain;
    return musicOpen(0, A.root, rel, loop);
}

void audioPlayerMusicSetGain(float gain)
{
    if (!A.up) return;
    A.streamGain = !(gain > 0.0f) ? 0.0f : gain > 1.0f ? 1.0f : gain;
    audioPlayerMusicVoiceGain(0, A.streamGain);
}

unsigned audioPlayerMusicSetting(void) { return A.up ? A.musicSetting : MUSIC_LEVEL_DEFAULT; }

int audioPlayerMusicVoiceOpenAt(int voice, const char *root, const char *rel)
{
    return musicOpenAsync(voice, root, rel, 0);
}

/* Frontend clips: same stream as audioPlayerMusicOpen, but fopen, the header read and the first decode all run on the reader
 * thread, so the menu's first frames never wait on the SD card (console log 12 Dec: musicOpen cost the game thread 102 to
 * 104 ms at every frontend entry). A missing or bad clip is accepted here and then ends the voice (audioPlayerMusicPlaying
 * goes false), like the radio clips. */
int audioPlayerMusicOpenAsync(const char *rel, int loop)
{
    if (A.up) A.music[0].gain = A.streamGain;
    return musicOpenAsync(0, A.root, rel, loop);
}

int audioPlayerMusicVoiceBusy(int voice) { return A.up && validMusicVoice(voice) && A.music[voice].on; }
int audioPlayerMusicPlaying(void) { return audioPlayerMusicVoiceBusy(0); }
int audioPlayerMusicVoiceDepth(int voice) { return A.up && validMusicVoice(voice) ? A.music[voice].depth : 0; }
size_t audioPlayerMusicVoiceQueueBytes(int voice) { return A.up && validMusicVoice(voice) ? A.music[voice].memBytes : 0; }

uint32_t audioPlayerMusicVoiceRate(int voice)
{
    return A.up && validMusicVoice(voice) ? (u32)A.music[voice].rate : 0;
}

uint32_t audioPlayerMusicVoiceFrames(int voice)
{
    if (!A.up || !validMusicVoice(voice)) return 0;
    MusicVoice *m = &A.music[voice];
    if (!m->on || m->paused || A.paused) return m->reportedFrames;
    u32 pending = 0, current = 0, partial = 0;
    for (int i = 0; i < musicDepth(m); i++) {
        const ndspWaveBuf *wb = &m->wb[i];
        if (wb->status == NDSP_WBUF_QUEUED || wb->status == NDSP_WBUF_PLAYING)
            pending += wb->nsamples;
        if (wb->status == NDSP_WBUF_PLAYING) current = wb->nsamples;
    }
    if (!hw() && m->nullCount) {
        current = m->wb[m->nullQueue[m->nullHead]].nsamples;
        partial = (u32)m->nullOwed;
    } else if (hw() && current) partial = ndspChnGetSamplePos(musicChannel(voice));
    if (partial > current) partial = current;
    u32 frames = pending <= m->submittedFrames ? m->submittedFrames - pending + partial : 0;
    if (frames > m->reportedFrames) m->reportedFrames = frames;
    return m->reportedFrames;
}

void audioPlayerMusicVoiceGain(int voice, float gain)
{
    if (!A.up || !validMusicVoice(voice)) return;
    MusicVoice *m = &A.music[voice];
    m->gain = !(gain > 0.0f) ? 0.0f : gain > 1.0f ? 1.0f : gain;
    musicMix(voice);
}

void audioPlayerMusicVoicePause(int voice, int paused)
{
    if (!A.up || !validMusicVoice(voice)) return;
    MusicVoice *m = &A.music[voice];
    audioPlayerMusicVoiceFrames(voice);
    m->paused = paused != 0;
    m->lastTick = svcGetSystemTick();
    if (hw()) ndspChnSetPaused(musicChannel(voice), m->paused || A.paused);
}

static void updateMusic(int voice, bool refillOnly)
{
    MusicVoice *m = &A.music[voice];
    MusicReader *r = voiceReader(voice);
    int ch = musicChannel(voice);
    /* When a save is inside the FS service scope, do not join a reader,
     * close a file or finish an open (even an open that failed). */
    if (refillOnly) {
        if (!m->on || m->opening) return;
    } else reapRetiredReader(voice);
    nullAdvance(m);
    if (!m->on) return;
    if (m->opening && !finishMusicOpen(voice, m, r, ch)) return;
    int queuedBefore = 0, submitted = 0;
    const u32 playedBefore = m->submittedFrames;
    for (int i = 0; i < musicDepth(m); i++) {
        int st = m->wb[i].status;
        if (st == NDSP_WBUF_QUEUED || st == NDSP_WBUF_PLAYING) queuedBefore++;
    }
    u32 consumed = __atomic_load_n(&r->consumed, __ATOMIC_RELAXED);
    u32 ready = __atomic_load_n(&r->written, __ATOMIC_ACQUIRE);
    const bool readerEmpty = consumed == ready;
    for (int i = 0; i < musicDepth(m); i++) {
        ndspWaveBuf *wb = &m->wb[i];
        if (wb->status == NDSP_WBUF_QUEUED || wb->status == NDSP_WBUF_PLAYING) continue;
        if (consumed == ready) break;
        unsigned slot = consumed % PREFETCH_BUFS;
        u32 n = r->chunks[slot].frames;
        memcpy(wb->data_pcm16, r->chunks[slot].pcm, n * (u32)m->channels * sizeof(int16_t));
        int qr = queueMusic(ch, m, r, i, n);
        if (qr == QUEUE_FATAL) return;
        if (qr == QUEUE_RETRY) break;      /* chunk stays unconsumed; the next update copies and flushes it again */
        consumed++;
        submitted++;
    }
    if (submitted) {
        __atomic_store_n(&r->consumed, consumed, __ATOMIC_RELEASE);
        LightEvent_Signal(&r->wake);
    }
    u32 result = __atomic_load_n(&r->result, __ATOMIC_ACQUIRE);
    bool more = result == MUSIC_READING || consumed != __atomic_load_n(&r->written, __ATOMIC_ACQUIRE);
    if (!queuedBefore && (submitted || more) && !m->starved) {
        /* An empty DSP queue with a ready chunk means something different
         * from finding the reader empty too. These flags can overlap. */
        const u32 ms = elapsedMs(A.musicTick);
        A.underruns++;
        A.gap[voice].count++;
        if (readerEmpty) A.gap[voice].emptyReader++;
        if (playedBefore <= (u32)musicDepth(m) * STREAM_FRAMES) A.gap[voice].firstQueue++;
        if (ms >= 100) A.gap[voice].longUpdate++;
        if (ms > A.gap[voice].peakMs) A.gap[voice].peakMs = ms;
    }
    m->starved = !queuedBefore && !submitted;
    if (!queuedBefore && !submitted && !more) {
        m->reportedFrames = m->submittedFrames;
        m->on = 0;
        A.mixNow[ch][0] = A.mixNow[ch][1] = 0.0f;
        if (result == MUSIC_READ_ERROR) setStatus("music: read error");
    }
}

void audioPlayerRefillMusic(void)
{
    if (!A.up) return;
    for (int voice = 0; voice < MUSIC_VOICES; voice++) updateMusic(voice, true);
    A.musicTick = svcGetSystemTick();
}

void audioPlayerUpdate(void)
{
    if (!A.up) return;
    pollBankLoad();
    for (int voice = 0; voice < MUSIC_VOICES; voice++) updateMusic(voice, false);
    const u64 now = svcGetSystemTick();
    A.musicTick = now;
    float ticks = (float)(now - A.headroomTick) * 30.0f / (float)SYSCLOCK_ARM11;
    A.headroomTick = now;
    headroomStep(ticks > 30.0f ? 30.0f : ticks);
    /* The bus over every channel: samples are taken to be full scale, so this is the worst case. */
    const float bus = mixSum(), bound = bus * A.headroom;
    if (A.engineOn) {
        A.cue.busFrames++;
        if (bus > A.cue.busMax) A.cue.busMax = bus;
        if (bound > A.cue.boundMax) A.cue.boundMax = bound;
        if (A.headroom < A.cue.kMin) A.cue.kMin = A.headroom;
        if (bound > 1.0f) A.cue.busOver++;
        if (A.tyreOn && bus > A.cue.busMaxTyre) A.cue.busMaxTyre = bus;
    }
}

/* ---------------------------------------------------------------- banks and SFX */
static bool ringHeld(int voice)
{
    for (int i = 0; i < EXTRA_LOOPS; i++) if (A.extra[i].ring == voice) return true;
    return false;
}

void audioPlayerFreeBank(int slot)
{
    if (slot < 0 || slot >= AUDIO_MAX_BANKS || !A.banks[slot].data) return;
    if (A.engineSlot == slot) audioPlayerEngineStop();
    if (A.city.commonBank == slot) audioPlayerOpponentStop();   /* their voices play from it */
    if (A.city.bank == slot) {
        audioPlayerCityStop();
        A.city.bank = -1;
    }
    if (A.city.commonBank == slot) {
        audioPlayerReceptionStop();
        audioPlayerCityStop();
        A.city.commonBank = -1;
    }
    if (A.rain.bank == slot) {
        audioPlayerRainStop();
        A.rain.bank = -1;
    }
    for (int v = 0; v < SFX_VOICES; v++) if (!ringHeld(v)) chClear(CH_SFX + v);   /* voices may point into it */
    linearFree(A.banks[slot].data);
    memset(&A.banks[slot], 0, sizeof(Bank));
}

int audioPlayerCheckCityTable(const char *circuit, AudioCityTable *info)
{
    if (!A.up) return -1;
    audioPlayerCityStop();
    free(A.city.data);
    A.city.data = NULL;
    if (A.city.bank >= 0) audioPlayerFreeBank(A.city.bank);
    A.city.bank = -1;
    char filename[200];
    path(filename, sizeof filename, "audio/city_emitters.msae");
    FILE *file = fopen(filename, "rb");
    if (!file) return errno == ENOENT ? 0 : -1;
    uint8_t *bytes = malloc(AUDIO_CITY_MAX_SIZE + 1u);
    if (!bytes) {
        fclose(file);
        return -1;
    }
    size_t size = fread(bytes, 1, AUDIO_CITY_MAX_SIZE + 1u, file);
    int rc = ferror(file) ? -1 : audioParseCityTable(bytes, size, circuit, info);
    fclose(file);
    if (rc != 0) {
        free(bytes);
        return rc;
    }
    A.city.data = bytes;
    A.city.table = *info;
    return 1;
}

/* The part of a bank load after its bytes are in b->data: parse, flush for the DSP, sound set. Returns the slot or <0. */
static int installBank(int slot, const char *rel, size_t size)
{
    Bank *b = &A.banks[slot];
    if (b->size != size || audioParseSfxBank(b->data, b->size, &b->count, &b->doff, &b->dsz)) {
        linearFree(b->data); memset(b, 0, sizeof(*b)); setStatus("bank: bad .mss"); return -5;
    }
    if (hw()) DSP_FlushDataCache(b->data, b->size);
    b->soundSet = audioEngineSoundSet(rel);
    if (!strcmp(rel, "audio/sfx/COMMONBANK.mss")) A.city.commonBank = slot;
    return slot;
}

static int freeBankSlot(void)
{
    for (int i = 0; i < AUDIO_MAX_BANKS; i++) if (!A.banks[i].data && !A.banks[i].pending) return i;
    return -1;
}

int audioPlayerLoadBank(const char *rel)
{
    char p[200]; int slot;
    if (!A.up) return -1;
    slot = freeBankSlot();
    if (slot < 0) return -2;
    path(p, sizeof(p), rel);
    FILE *f = fopen(p, "rb");
    if (!f) { setStatus("bank: file missing"); return -3; }
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    Bank *b = &A.banks[slot];
    b->failRc = 0;
    b->data = size > 0 ? (uint8_t *)linearAlloc((size_t)size) : NULL;
    if (!b->data) { fclose(f); setStatus("bank: no linear memory"); return -4; }
    b->size = fread(b->data, 1, (size_t)size, f);
    fclose(f);
    return installBank(slot, rel, (size_t)size);
}

/* The city ambience banks by emitter variant: 0 = common, 1..3 = the circuit's own (AudioCityTable.cityBank). */
static const char *const cityBankFiles[] = {
    "audio/sfx/COMMONBANK.mss", "audio/sfx/LONDON.mss", "audio/sfx/SANFRANCISCO.mss", "audio/sfx/TOKYO.mss"
};

int audioPlayerPreloadCityBanks(void)
{
    int loaded = 0;
    if (!A.up || !A.city.data) return 0;                 /* no city table: the lazy path would load nothing either */
    if (A.city.commonBank == -1) {                        /* exactly what audioPlayerCityTick does at the first key of a variant-0 emitter */
        A.city.commonBank = audioPlayerLoadBank(cityBankFiles[0]);
        if (A.city.commonBank < 0) A.city.commonBank = -2;
        else loaded++;
    }
    const unsigned variant = A.city.table.cityBank;
    if (variant >= 1u && variant <= 3u && A.city.bank == -1) {   /* ... and of a variant-1 emitter: the circuit's bank */
        A.city.bank = audioPlayerLoadBank(cityBankFiles[variant]);
        if (A.city.bank < 0) A.city.bank = -2;
        else loaded++;
    }
    return loaded;
}

/* Asynchronous bank load (the frontend's cursor bank, A menu-entry open). A helper thread does the fopen and the read into
 * ordinary memory (nothing of libctru's linear allocator or the DSP is touched off the game thread); the game thread finishes
 * the load in audioPlayerUpdate (copy into linear memory, parse, flush) when the helper is done. One load at a time. The slot is
 * reserved at once (pending), so what plays is what audioPlayerLoadBank would have given, only available a few frames later. */
#define AUDIO_BANK_LOADER_STACK 16384u   /* tools/audio_wire_fake mirrors this value to tell the helper from the music reader */
enum { BL_IDLE, BL_RUNNING, BL_DONE };
static struct {
    Thread thread;
    char path[200], rel[96];
    int slot, rc;
    uint8_t *buf;
    size_t size;
    u32 state;                    /* BL_*; the helper stores BL_DONE with release after buf, size and rc */
    u64 startTick;
} g_bankLoader;

static void bankLoaderMain(void *arg)
{
    (void)arg;
    int rc = 0;
    uint8_t *buf = NULL;
    size_t got = 0;
    FILE *f = fopen(g_bankLoader.path, "rb");
    if (!f) rc = -3;
    else {
        fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
        buf = size > 0 ? (uint8_t *)malloc((size_t)size) : NULL;
        if (!buf) rc = -4;
        else {
            got = fread(buf, 1, (size_t)size, f);
            if (got != (size_t)size) rc = -5;
        }
        fclose(f);
    }
    if (rc && buf) { free(buf); buf = NULL; }
    g_bankLoader.buf = buf;
    g_bankLoader.size = got;
    g_bankLoader.rc = rc;
    __atomic_store_n(&g_bankLoader.state, BL_DONE, __ATOMIC_RELEASE);
}

/* Game thread: the helper is done (or being waited for): collect it and install the bank. */
static void finishBankLoad(u64 joinNs)
{
    if (!g_bankLoader.thread) return;
    if (threadJoin(g_bankLoader.thread, joinNs) != 0) return;     /* still leaving: next update */
    threadFree(g_bankLoader.thread);
    g_bankLoader.thread = NULL;
    uint8_t *buf = g_bankLoader.buf;
    g_bankLoader.buf = NULL;
    g_bankLoader.state = BL_IDLE;
    Bank *b = &A.banks[g_bankLoader.slot];
    int rc = g_bankLoader.rc;
    if (!A.up || !b->pending) { free(buf); return; }              /* the player was reset meanwhile */
    b->pending = false;
    if (rc == -3) setStatus("bank: file missing");
    else if (rc == -4) setStatus("bank: no linear memory");
    else if (rc) setStatus("bank: bad .mss");
    if (!rc) {
        b->data = (uint8_t *)linearAlloc(g_bankLoader.size);
        if (!b->data) { setStatus("bank: no linear memory"); rc = -4; }
        else {
            memcpy(b->data, buf, g_bankLoader.size);
            b->size = g_bankLoader.size;
            rc = installBank(g_bankLoader.slot, g_bankLoader.rel, g_bankLoader.size) < 0 ? -5 : 0;
        }
    }
    free(buf);
    b->failRc = rc;
}

static void pollBankLoad(void)
{
    if (g_bankLoader.thread && __atomic_load_n(&g_bankLoader.state, __ATOMIC_ACQUIRE) == BL_DONE) finishBankLoad(0);
}

int audioPlayerLoadBankAsync(const char *rel)
{
    if (!A.up || !rel) return -1;
    if (g_bankLoader.thread) return -6;                           /* one at a time: the caller loads it synchronously */
    const int slot = freeBankSlot();
    if (slot < 0) return -2;
    if (snprintf(g_bankLoader.rel, sizeof g_bankLoader.rel, "%s", rel) >= (int)sizeof g_bankLoader.rel) return -2;
    path(g_bankLoader.path, sizeof g_bankLoader.path, rel);
    g_bankLoader.slot = slot;
    g_bankLoader.rc = 0;
    g_bankLoader.buf = NULL;
    g_bankLoader.size = 0;
    g_bankLoader.state = BL_RUNNING;
    A.banks[slot].failRc = 0;
    AudioReaderPlan plan;
    readerPlanNow(&plan);
    g_bankLoader.thread = threadCreate(bankLoaderMain, NULL, AUDIO_BANK_LOADER_STACK, plan.priority, plan.core, false);
    if (!g_bankLoader.thread && plan.core != AUDIO_READER_DEFAULT_CORE)
        g_bankLoader.thread = threadCreate(bankLoaderMain, NULL, AUDIO_BANK_LOADER_STACK, plan.priority, AUDIO_READER_DEFAULT_CORE, false);
    if (!g_bankLoader.thread) { g_bankLoader.state = BL_IDLE; return -6; }
    A.banks[slot].pending = true;
    return slot;
}

int audioPlayerBankState(int slot)
{
    if (!A.up || slot < 0 || slot >= AUDIO_MAX_BANKS) return -1;
    if (A.banks[slot].pending) pollBankLoad();
    if (A.banks[slot].data) return 1;
    if (A.banks[slot].pending) return 0;
    return A.banks[slot].failRc ? A.banks[slot].failRc : -1;
}

int audioPlayerBankWait(int slot)
{
    if (!A.up || slot < 0 || slot >= AUDIO_MAX_BANKS) return -1;
    if (A.banks[slot].pending) {
        while (g_bankLoader.thread && g_bankLoader.slot == slot && A.banks[slot].pending) finishBankLoad(MUSIC_JOIN_NS);
    }
    return audioPlayerBankState(slot);
}

/* Player shut down or restarted: a helper still reading is joined (it ends on its own after at most one bank's read). */
static void abandonBankLoad(void)
{
    if (!g_bankLoader.thread) return;
    if (threadJoin(g_bankLoader.thread, MUSIC_JOIN_NS) != 0) return;   /* stuck: leave it; audioPlayerLoadBankAsync then answers -6 */
    threadFree(g_bankLoader.thread);
    g_bankLoader.thread = NULL;
    free(g_bankLoader.buf);
    g_bankLoader.buf = NULL;
    g_bankLoader.state = BL_IDLE;
}

/* The original level law (audio_codec.h): the cue's byte v, its category's working byte (A.engineByte for the engine,
 * g_cat for the others) and the distance byte of a positional voice.
 * audio.cfg sfx_volume stays a linear port trim on top (default 100). */
static float voiceGain(unsigned v, unsigned category, unsigned distance)
{
    return audioLevelGain(audioLevelByte(v, A.sfxByte, category) * distance / 255u) * (float)A.settings.sfxPercent / 100.0f;
}

static int startEntry(int ch, ndspWaveBuf *wb, ndspWaveBuf *tail, const Bank *b, int entry,
                      float pitch, float left, float right, int loop)
{
    AudioSfxEntry e;
    if (audioSfxEntry(b->data, b->size, (uint32_t)entry, &e) || !e.frames) return -1;
    uint32_t intro = loop && tail && (e.flags & 1u) ? e.loopStart : 0;
    if (intro >= e.frames) return -1;
    chClear(ch);
    chReset(ch);
    chInterp(ch, NDSP_INTERP_LINEAR);
    chFormat(ch, NDSP_FORMAT_MONO_PCM16);
    chRate(ch, (float)e.rate * pitch);
    if (!loop && pitch > 0.0f)   /* generous: 25% longer than the sample and 0.1 s */
        A.chEnd[ch] = svcGetSystemTick() +
                      (u64)(((double)e.frames * 1.25 / ((double)e.rate * (double)pitch) + 0.1) * (double)SYSCLOCK_ARM11);
    setMix(ch, left, right);
    memset(wb, 0, sizeof(*wb));
    wb->data_pcm16 = (int16_t *)(b->data + b->doff + e.offset);
    wb->nsamples = intro ? intro : e.frames;
    wb->looping = loop && !intro;
    chAdd(ch, wb, wb->nsamples);
    if (intro) {
        memset(tail, 0, sizeof(*tail));
        tail->data_pcm16 = wb->data_pcm16 + intro;
        tail->nsamples = e.frames - intro;
        tail->looping = true;
        chAdd(ch, tail, tail->nsamples);
    }
    return 0;
}

int audioPlayerPlayCue(unsigned category, int slot, int prog, float pitch, float volume, float pan, int loop)
{
    if (!A.up || slot < 0 || slot >= AUDIO_MAX_BANKS || !A.banks[slot].data) return -1;
    int entry = audioSfxFindProgram(A.banks[slot].data, A.banks[slot].size, prog);
    if (entry < 0) return -2;
    const float byte = !(volume > 0.0f) ? 0.0f : volume > 1.0f ? 255.0f : volume * 255.0f;
    const unsigned group = category == AUDIO_CAT_ENGINE ? A.engineByte : category < AUDIO_CATEGORIES ? g_cat[category] : 255u;
    float v = voiceGain((unsigned)lroundf(byte), group, 255u);
    float l = v * (pan > 0.0f ? 1.0f - pan : 1.0f), r = v * (pan < 0.0f ? 1.0f + pan : 1.0f);
    const int voices = A.engineLayerStatus > 0 ? PROFILE_SFX_VOICES : SFX_VOICES;   /* layered engine owns the last four */
    int voice = A.nextVoice % voices;
    while (ringHeld(voice)) voice = (voice + 1) % voices;   /* an engine loop owns it; at least one is never held */
    A.nextVoice = (voice + 1) % voices;
    A.opp.ringTag[voice] = 0;   /* a layer voice that was on it is gone */
    A.cue.sfxPlays++;
    if (startEntry(CH_SFX + voice, &A.sfxWb[voice][0], &A.sfxWb[voice][1], &A.banks[slot], entry, pitch, l, r, loop)) return -3;
    return voice;
}

int audioPlayerPlaySfx(int slot, int prog, float pitch, float volume, float pan, int loop)
{
    return audioPlayerPlayCue(AUDIO_CAT_EVENT, slot, prog, pitch, volume, pan, loop);
}

static void cityStopVoice(int voice)
{
    if (A.city.voices[voice].emitter < 0) return;
    chClear(CH_CITY + voice);
    A.city.voices[voice].emitter = -1;
    A.city.voices[voice].life = 0;
}

/* Every voice of one emitter: a layered program (two program layers, A2-19) keys two. */
static void cityStopEmitter(unsigned slot)
{
    for (int voice = 0; voice < CITY_VOICES; ++voice)
        if (A.city.voices[voice].emitter == (int)slot) cityStopVoice(voice);
}

void audioPlayerCityStop(void)
{
    for (int voice = 0; voice < CITY_VOICES; ++voice) cityStopVoice(voice);
    A.city.activeLayout = -1;
}

void audioPlayerReceptionStop(void)
{
    for (int i = 0; i < A.reception.voices; i++) chClear(CH_CITY + RECEPTION_CITY_BASE + i);
    A.reception.voices = 0;
}

void audioPlayerReceptionTick(int startVoices, int stopVoices, int noiseByte)
{
    if (!A.up || A.paused || A.hold) {
        audioPlayerReceptionStop();
        return;
    }
    if (stopVoices) {
        audioPlayerReceptionStop();
        return;
    }
    if (startVoices) {
        audioPlayerReceptionStop();
        if (A.city.commonBank == -1) {
            A.city.commonBank = audioPlayerLoadBank("audio/sfx/COMMONBANK.mss");
            if (A.city.commonBank < 0) A.city.commonBank = -2;
        }
        if (A.city.commonBank >= 0) {
            static const int progs[2] = {6, 33};
            const Bank *bank = &A.banks[A.city.commonBank];
            int cap = CITY_VOICES - (int)A.opp.cityTaken;
            if (cap > 2) cap = 2;
            for (int i = 0; i < cap; i++) {
                cityStopVoice(RECEPTION_CITY_BASE + i);
                const int entry = audioSfxFindProgram(bank->data, bank->size, progs[i]);
                if (entry >= 0 && !startEntry(CH_CITY + RECEPTION_CITY_BASE + i,
                                              &A.reception.buffers[i][0], &A.reception.buffers[i][1],
                                              bank, entry, 1.0f, 0.0f, 0.0f, 1))
                    A.reception.voices = i + 1;
            }
        }
    }
    if (A.reception.voices > 0 && noiseByte >= 0) {
        const unsigned v = (unsigned)noiseByte > 255u ? 255u : (unsigned)noiseByte;
        const float gain = voiceGain(v, g_cat[AUDIO_CAT_EVENT], 255u);
        for (int i = 0; i < A.reception.voices; i++)
            setMix(CH_CITY + RECEPTION_CITY_BASE + i, gain, gain);
    }
}

static unsigned cityRandom(void)
{
    A.city.rng = A.city.rng * 0x41c64e6du + 0x3039u;
    return (A.city.rng >> 16) & 0x7fffu;
}

static unsigned cityTimingWord(const uint8_t *record, unsigned word)
{
    return record[24 + 2 * word] | ((unsigned)record[25 + 2 * word] << 8);
}

static void cityRestartTimers(const uint8_t *layout)
{
    for (unsigned i = 0; i < layout[0]; ++i) {
        const uint8_t *record = layout + 1 + i * AUDIO_CITY_RECORD_SIZE;
        unsigned slot = record[4];
        A.city.timing[slot].fade = 0;
        A.city.timing[slot].note = 0;
        A.city.timing[slot].sequence = -1;
        A.city.timing[slot].nextNote = cityTimingWord(record, 2);
        A.city.timing[slot].tick = cityTimingWord(record, 4);
        A.city.timing[slot].period = cityTimingWord(record, 5);
        A.city.timing[slot].duration = cityTimingWord(record, 6);
    }
}

static void cityRollPeriod(const uint8_t *record, unsigned slot, unsigned mode)
{
    unsigned low = cityTimingWord(record, 0), high = cityTimingWord(record, 1);
    unsigned gateLow = cityTimingWord(record, 2), gateHigh = cityTimingWord(record, 3);
    unsigned period = low + (high > low ? cityRandom() % (high - low) : 0);
    unsigned duration = gateLow + (mode < 3 && gateHigh > gateLow ? cityRandom() % (gateHigh - gateLow) : 0);
    A.city.timing[slot].tick = 0;
    A.city.timing[slot].period = period;
    A.city.timing[slot].duration = duration > period && period >= 16 ? period - 16 : duration;
}

static void cityAdvanceTimedEmitter(const uint8_t *record, const AudioCityEmitter *emitter,
                                   int voice, unsigned spatial, float left, float right)
{
    unsigned slot = emitter->slot;
    unsigned tick = ++A.city.timing[slot].tick;
    unsigned duration = A.city.timing[slot].duration;
    if (emitter->mode == 3) {
        if (tick == A.city.timing[slot].period) cityRollPeriod(record, slot, emitter->mode);
        return;
    }
    if (emitter->mode == 1) {
        if (tick == duration) {
            if (voice >= 0) cityStopEmitter(slot);
        } else if (tick == A.city.timing[slot].period) cityRollPeriod(record, slot, emitter->mode);
        return;
    }

    unsigned fade = A.city.timing[slot].fade;
    if (tick < duration) {
        if (fade + 3 < emitter->gain) fade += 4;
    } else {
        if (fade < 4) {
            if (voice >= 0) cityStopEmitter(slot);
            voice = -1;
        } else {
            fade -= 4;
        }
        if (tick == A.city.timing[slot].period) cityRollPeriod(record, slot, emitter->mode);
    }
    A.city.timing[slot].fade = fade;
    if (voice >= 0) {
        float gain = voiceGain(fade, g_cat[AUDIO_CAT_AMBIENT], spatial);
        for (int other = 0; other < CITY_VOICES; ++other)
            if (A.city.voices[other].emitter == (int)slot) setMix(CH_CITY + other, gain * left, gain * right);
    }
}

static unsigned citySequenceNote(const uint8_t *row, unsigned slot)
{
    unsigned note = A.city.timing[slot].note++;
    const uint8_t *entry = A.city.data + 20 + 2 * (row[0] * 60u + note);
    unsigned jitter = row[6];
    A.city.timing[slot].nextNote += row[2] - jitter +
        (jitter ? cityRandom() % (2 * jitter + 1) : 0);
    return entry[0] | ((unsigned)entry[1] << 8);
}

static unsigned cityPatternPitch(const uint8_t *record, unsigned slot)
{
    unsigned pitch = 0;
    if (A.city.timing[slot].note < record[41] && A.city.timing[slot].tick == A.city.timing[slot].nextNote)
        pitch = citySequenceNote(record + 38, slot);
    if (++A.city.timing[slot].tick == A.city.timing[slot].period) {
        cityRollPeriod(record, slot, 4);
        A.city.timing[slot].note = A.city.timing[slot].nextNote = 0;
    }
    return pitch;
}

static unsigned cityClockPitch(const uint8_t *record, unsigned slot, unsigned localSeconds)
{
    unsigned minute = localSeconds / 60 % 60, second = localSeconds % 60;
    int active = A.city.timing[slot].sequence;
    unsigned pitch = 0;
    if (active >= 0) {
        const uint8_t *row = record + 38 + 8 * active;
        unsigned notes = row[3];
        if (row[1]) {
            notes = (localSeconds / 3600) % 12;
            if (!notes) notes = 12;
        }
        if (A.city.timing[slot].note < notes) {
            if (A.city.timing[slot].tick == A.city.timing[slot].nextNote)
                pitch = citySequenceNote(row, slot);
        } else if (row[5] != second) {
            A.city.timing[slot].sequence = -1;
        }
        ++A.city.timing[slot].tick;
    }
    if (A.city.timing[slot].sequence < 0) {
        for (int i = 0; i < 5; ++i) {
            const uint8_t *row = record + 38 + 8 * i;
            if (row[3] && minute == row[4] && second == row[5]) {
                A.city.timing[slot].sequence = i;
                A.city.timing[slot].tick = A.city.timing[slot].note = A.city.timing[slot].nextNote = 0;
                break;
            }
        }
    }
    return pitch;
}

static unsigned cityLimitChange(unsigned previous, unsigned target, unsigned step)
{
    if (target > previous + step) return previous + step;
    if (previous > target + step) return previous - step;
    return target;
}

void audioPlayerCitySetAxes(const float right[3], const float forward[3])
{
    memcpy(A.city.right, right, sizeof A.city.right);
    memcpy(A.city.forward, forward, sizeof A.city.forward);
}

void audioPlayerCityTick(unsigned night, unsigned weather, unsigned override,
                         const float eye[3], float near, int warm, unsigned localSeconds)
{
    const char *const *const banks = cityBankFiles;
    if (!A.city.data || A.paused || night > 1 || override > 1) return;
    unsigned rain = weather > 2 ? 2 : weather;
    int selected = A.city.data[8 + night * 6 + rain * 2 + override];
    const uint8_t *layout = A.city.data + A.city.table.layoutOffset[selected];
    if (A.city.activeLayout != selected) {
        audioPlayerCityStop();
        A.city.activeLayout = selected;
        cityRestartTimers(layout);
    }
    for (int voice = 0; voice < CITY_VOICES; ++voice) {
        if (A.city.voices[voice].life && --A.city.voices[voice].life == 0) cityStopVoice(voice);
    }
    if (!warm) return;
    /* Second program layers wait until every emitter has had its first voice: they take only what is left, never a voice. */
    struct { int first, emitter, entry, bank; float ratio, left, right; } second[CITY_VOICES];
    int seconds = 0;
    for (unsigned i = 0; i < layout[0]; ++i) {
        const uint8_t *record = layout + 1 + i * AUDIO_CITY_RECORD_SIZE;
        AudioCityEmitter emitter;
        audioReadCityEmitter(record, &emitter);
        bool patterned = emitter.mode >= 4;
        if (patterned && A.city.data[4] < 2) continue;
        unsigned lifeOffset = emitter.mode == 5 ? 24u : emitter.mode == 4 ? 76u : 38u;
        unsigned life = record[lifeOffset] | ((unsigned)record[lifeOffset + 1] << 8);
        bool timedKey = emitter.mode >= 3;
        if (timedKey && life < 2) continue;
        float x = eye[0] - emitter.position[0], y = eye[1] - emitter.position[1], z = eye[2] - emitter.position[2];
        float distance = sqrtf(x*x + y*y + z*z);
        bool inRange = distance < emitter.radius;
        unsigned spatial = inRange ? audioCityDistanceGain(distance, near, emitter.radius) : 0;
        unsigned pan = 127;
        if (inRange) {
            float side = -(x * A.city.right[0] + y * A.city.right[1] + z * A.city.right[2]);
            float forward = -(x * A.city.forward[0] + y * A.city.forward[1] + z * A.city.forward[2]);
            pan = audioCityPan(side, forward);
        }
        /* All retail city banks use an HSI loop key (flag 8) for modes 0–2. */
        int current = -1, available = -1;
        for (int voice = 0; voice < CITY_VOICES; ++voice) {
            if (A.city.voices[voice].emitter == (int)emitter.slot) {
                if (!inRange && !timedKey) cityStopVoice(voice);
                else if (!timedKey) {
                    spatial = cityLimitChange(A.city.voices[voice].spatial, spatial, 8);
                    A.city.voices[voice].spatial = spatial;
                    if (distance > 0.0f) {
                        pan = cityLimitChange(A.city.voices[voice].pan, pan, 4);
                        A.city.voices[voice].pan = pan;
                    }
                }
                current = voice;
            } else if (A.city.voices[voice].emitter < 0 && available < 0 &&
                       voice >= A.reception.voices && voice < CITY_VOICES - (int)A.opp.cityTaken)
                available = voice;
        }
        float left, right;
        audioCityPanGains(pan, &left, &right);
        float gain = voiceGain(emitter.gain, g_cat[AUDIO_CAT_AMBIENT], spatial);
        if (emitter.mode != 2 && (current >= 0 && (inRange || timedKey))) {
            for (int voice = 0; voice < CITY_VOICES; ++voice) {
                if (A.city.voices[voice].emitter == (int)emitter.slot)
                    setMix(CH_CITY + voice, gain * left, gain * right);
            }
        }
        if (!inRange) continue;
        unsigned pitch = 0;
        if (emitter.mode == 4) pitch = cityPatternPitch(record, emitter.slot);
        if (emitter.mode == 5) pitch = cityClockPitch(record, emitter.slot, localSeconds);
        bool key = patterned ? pitch != 0 :
            current < 0 && (emitter.mode == 0 || A.city.timing[emitter.slot].tick == 0);
        if (available < 0 && key && A.opp.cityTaken) A.cue.oppCityDenied++;
        if (available >= 0 && key) {
            int *slot = emitter.variant ? &A.city.bank : &A.city.commonBank;
            if (*slot == -1) {
                *slot = audioPlayerLoadBank(banks[emitter.variant]);
                if (*slot < 0) *slot = -2;
            }
            if (*slot >= 0) {
                const Bank *bank = &A.banks[*slot];
                int entry = audioSfxFindProgram(bank->data, bank->size, emitter.program);
                AudioSfxEntry sample;
                if (entry >= 0 && !audioSfxEntry(bank->data, bank->size, (uint32_t)entry, &sample)) {
                    float ratio = (patterned ? pitch : 248u + (cityRandom() & 15u)) / 256.0f;
                    ndspWaveBuf *wave = A.city.voices[available].buffers;
                    if (!timedKey) {
                        /* The gain update clears the new-key flag before the pan update. */
                        pan = cityLimitChange(127, pan, 4);
                        audioCityPanGains(pan, &left, &right);
                    }
                    if (emitter.mode == 2) {
                        A.city.timing[emitter.slot].fade = 0;
                        gain = 0.0f;
                    }
                    if (!startEntry(CH_CITY + available, &wave[0], &wave[1], bank, entry,
                                    ratio, gain * left, gain * right, sample.flags & 1u)) {
                        A.city.voices[available].emitter = emitter.slot;
                        A.city.voices[available].spatial = spatial;
                        A.city.voices[available].pan = pan;
                        if (timedKey) {
                            /* The host updates the counter on key-on and stops at one. */
                            A.city.voices[available].life = life - 2;
                            if (!A.city.voices[available].life) cityStopVoice(available);
                        }
                        current = available;
                        const float layer2 = audioCitySecondLayerRatio(emitter.variant, emitter.program);
                        if (layer2 > 0.0f && seconds < CITY_VOICES) {
                            second[seconds].first = available; second[seconds].emitter = (int)emitter.slot;
                            second[seconds].entry = entry; second[seconds].bank = *slot;
                            second[seconds].ratio = ratio * layer2;
                            second[seconds].left = gain * left; second[seconds].right = gain * right;
                            seconds++;
                        }
                    }
                }
            }
        }
        if (emitter.mode && !patterned) cityAdvanceTimedEmitter(record, &emitter, current, spatial, left, right);
    }
    for (int k = 0; k < seconds; ++k) {
        const int first = second[k].first;
        if (A.city.voices[first].emitter != second[k].emitter) continue;   /* its first voice was stopped again this tick */
        int free = -1;
        for (int voice = A.reception.voices; voice < CITY_VOICES - (int)A.opp.cityTaken && free < 0; ++voice)
            if (A.city.voices[voice].emitter < 0) free = voice;
        if (free < 0) {
            A.city.layer2Missing++;
            continue;
        }
        const Bank *bank = &A.banks[second[k].bank];
        AudioSfxEntry sample;
        if (audioSfxEntry(bank->data, bank->size, (uint32_t)second[k].entry, &sample)) continue;
        if (startEntry(CH_CITY + free, &A.city.voices[free].buffers[0], &A.city.voices[free].buffers[1], bank,
                       second[k].entry, second[k].ratio, second[k].left, second[k].right, sample.flags & 1u)) continue;
        A.city.voices[free].emitter = A.city.voices[first].emitter;
        A.city.voices[free].spatial = A.city.voices[first].spatial;
        A.city.voices[free].pan = A.city.voices[first].pan;
        A.city.voices[free].life = A.city.voices[first].life;
        A.city.layer2Keys++;
    }
}

static void rainStopVoice(int voice)
{
    if (!A.rain.playing[voice]) return;
    chClear(CH_RAIN + voice);
    A.rain.playing[voice] = false;
}

void audioPlayerRainStop(void)
{
    rainStopVoice(0);
    rainStopVoice(1);
    A.rain.state = A.rain.gain = A.rain.drift = 0;
    A.rain.jitter = 0;
    if (A.rain.accentLeft) chClear(CH_RAIN_ACCENT);
    A.rain.accentInterval = A.rain.accentDelay = A.rain.accentLeft = 0;
    A.rain.accentRising = false;
}

static unsigned rainRandom(void)
{
    A.rain.rng = A.rain.rng * 0x41c64e6du + 0x3039u;
    return (A.rain.rng >> 16) & 0x7fffu;
}

static unsigned rainStartVoice(int voice, int slot, int program, float gain)
{
    const Bank *bank = &A.banks[slot];
    int entry = audioSfxFindProgram(bank->data, bank->size, program);
    AudioSfxEntry sample;
    if (entry < 0 || audioSfxEntry(bank->data, bank->size, (uint32_t)entry, &sample) ||
        !(sample.flags & 1u)) return 0;
    A.rain.playing[voice] = !startEntry(CH_RAIN + voice, &A.rain.buffers[voice][0],
                                        &A.rain.buffers[voice][1], bank, entry, 1.0f, gain, gain, 1);
    return A.rain.playing[voice] ? sample.rate : 0;
}

static void rainAccentTick(int slot)
{
    if (A.rain.accentLeft) {
        if (--A.rain.accentLeft) {
            A.rain.accentGain *= A.rain.accentDecay;
            setMix(CH_RAIN_ACCENT, A.rain.accentGain, A.rain.accentGain);
        } else {
            chClear(CH_RAIN_ACCENT);
        }
    }
    if (A.rain.accentDelay) {
        --A.rain.accentDelay;
        return;
    }

    unsigned interval = A.rain.accentInterval;
    if (!interval) interval = 64u + 64u * (rainRandom() % 15u);
    bool rare = rainRandom() % 5u == 0;
    bool program4 = rare == (interval < 304u);
    const Bank *bank = &A.banks[slot];
    int entry = audioSfxFindProgram(bank->data, bank->size, program4 ? 4 : 3);
    AudioSfxEntry sample;
    unsigned volume = 80u + (1024u - interval) * 176u / 960u;
    float gain = voiceGain(volume, g_cat[AUDIO_CAT_AMBIENT], 255u);   /* 256 (interval 64) is taken as 255 */
    float ratio = (224u + (rainRandom() & 63u)) / 256.0f;
    if (entry >= 0 && !audioSfxEntry(bank->data, bank->size, (uint32_t)entry, &sample) &&
        (sample.flags & 1u) &&
        !startEntry(CH_RAIN_ACCENT, &A.rain.accentBuffers[0], &A.rain.accentBuffers[1],
                    bank, entry, ratio, gain, gain, 1)) {
        /* SAMPLES.HSI sets 61/34. The original decrements on key-on's
           update and stops when the count reaches one. */
        A.rain.accentLeft = program4 ? 33u : 60u;
        A.rain.accentGain = gain;
        /* Approximate the AICA decay in the 30 Hz mix update. */
        A.rain.accentDecay = exp2f(-16.0f / (30.0f * (program4 ? 7.4f : 14.8f)));
    }

    if (A.rain.accentRising) {
        if (interval == 1024u) A.rain.accentRising = false;
        else interval += 64u;
    } else if (interval < 128u) {
        interval = 64u;
        A.rain.accentRising = true;
    } else {
        interval -= 64u;
    }
    A.rain.accentInterval = A.rain.accentDelay = interval;
}

void audioPlayerRainTick(int slot, unsigned weather, float squaredDistance)
{
    if (!A.up || A.paused || weather < 2 || slot < 0 || slot >= AUDIO_MAX_BANKS ||
        !A.banks[slot].data || !isfinite(squaredDistance)) {
        audioPlayerRainStop();
        return;
    }

    if (A.rain.bank != slot) audioPlayerRainStop();
    A.rain.bank = slot;
    /* Retail 0x8c026554. Use camera and car coordinates before render offsets. */
    bool near = squaredDistance < 2.0f;
    bool wasNear = A.rain.state == 1 || A.rain.state == 3;
    bool wasFar = A.rain.state == 2 || A.rain.state == 4;
    A.rain.state = near ? (wasFar ? 3 : 1) : (wasNear ? 4 : 2);
    if (A.rain.state == 3 || A.rain.state == 4) {
        rainStopVoice(0);
        if (A.rain.state == 4) rainStopVoice(1);
        rainAccentTick(slot);
        return;
    }

    if (!A.rain.playing[0]) {
        A.rain.rate = rainStartVoice(0, slot, near ? 2 : 1, 0.0f);
    } else {
        const float bed = voiceGain((unsigned)A.rain.gain, g_cat[AUDIO_CAT_AMBIENT], 255u);
        setMix(CH_RAIN, bed, bed);
        if (!(rainRandom() & 31u)) A.rain.jitter = rainRandom() & 15u;
        chRate(CH_RAIN, A.rain.rate * (A.rain.gain + A.rain.jitter + 96u) / 256.0f);
        /* Retail 0x8c024e60 updates the base gain for the following tick. */
        A.rain.drift += rainRandom() % 3u ? 1 : -1;
        if (A.rain.drift > 4) A.rain.drift = 4;
        if (A.rain.drift < -4) A.rain.drift = -4;
        int gain = A.rain.gain + A.rain.drift;
        if (gain < 128) {
            gain = 128;
            A.rain.drift /= 2;
        } else if (gain > 192) {
            gain = 192;
            A.rain.drift /= 3;
        }
        A.rain.gain = gain * (weather == 2 ? 200 : weather == 3 ? 255 : 1) / 255;
    }

    if (near) {
        float d = fminf(squaredDistance, 48.0f) - 1.0f;
        float raw = ((220.0f - d * 120.0f / 47.0f) + (160.0f + d * 90.0f / 47.0f)) * 0.671052635f;
        float gain = voiceGain((uint8_t)(unsigned)raw, g_cat[AUDIO_CAT_AMBIENT], 255u);
        if (!A.rain.playing[1]) rainStartVoice(1, slot, 0, gain);
        else setMix(CH_RAIN + 1, gain, gain);
    }
    rainAccentTick(slot);
}

void audioPlayerTyreTick(float slip, float speed, const int16_t surfaces[4])
{
    if (!A.up || A.paused || A.engineSlot < 0) {
        audioPlayerTyreStop();
        return;
    }
    AudioTyreStep step;
    audioTyreStep(&A.tyre, slip, speed, audioSurfaceMode(surfaces), A.hold, &step);
    if (A.tyre.counter) {
        A.cue.tyreTicks++;
        A.cue.tyreBin[slip > 4.0f ? 3 : slip > 2.0f ? 2 : slip > 1.0f ? 1 : 0]++;
        if (slip > A.cue.tyreSlipMax) A.cue.tyreSlipMax = slip;
    }

    if (step.off && A.tyreOn) {             /* note-off: 0x15 decays while it loops, 0x25 ends at once */
        A.cue.tyreStops++;
        if (step.off == AUDIO_TYRE_LOOP_PROGRAM) {
            A.tyreReleasing = true;
            A.tyreReleaseDb = 0.0f;
        } else {
            chClear(CH_TYRE);
            A.tyreOn = false;
        }
    } else if (A.tyreReleasing && !step.key) {
        A.tyreReleaseDb += audioTyreReleaseDb(A.tyre.pitch);
        if (A.tyreReleaseDb >= AUDIO_RELEASE_END_DB) {
            chClear(CH_TYRE);
            A.tyreOn = A.tyreReleasing = false;
        } else {
            const float gain = A.tyreGain * powf(10.0f, -A.tyreReleaseDb / 20.0f);
            setMix(CH_TYRE, gain, gain);
            A.cue.tyreReleaseTicks++;
        }
    }

    if (step.key) {                         /* a new voice from sample 0 (one channel: it ends a tail still decaying) */
        const Bank *bank = &A.banks[A.engineSlot];
        int entry = audioSfxFindProgram(bank->data, bank->size, step.key);
        AudioSfxEntry sample;
        A.tyreReleasing = false;
        A.tyreGain = 0.0f;
        A.tyreOn = entry >= 0 && !audioSfxEntry(bank->data, bank->size, (uint32_t)entry, &sample) &&
                   !startEntry(CH_TYRE, &A.tyreWb[0], &A.tyreWb[1], bank, entry, (float)step.pitch / 256.0f,
                               0.0f, 0.0f, step.key == AUDIO_TYRE_LOOP_PROGRAM);
        if (!A.tyreOn) {                    /* no sample: no voice, as when the original's key-on fails */
            A.tyre.program = 0;
            A.tyre.life = 0;
            return;
        }
        A.tyreRate = sample.rate;
        A.cue.tyreStarts++;
        if (step.key == AUDIO_TYRE_SHOT_PROGRAM) A.cue.tyreProg25++; else A.cue.tyreProg15++;
        cueRange((float)A.tyreRate * (float)step.pitch / 256.0f, &A.cue.tyreRateMin, &A.cue.tyreRateMax);
    } else if (A.tyreOn && !A.tyreReleasing) {
        if (step.pitch >= 0) {
            chRate(CH_TYRE, (float)A.tyreRate * (float)step.pitch / 256.0f);
            cueRange((float)A.tyreRate * (float)step.pitch / 256.0f, &A.cue.tyreRateMin, &A.cue.tyreRateMax);
        }
        if (step.volume >= 0) {
            A.tyreGain = voiceGain((unsigned)step.volume, g_cat[AUDIO_CAT_PLAYER_CAR], 255u);
            setMix(CH_TYRE, A.tyreGain, A.tyreGain);
            if ((unsigned)step.volume < A.cue.tyreByteMin) A.cue.tyreByteMin = (unsigned)step.volume;
            if ((unsigned)step.volume > A.cue.tyreByteMax) A.cue.tyreByteMax = (unsigned)step.volume;
            if (A.tyreGain > A.cue.tyreGainMax) A.cue.tyreGainMax = A.tyreGain;
        }
    }
    if (step.freed && A.tyreOn) {           /* the 0x25 voice ran out of its HSI life: no note-off */
        A.cue.tyreFreed++;
        chClear(CH_TYRE);
        A.tyreOn = false;
    }
}

static unsigned contactRand15(void)
{
    A.contactRng = A.contactRng * 0x41c64e6du + 0x3039u;
    return (A.contactRng >> 16) & 0x7fffu;
}

void audioPlayerContactTick(unsigned flags, float previousX, float previousZ,
                            float normalX, float normalZ)
{
    if (!A.up || A.paused) return;
    float speed = sqrtf(previousX * previousX + previousZ * previousZ);
    if (!flags || !(speed > 0.01f) || !isfinite(speed) || A.engineSlot < 0) {
        /* Eight clear ticks are allowed before the ninth releases the handle. */
        if (A.scrapeRelease && --A.scrapeRelease == 0) chClear(CH_SCRAPE);
        A.glancing = A.normalImpact = false;
        return;
    }

    int program;
    unsigned pitch;
    float maxGain;
    if (flags == 2u) {
        A.normalImpact = false;
        if (A.glancing) return;
        A.glancing = true;
        A.cue.glanceStarts++;
        program = 0x26;
        pitch = 192u + (contactRand15() & 63u);
        maxGain = 180.0f;
    } else {
        A.glancing = false;
        /* The body solver supplies a fresh normal for wall and car contacts.
         * The wheel-only head-on result cannot guarantee a fresh normal. */
        if ((flags != 1u && flags != 8u) || !isfinite(normalX) || !isfinite(normalZ)) return;
        float dot = (previousX * normalX + previousZ * normalZ) / speed;
        if (fabsf(dot) < 0.5f) {
            if (A.scrapeRelease) {
                A.scrapeRelease = 9;
                return;
            }
            const Bank *bank = &A.banks[A.engineSlot];
            int entry = audioSfxFindProgram(bank->data, bank->size, 0x1f);
            AudioSfxEntry sample;
            /* Old owner packs mislabeled this loop. Rebuild before using it. */
            if (entry < 0 || audioSfxEntry(bank->data, bank->size, (uint32_t)entry, &sample) ||
                !(sample.flags & 1u)) return;
            float gain = voiceGain((unsigned)fminf(255.0f, 110.0f + 35.0f * speed), g_cat[AUDIO_CAT_PLAYER_CAR], 255u);
            float ratio = (246u + contactRand15() % 40u) / 256.0f;
            if (!startEntry(CH_SCRAPE, &A.scrapeWb[0], &A.scrapeWb[1], bank, entry,
                            ratio, gain, gain, 1)) { A.scrapeRelease = 9; A.cue.scrapeStarts++; }
            return;
        }
        if (A.normalImpact) return;
        A.normalImpact = true;
        A.cue.impactStarts++;
        program = (contactRand15() & 3u) ? 0x18 : 0x19;
        pitch = 236u + contactRand15() % 40u;
        maxGain = 140.0f;
    }
    /* USA Rev A 0x8c022c38: interpolate from the 110 cue floor over 2 units/tick. */
    float gain = (unsigned)fminf(255.0f, 110.0f + (maxGain - 110.0f) * (speed / 2.0f)) / 255.0f;
    audioPlayerPlayCue(AUDIO_CAT_PLAYER_CAR, A.engineSlot, program, pitch / 256.0f, gain, 0.0f, 0);
}

void audioPlayerStopVoice(int voice)
{
    if (A.up && voice >= 0 && voice < SFX_VOICES && !ringHeld(voice)) chClear(CH_SFX + voice);
}

/* ---------------------------------------------------------------- engine
 * With a valid audio/engine_layers.msel (and a bank that carries the six engine loops) the player runs the six-layer
 * mixer of audio_engine_layers.c (lane 07-audio-playback, decoded from FUN_8c022adc / 8c026554 / 8c0267bc / 8c026b10 /
 * 8c02793e; per-layer pitch and volume law oracle-tested in lane r2-sfx) on six looping voices that stay queued at zero
 * gain through their silent windows.  Without a usable table the engine is silent: nothing is played in its place
 * (docs/DECISIONS.md) and audioPlayerEngineSilentWhy() says why; tyres, other effects and music are not affected.  Unverified by ear and
 * against the original at run time (host fake NDSP only):
 *   - the driver filter and the exact device loop behaviour are not modelled;
 *   - the sustained mixer is stepped once per simulation step from main.c, as the lane proposes. */
#define ENGINE_SILENT(what) " engine silent: audio/engine_layers.msel " what "; rebuild the audio pack (tools/pack_all.py build)"
/* The table of the bank's own SoundSet (audio/engine_layers_<BANK>.msel) comes first; the single audio/engine_layers.msel
 * of older packs is the table of the pack's selector bank. */
static FILE *openEngineTable(const Bank *bank)
{
    char filename[200];
    const char *own = audioEngineLayersRel(bank->soundSet);
    if (own) {
        path(filename, sizeof filename, own);
        FILE *file = fopen(filename, "rb");
        if (file || errno != ENOENT) return file;
    }
    path(filename, sizeof filename, "audio/engine_layers.msel");
    return fopen(filename, "rb");
}

static int loadEngineProfile(const Bank *bank, AudioEngineProfile *out)
{
    FILE *file = openEngineTable(bank);
    if (!file) return errno == ENOENT ? 0 : -1;
    uint8_t data[AUDIO_ENGINE_LAYER_SIZE + 1];
    size_t size = fread(data, 1, sizeof data, file);
    int rc = ferror(file) ? -1 : audioParseEngineLayers(data, size, bank->soundSet, bank->data, bank->size, out);
    fclose(file);
    return rc;
}

int audioPlayerEngineLayerStatus(void) { return A.up ? A.engineLayerStatus : 0; }

const char *audioPlayerEngineSilentWhy(void)
{
    if (!A.up || !A.engineOn || A.engineLayerStatus > 0) return "";
    switch (A.engineLayerStatus) {
    case 0:  return ENGINE_SILENT("is absent");
    case -1: return ENGINE_SILENT("is unreadable");
    case -2: return ENGINE_SILENT("is invalid");
    default: return ENGINE_SILENT("does not match the car's bank");
    }
}

static int engineChannel(int voice)
{
    return voice < ENGINE_PAIR_VOICES ? CH_ENGINE + voice : CH_SFX + PROFILE_SFX_VOICES + voice - ENGINE_PAIR_VOICES;
}

static void engineParkVoices(void)
{
    const int count = A.engineLayerStatus > 0 ? AUDIO_ENGINE_LAYER_COUNT : 0;
    for (int v = 0; v < count; v++) setMix(engineChannel(v), 0.0f, 0.0f);
    for (int i = 0; i < EXTRA_LOOPS; i++)
        if (A.extra[i].ring >= 0) setMix(CH_SFX + A.extra[i].ring, 0.0f, 0.0f);
}

static void extraRelease(int i)
{
    if (A.extra[i].ring < 0) return;
    chClear(CH_SFX + A.extra[i].ring);
    A.extra[i].ring = -1;
}

static int extraClaim(void)
{
    const u64 now = svcGetSystemTick();
    u64 first = ~0ull;
    int best = -1;
    for (int v = 0; v < PROFILE_SFX_VOICES; v++) {
        if (ringHeld(v)) continue;
        const int ch = CH_SFX + v;
        if (A.chEnd[ch] ? now >= A.chEnd[ch] : A.mixNow[ch][0] == 0.0f && A.mixNow[ch][1] == 0.0f) {
            A.opp.ringTag[v] = 0;   /* a finished opponent layer voice is not ours to keep driving */
            return v;
        }
        const u64 end = A.chEnd[ch] ? A.chEnd[ch] : ~0ull - 1u;
        if (end < first) { first = end; best = v; }
    }
    A.cue.engExtraStolen++;
    if (best >= 0) A.opp.ringTag[best] = 0;
    return best;
}

/* One of the three loops after a mixer step. entry < 0: the bank has no such sample. */
static void extraStep(int i, const Bank *b, int entry, const AudioEngineVoiceOutput *o)
{
    if (!o->on) { extraRelease(i); return; }
    const float gain = voiceGain(o->gain, A.engineByte, 255u);   /* category PLAYER ENGINE */
    const float ratio = (float)o->pitchQ8 / 256.0f;
    if (o->keyed) extraRelease(i);
    if (A.extra[i].ring >= 0) {
        chRate(CH_SFX + A.extra[i].ring, (float)A.extra[i].rate * ratio);
        setMix(CH_SFX + A.extra[i].ring, gain, gain);
        return;
    }
    AudioSfxEntry e;
    if (entry < 0 || audioSfxEntry(b->data, b->size, (uint32_t)entry, &e)) {
        if (o->keyed) A.cue.engExtraMissing++;
        return;
    }
    const int ring = extraClaim();
    if (ring < 0 || startEntry(CH_SFX + ring, &A.extra[i].wb[0], &A.extra[i].wb[1], b, entry, ratio, gain, gain, 1)) return;
    A.extra[i].ring = ring;
    A.extra[i].rate = e.rate;
    A.cue.engExtra[i]++;
}

static void engineExtraStep(const Bank *b, const AudioEngineExtraOutput *x)
{
    extraStep(EXTRA_REVERSE, b, A.engineLayerEntry[2], &x->reverse);
    extraStep(EXTRA_LIMITER, b, audioSfxFindProgram(b->data, b->size, 0x0e), &x->limiter);
    extraStep(EXTRA_TURBO, b, audioSfxFindProgram(b->data, b->size, 0x17), &x->turbo);
    if (x->pop.keyed) {   /* category PLAYER CAR, the sample's own rate */
        if (audioPlayerPlayCue(AUDIO_CAT_PLAYER_CAR, A.engineSlot, 0x22, 1.0f, (float)x->pop.gain / 255.0f, 0.0f, 0) >= 0) A.cue.engPops++;
        else A.cue.engExtraMissing++;
    }
}

void audioPlayerEngineCar(const uint8_t *car, const uint8_t *def)
{
    if (!A.up || !car) return;
    float x, z;
    int32_t control;
    memcpy(&x, car + 0x40, sizeof x);
    memcpy(&z, car + 0x48, sizeof z);
    memcpy(&control, car + 0x418, sizeof control);
    A.engineCar = (AudioEngineCarInput){sqrtf(x * x + z * z), def && def[0xfc] != 0, control == 1};
}

static int packHas(void *user, const char *rel)
{
    char filename[200];
    (void)user;
    path(filename, sizeof filename, rel);
    FILE *file = fopen(filename, "rb");
    if (file) fclose(file);
    return file != NULL;
}

int audioPlayerEngineBankForCar(const char *vehicleRoot, char *bankRel, size_t size, int *soundSet)
{
    return A.up ? audioEngineBankForCar(vehicleRoot, packHas, NULL, bankRel, size, soundSet) : 0;
}

void audioPlayerEngineSeed(uint32_t seed) { A.engineLayerState.popRandom = seed; }

int audioPlayerEngineStart(int slot, float idleRpm, float maxRpm)
{
    if (!A.up || slot < 0 || slot >= AUDIO_MAX_BANKS || !A.banks[slot].data) return -1;
    int n = audioSfxEngineCount(A.banks[slot].data, A.banks[slot].size);
    if (n <= 0) return -2;
    if (A.engineOn) audioPlayerEngineStop();
    (void)idleRpm;   /* the mixer takes its idle behaviour from the table */
    A.engineLayerStatus = loadEngineProfile(&A.banks[slot], &A.engineProfile);
    if (A.engineLayerStatus > 0) {
        for (int v = PROFILE_SFX_VOICES; v < SFX_VOICES; v++) audioPlayerStopVoice(v);   /* their channels now carry layers 2..5 */
        for (int v = 0; v < AUDIO_ENGINE_LAYER_COUNT; v++) {
            A.engineLayerEntry[v] = audioSfxEngineEntry(A.banks[slot].data, A.banks[slot].size, v);
            A.engineLayerLive[v] = false;
        }
        A.engineDipMask = 0;
        audioEngineLayersReset(&A.engineLayerState, maxRpm);
        A.engineLayerState.popRandom = A.contactRng;
    }
    memset(&A.engineCar, 0, sizeof A.engineCar);
    A.engineMaxRpm = maxRpm;
    memset(&A.shift, 0, sizeof A.shift); A.shiftTrim = 0;
    A.engineSlot = slot; A.engineOn = 1;
    return 0;
}

void audioPlayerEngineStop(void)
{
    if (!A.up) return;
    audioPlayerTyreStop();
    audioPlayerContactStop();
    audioPlayerOpponentStop();
    const int count = A.engineLayerStatus > 0 ? AUDIO_ENGINE_LAYER_COUNT : 0;
    for (int v = 0; v < count; v++) chClear(engineChannel(v));
    for (int i = 0; i < EXTRA_LOOPS; i++) extraRelease(i);
    A.engineOn = 0; A.engineSlot = -1;
    A.shiftTrim = 0;
    A.engineLayerStatus = 0;
    A.engineDipMask = 0;
}

/* The original sends the dip for one 30 Hz tick. A rendered frame can run several simulation steps, and a later step
 * would write the normal pitch before the DSP reads the rate; so the dip is held at every rate write of the frame that
 * keyed it, and this ends it. A frame without a step keeps the last write. */
void audioPlayerEngineFrameEnd(void) { A.engineDipMask = 0; }

static void engineLayersStep(const Bank *b, float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8)
{
    AudioEngineLayerOutput out[AUDIO_ENGINE_LAYER_COUNT];
    AudioEngineExtraOutput extra;
    audioEngineStep(&A.engineLayerState, &A.engineProfile, rpm, throttle, gear, distanceSq, pitchTrimQ8,
                    &A.engineCar, out, &extra);
    uint8_t popped = 0;
    for (int v = 0; v < AUDIO_ENGINE_LAYER_COUNT; v++) if (out[v].dipped) popped |= (uint8_t)(1u << v);
    if (popped) A.engineDipMask = popped;   /* this step keyed the pop */
    for (int v = 0; v < AUDIO_ENGINE_LAYER_COUNT; v++) {
        const int ch = engineChannel(v), entry = A.engineLayerEntry[v];
        if (A.engineDipMask & (1u << v)) out[v].pitchQ8 = 0x80;   /* a later step of the same frame: the gain follows, the pitch stays */
        const float gain = voiceGain(out[v].gain, A.engineByte, 255u);   /* category PLAYER ENGINE */
        const float ratio = (float)out[v].pitchQ8 / 256.0f;
        A.cue.engUpdates++;
        cueRange(ratio, &A.cue.engPitchMin, &A.cue.engPitchMax);
        if (gain > A.cue.engGainMax) A.cue.engGainMax = gain;
        if (!A.engineLayerLive[v]) {   /* key-on step: zero gain, unity pitch; loops from the bank's loop point */
            if (!startEntry(ch, &A.engineLayerWb[v][0], &A.engineLayerWb[v][1], b, entry, ratio, gain, gain, 1)) {
                A.engineLayerLive[v] = true;
                A.cue.engStarts++;
            }
        } else {
            AudioSfxEntry e;
            if (audioSfxEntry(b->data, b->size, (uint32_t)entry, &e)) continue;
            chRate(ch, (float)e.rate * ratio);
            setMix(ch, gain, gain);
        }
    }
    A.engineEffect = extra.effectLevel;
    engineExtraStep(b, &extra);
}

static uint32_t wheelRand(void *arg)
{
    (void)arg;
    A.wheelRng = A.wheelRng * 0x41c64e6du + 0x3039u;
    return (A.wheelRng >> 16) & 0x7fffu;
}

void audioPlayerWheelImpactTick(const float compression[4], unsigned rainLevel, int rainBank)
{
    if (!A.up || A.engineSlot < 0) return;
    AudioWheelImpactCue q[2];
    const int n = audioWheelImpactStep(&A.wheelImpact, compression, rainLevel, A.engineCar.speed, A.engineEffect,
                                       wheelRand, 0, q);
    for (int i = 0; i < n; i++) {
        const int bank = q[i].rain ? rainBank : A.engineSlot;
        if (bank < 0) continue;
        if (audioPlayerPlayCue(AUDIO_CAT_PLAYER_CAR, bank, q[i].program, (float)q[i].pitchQ8 / 256.0f,
                               (float)q[i].volume / 255.0f, 0.0f, 0) >= 0) A.wheelCues++;
    }
}

void audioPlayerEngineUpdateState(float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8)
{
    if (!A.up || !A.engineOn) return;
    if (A.hold) {   /* menu up: keep the voices parked at zero volume; the first update after release restores them */
        engineParkVoices();
        return;
    }
    A.shiftTrim = audioShiftTrimStep(&A.shift, gear, NULL);   /* 0x8c026b10 runs before the opponents' voices of the same tick (0x8c022adc, then 0x8c027b10) */
    const Bank *b = &A.banks[A.engineSlot];
    if (A.engineLayerStatus > 0) engineLayersStep(b, rpm, throttle, gear, distanceSq, pitchTrimQ8);
}

/* ---------------------------------------------------------------- opponent engines (D17; qa/evidence/A2-opp-engine.md)
 * Original: mode 0 of the per-frame loop 0x8c027b10 keys two looped voices for every computer driven car (car+0x418 == 0)
 * by the car's list index i: i % 3 == 0 -> COMMON programs 0x19 and 0x1a, 1 -> COMMON 0x1d and 0x1e, 2 -> the loaded car bank's
 * programs 0x08 and 0x0b (0x8c027db4). Both get far 240.0 and near 16.0, category 2 (other cars) and volume byte 0; rpm and throttle
 * drive pitch and volume through sfxOppEngine (0x8c028cf8, differential-tested in lanes/r2-sfx), the driver then applies the
 * 3D law of 0x8c0cacf0 (audioCityDistanceGain) and the pan. The AICA has 64 voices and voices every car; the 3DS NDSP has 24
 * channels and all of them have an owner, so the port voices only the nearest AUDIO_OPP_SLOTS cars and borrows their channels from the
 * top of the city pool while they are heard (port design, decision D17). The layers (skid 0x8c028744, impact 0x8c028a48,
 * horn 0x2000f0f) are below; 0x8c02867c is dead code and dopplerTrim is the player's gear-shift trim (qa/evidence/A2-doppler.md). */
#define OPP_FAR 240.0f
#define OPP_NEAR 16.0f
#define OPP_SWAP_TICKS 10u         /* a car must stay clearly nearer for this many steps before it takes a voice */
#define OPP_SWAP_NUM 4             /* "clearly nearer": distance below 4/5 of the held car's */
#define OPP_SWAP_DEN 5
enum { OPP_FREE, OPP_ON, OPP_FADE };
_Static_assert(AUDIO_OPP_SLOTS >= 1 && 2 * AUDIO_OPP_SLOTS <= CITY_VOICES, "opponent voices come out of the city pool");
_Static_assert(AUDIO_OPP_CARS_MAX <= 32, "the dead mask has one bit per list index");

static int oppChannel(int slot, int voice) { return CH_CITY + CITY_VOICES - 2 * (slot + 1) + voice; }

/* The original's base pitch of list index i (0x8c021b8c): 0x100, then +4, -4, +8, -8 ... */
int audioOppBasePitch(int i)
{
    if (i <= 0) return 0x100;
    return 0x100 + ((i & 1) ? 4 : -4) * ((i + 1) >> 1);
}

/* How many city channels the held slots take: slots fill from the top, so the highest one in use decides. */
static void oppRefit(void)
{
    unsigned top = 0;
    for (unsigned s = 0; s < AUDIO_OPP_SLOTS; s++) if (A.opp.slot[s].state != OPP_FREE) top = s + 1u;
    A.opp.cityTaken = 2u * top;
    const int cap = CITY_VOICES - (int)A.opp.cityTaken;
    while (A.reception.voices > cap) {
        A.reception.voices--;
        chClear(CH_CITY + RECEPTION_CITY_BASE + A.reception.voices);
    }
    for (int v = cap; v < CITY_VOICES; v++) cityStopVoice(v);
}

static void oppLayersStop(int s);
static void oppFree(int s)
{
    oppLayersStop(s);
    for (int v = 0; v < 2; v++) chClear(oppChannel(s, v));
    memset(&A.opp.slot[s], 0, sizeof A.opp.slot[s]);
    for (int l = 0; l < OPP_LAYERS; l++) A.opp.slot[s].lv[l].ring = -1;
    oppRefit();
}

static void oppPark(void)
{
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++)
        if (A.opp.slot[s].state != OPP_FREE) {
            for (int v = 0; v < 2; v++) setMix(oppChannel(s, v), 0.0f, 0.0f);
            for (int l = 0; l < OPP_LAYERS; l++) if (A.opp.slot[s].lv[l].ring >= 0 && A.opp.ringTag[A.opp.slot[s].lv[l].ring] == (int8_t)(s * OPP_LAYERS + l + 1)) setMix(CH_SFX + A.opp.slot[s].lv[l].ring, 0.0f, 0.0f);
        }
}

void audioPlayerOpponentStop(void)
{
    if (!A.up) return;
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++) if (A.opp.slot[s].state != OPP_FREE) oppFree(s);
    A.opp.challenger = 0; A.opp.challengeTicks = 0; A.opp.dead = 0;
}

static const Bank *oppBank(int car)
{
    int slot = car % 3 == 2 ? A.engineSlot : A.city.commonBank;
    if (car % 3 != 2 && slot == -1) {   /* shared with the city ambience: loaded once */
        slot = audioPlayerLoadBank("audio/sfx/COMMONBANK.mss");
        if (slot < 0) A.city.commonBank = -2;
    }
    return slot >= 0 && A.banks[slot].data ? &A.banks[slot] : NULL;
}

/* Key both voices of list index `car` into slot s, silent (volume byte 0). False: the bank or a program is missing. */
static bool oppKey(int s, int car, const AudioOppCar *c, float dist, float side, float ahead)
{
    static const unsigned char prog[3][2] = {{0x19, 0x1a}, {0x1d, 0x1e}, {0x08, 0x0b}};
    const Bank *b = oppBank(car);
    if (!b) return false;
    int entry[2];
    AudioSfxEntry e[2];
    for (int v = 0; v < 2; v++) {
        entry[v] = audioSfxFindProgram(b->data, b->size, prog[car % 3][v]);
        if (entry[v] < 0 || audioSfxEntry(b->data, b->size, (uint32_t)entry[v], &e[v]) || !e[v].frames) return false;
    }
    memset(&A.opp.slot[s], 0, sizeof A.opp.slot[s]);
    A.opp.slot[s].state = OPP_ON;
    A.opp.slot[s].car = car;
    audioOppLayerInit(&A.opp.slot[s].lay);
    for (int l = 0; l < OPP_LAYERS; l++) A.opp.slot[s].lv[l].ring = -1;
    oppRefit();                          /* the channels leave the city before the voices start on them */
    for (int v = 0; v < 2; v++) {
        if (startEntry(oppChannel(s, v), A.opp.slot[s].wb[v], A.opp.slot[s].wb[v] + 1, b, entry[v], 1.0f, 0.0f, 0.0f, 1)) {
            oppFree(s);
            return false;
        }
        A.opp.slot[s].rate[v] = e[v].rate;
        A.opp.slot[s].pitch[v] = 0x100;
        A.opp.slot[s].st.h[v] = (int16_t)v;
    }
    A.opp.slot[s].st.basePitch = (int16_t)audioOppBasePitch(car);
    A.opp.slot[s].rpm = c->rpm; A.opp.slot[s].throttle = c->throttle; A.opp.slot[s].dist = dist;
    A.opp.slot[s].spatial = audioCityDistanceGain(dist, OPP_NEAR, OPP_FAR);
    A.opp.slot[s].pan = cityLimitChange(127, dist > 0.0f ? audioCityPan(side, ahead) : 127u, 4);
    A.cue.oppKeys++;
    return true;
}

/* One step of a voiced car: the original's mixer, then the driver's distance law and pan. */
static void oppStep(int s, float side, float ahead)
{
    SfxEvent ev[SFX_MAX_EVENTS];
    OppSlot *o = &A.opp.slot[s];
    const SfxOppIn in = {o->rpm, o->throttle, 0, o->car, 0, 1, (int8_t)A.shiftTrim, {0, 0}};   /* slot +0xba of the player's row: A2-doppler.md */
    const int n = sfxOppEngine(&o->st, &in, ev);
    for (int i = 0; i < n; i++) {
        const int v = ev[i].a == o->st.h[1] ? 1 : 0;
        if (ev[i].op == SFX_EV_PITCH) o->pitch[v] = ev[i].b;
        else if (ev[i].op == SFX_EV_VOL) o->vol[v] = ev[i].b < 0 ? 0 : ev[i].b > 255 ? 255 : ev[i].b;
    }
    const unsigned target = o->state == OPP_ON ? audioCityDistanceGain(o->dist, OPP_NEAR, OPP_FAR) : 0u;
    o->spatial = cityLimitChange(o->spatial, target, 8);
    if (o->dist > 0.0f) o->pan = cityLimitChange(o->pan, audioCityPan(side, ahead), 4);
    float left, right;
    audioCityPanGains(o->pan, &left, &right);
    for (int v = 0; v < 2; v++) {
        const float gain = voiceGain((unsigned)o->vol[v], g_cat[AUDIO_CAT_OTHER_CARS], o->spatial);
        chRate(oppChannel(s, v), (float)o->rate[v] * sfxPitchRatio(o->pitch[v]));
        setMix(oppChannel(s, v), gain * left, gain * right);
    }
}

/* ---- A2 layers: the skid loop (0x8c028744), the impact one shot (0x8c028a48) and the horn (mode 0 of 0x8c0281f0) of a voiced car.
 * The laws are audio_engine_layers.c (oracle checked); this plays their driver calls on the SFX ring from the loaded car bank (key
 * bank 2, program = key & 0xff) with the driver's distance law: near/far default 16/120, the horn sets near 60 (qa/evidence/A2-opp-engine-layers.md).
 * Only the cars that hold an engine slot get layers (the NDSP has no channel for the other cars). */
#define OPP_LAYER_FAR 120.0f
static uint32_t oppRand(void *arg)
{
    unsigned *x = arg;
    *x = *x * 0x41c64e6du + 0x3039u;
    return (*x >> 16) & 0x7fffu;
}

static bool oppLayerLive(int s, int l)
{
    const int v = A.opp.slot[s].lv[l].ring;
    return v >= 0 && A.opp.ringTag[v] == (int8_t)(s * OPP_LAYERS + l + 1);
}

static void oppLayerStop(int s, int l)
{
    if (oppLayerLive(s, l)) {
        const int v = A.opp.slot[s].lv[l].ring;
        chClear(CH_SFX + v);
        A.opp.ringTag[v] = 0;
    }
    A.opp.slot[s].lv[l].ring = -1;
}

static void oppLayerMix(int s, int l, float dist)
{
    OppSlot *o = &A.opp.slot[s];
    if (!oppLayerLive(s, l)) return;
    const int ch = CH_SFX + o->lv[l].ring;
    const unsigned spatial = audioCityDistanceGain(dist, o->lv[l].near, OPP_LAYER_FAR);
    const float gain = voiceGain((unsigned)o->lv[l].vol, g_cat[AUDIO_CAT_OTHER_CARS], spatial), left = 0, right = 0;
    float lg, rg;
    audioCityPanGains(o->pan, &lg, &rg);
    (void)left; (void)right;
    chRate(ch, (float)o->lv[l].rate * sfxPitchRatio(o->lv[l].pitch));
    setMix(ch, gain * lg, gain * rg);
}

/* Apply one frame of driver calls of layer l. A KEY starts the voice (volume 0, base pitch) on the ring; the calls after it set its level. */
static void oppLayerApply(int s, int l, const AudioOppLayerEvent *ev, int n, float dist)
{
    OppSlot *o = &A.opp.slot[s];
    for (int i = 0; i < n; i++) {
        switch (ev[i].op) {
        case AUDIO_OPP_OP_KEY: {
            oppLayerStop(s, l);
            const int bank = A.engineSlot;
            if (bank < 0 || !A.banks[bank].data) break;
            const Bank *b = &A.banks[bank];
            const int entry = audioSfxFindProgram(b->data, b->size, (int)(ev[i].value & 0xffu));
            AudioSfxEntry e;
            if (entry < 0 || audioSfxEntry(b->data, b->size, (uint32_t)entry, &e)) { A.cue.oppLayerMissing++; break; }
            o->lv[l].vol = 0; o->lv[l].pitch = 0x100; o->lv[l].rate = e.rate; o->lv[l].near = OPP_NEAR;
            const int v = audioPlayerPlayCue(AUDIO_CAT_OTHER_CARS, bank, (int)(ev[i].value & 0xffu), 1.0f, 0.0f, 0.0f, l != OPP_LAYER_IMPACT);
            if (v < 0) break;
            o->lv[l].ring = v;
            A.opp.ringTag[v] = (int8_t)(s * OPP_LAYERS + l + 1);
            A.cue.oppLayerKeys[l]++;
            break;
        }
        case AUDIO_OPP_OP_STOP: oppLayerStop(s, l); break;
        case AUDIO_OPP_OP_VOLUME: o->lv[l].vol = ev[i].value > 255u ? 255 : (int)ev[i].value; break;
        case AUDIO_OPP_OP_PITCH: o->lv[l].pitch = (int)ev[i].value; break;
        case AUDIO_OPP_OP_NEAR: o->lv[l].near = (float)ev[i].value; break;
        default: break;   /* category: this is always "other cars" */
        }
    }
    oppLayerMix(s, l, dist);
}

static void oppLayersStop(int s)
{
    for (int l = 0; l < OPP_LAYERS; l++) oppLayerStop(s, l);
    A.opp.slot[s].lay = (AudioOppLayerState){.skidHandle = -1, .hornHandle = -1};
}

/* One step of a voiced, heard car: the three laws in the original's order (skid, impact, horn). */
static void oppLayersStep(int s, const AudioOppCar *c, float dist)
{
    AudioOppLayerEvent ev[AUDIO_OPP_EVENTS_MAX];
    OppSlot *o = &A.opp.slot[s];
    int n = audioOppSkidStep(&o->lay, c->slip, oppRand, &A.opp.rng, ev);
    oppLayerApply(s, OPP_LAYER_SKID, ev, n, dist);
    n = audioOppImpactStep(&o->lay, c->contactFlags, c->velocity, oppRand, &A.opp.rng, ev);
    oppLayerApply(s, OPP_LAYER_IMPACT, ev, n, dist);
    n = audioOppHornStep(&o->lay, dist, AUDIO_OPP_HORN_DENOMINATOR, oppRand, &A.opp.rng, ev);
    oppLayerApply(s, OPP_LAYER_HORN, ev, n, dist);
    if (o->lay.skidHandle < 0) o->lv[OPP_LAYER_SKID].ring = -1;
    if (o->lay.hornHandle < 0) o->lv[OPP_LAYER_HORN].ring = -1;
    oppLayerMix(s, OPP_LAYER_IMPACT, dist);
}

/* Which channels sound now (a one-shot past its end does not): the port's real channel use, for the AUDIO cues opp line. */
static void oppMeasure(void)
{
    const u64 now = svcGetSystemTick();
    unsigned busy = 0, city = 0, opp = 0;
    for (int ch = 0; ch < CH_COUNT; ch++) {
        if (A.chEnd[ch] != 0 && A.chEnd[ch] <= now) continue;
        if (!(A.mixNow[ch][0] > 0.0f || A.mixNow[ch][1] > 0.0f)) continue;
        busy++;
        A.cue.chMask |= 1u << ch;
        if (ch >= CH_CITY) {
            if (ch >= CH_CITY + CITY_VOICES - (int)A.opp.cityTaken) opp++;
            else city++;
        }
    }
    if (busy > A.cue.chPeak) A.cue.chPeak = busy;
    if (city > A.cue.chCityPeak) A.cue.chCityPeak = city;
    if (opp > A.cue.chOppPeak) A.cue.chOppPeak = opp;
}

void audioPlayerOpponentTick(const AudioOppCar *cars, int count, const float eye[3], const float right[3],
                             const float forward[3])
{
    if (!A.up || A.paused || !cars || !eye || !right || !forward) return;
    if (count > AUDIO_OPP_CARS_MAX) count = AUDIO_OPP_CARS_MAX;
    if (A.hold) {   /* race menu: parked at zero, the voices stay keyed */
        oppPark();
        return;
    }
    float dist[AUDIO_OPP_CARS_MAX], side[AUDIO_OPP_CARS_MAX], ahead[AUDIO_OPP_CARS_MAX];
    bool held[AUDIO_OPP_CARS_MAX] = {false};
    unsigned inRange = 0;
    for (int i = 0; i < count; i++) {
        const float x = cars[i].pos[0] - eye[0], y = cars[i].pos[1] - eye[1], z = cars[i].pos[2] - eye[2];
        dist[i] = sqrtf(x * x + y * y + z * z);
        side[i] = x * right[0] + y * right[1] + z * right[2];
        ahead[i] = x * forward[0] + y * forward[1] + z * forward[2];
        if (dist[i] < OPP_FAR) inRange++;
    }
    A.cue.oppTicks++;
    if (inRange > A.cue.oppInRangeMax) A.cue.oppInRangeMax = inRange;
    /* 1. voiced cars: follow them, fade out the ones that left range or the field */
    unsigned active = 0;
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++) {
        OppSlot *o = &A.opp.slot[s];
        if (o->state == OPP_FREE) continue;
        int c = -1;
        for (int i = 0; i < count; i++) if (cars[i].index == o->car) c = i;
        if (c >= 0) {
            held[c] = true;
            o->rpm = cars[c].rpm; o->throttle = cars[c].throttle; o->dist = dist[c];
            if (o->state == OPP_ON && !(dist[c] < OPP_FAR)) o->state = OPP_FADE;
        } else o->state = OPP_FADE;
    }
    /* 2. free slots take the nearest cars in range that no slot holds, nearest first */
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++) {
        if (A.opp.slot[s].state != OPP_FREE) continue;
        for (;;) {   /* a car whose samples are missing is passed over for good, the slot goes to the next one */
            int best = -1;
            for (int i = 0; i < count; i++)
                if (!held[i] && dist[i] < OPP_FAR && !(A.opp.dead >> cars[i].index & 1u) && cars[i].index > 0 && cars[i].index < 32 &&
                    (best < 0 || dist[i] < dist[best])) best = i;
            if (best < 0) break;
            if (oppKey(s, cars[best].index, &cars[best], dist[best], side[best], ahead[best])) { held[best] = true; break; }
            A.opp.dead |= 1u << cars[best].index;
            A.cue.oppMissing++;
        }
    }
    /* 3. a car that has been clearly nearer than the farthest held car for OPP_SWAP_TICKS steps takes its voice (that voice
     * fades out first, so the swap is not a cut) */
    int challenger = -1, victim = -1;
    for (int i = 0; i < count; i++)
        if (!held[i] && dist[i] < OPP_FAR && !(A.opp.dead >> cars[i].index & 1u) && cars[i].index > 0 && cars[i].index < 32 &&
            (challenger < 0 || dist[i] < dist[challenger])) challenger = i;
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++) {
        const OppSlot *o = &A.opp.slot[s];
        if (o->state == OPP_ON && (victim < 0 || o->dist > A.opp.slot[victim].dist)) victim = s;
        if (o->state != OPP_ON) { victim = -1; challenger = -1; break; }   /* a slot is free or fading: nothing to swap */
    }
    if (challenger >= 0 && victim >= 0 && dist[challenger] * OPP_SWAP_DEN < A.opp.slot[victim].dist * OPP_SWAP_NUM) {
        if (A.opp.challenger == cars[challenger].index + 1) A.opp.challengeTicks++;
        else { A.opp.challenger = cars[challenger].index + 1; A.opp.challengeTicks = 1; }
        if (A.opp.challengeTicks >= OPP_SWAP_TICKS) {
            A.opp.slot[victim].state = OPP_FADE;
            A.opp.challenger = 0; A.opp.challengeTicks = 0;
            A.cue.oppSwaps++;
        }
    } else { A.opp.challenger = 0; A.opp.challengeTicks = 0; }
    /* 4. step every voiced car; a faded one that has reached zero gives its channels back */
    for (int s = 0; s < AUDIO_OPP_SLOTS; s++) {
        OppSlot *o = &A.opp.slot[s];
        if (o->state == OPP_FREE) continue;
        int c = -1;
        for (int i = 0; i < count; i++) if (cars[i].index == o->car) c = i;
        oppStep(s, c >= 0 ? side[c] : 0.0f, c >= 0 ? ahead[c] : 0.0f);
        if (c >= 0 && o->state == OPP_ON) oppLayersStep(s, &cars[c], dist[c]);
        else oppLayersStop(s);
        if (o->state == OPP_FADE && o->spatial == 0) { oppFree(s); continue; }
        active++;
    }
    for (int i = 0; i < count; i++) if (!held[i] && dist[i] < OPP_FAR) A.cue.oppUnvoiced++;
    if (active > A.cue.oppPeakCars) A.cue.oppPeakCars = active;
    oppMeasure();
}

/* Race menus (Pause, Results, Quit confirm): silence the engine and the tyre, contact, rain and city beds, and
 * pause the single music stream when holdMusic is set. The race passes 0: race music keeps running and race_radio.c only
 * sets its volume (E3-14). Release restores them on the next tick; nothing is torn down, so Resume continues. */
void audioPlayerRaceHold(int hold, int holdMusic)
{
    if (!A.up) return;
    const bool on = hold != 0;
    if (A.hold == on) return;
    A.hold = on;
    if (on) {
        engineParkVoices();
        oppPark();
        audioPlayerTyreStop();
        audioPlayerContactStop();
        audioPlayerRainStop();
        audioPlayerCityStop();
        audioPlayerReceptionStop();
    }
    if (holdMusic) audioPlayerMusicVoicePause(0, on);
}

int audioPlayerDrainSfx(unsigned maxMs)
{
    if (!A.up || !hw() || A.paused || !(A.masterApplied > 0.0f)) return 0;
    const u64 start = svcGetSystemTick();
    for (;;) {
        int busy = 0;
        for (int v = 0; v < SFX_VOICES && !busy; v++)
            for (int k = 0; k < 2; k++)
                if (A.sfxWb[v][k].status == NDSP_WBUF_QUEUED || A.sfxWb[v][k].status == NDSP_WBUF_PLAYING) busy = 1;
        if (!busy) return 0;
        if (elapsedMs(start) >= maxMs) return 1;
        svcSleepThread(5000000);
    }
}

/* keepNdsp: leave ndspInit in place for the next audioPlayerInit (audioPlayerRelease). */
static bool shutdownPlayer(bool keepNdsp)
{
    bool readersStopped = true;
    abandonBankLoad();
    if (A.up) applyMaster(0.0f);
    for (int voice = 0; voice < MUSIC_VOICES; voice++) {
        if (A.up) {
            chClear(musicChannel(voice));
            A.music[voice].on = 0;
        }
        for (int slot = 0; slot < READER_SLOTS; slot++)
            if (!joinMusicReader(&musicReaders[voice][slot], MUSIC_JOIN_NS)) {
                if (A.up) setStatus("music: reader stop timed out");
                readersStopped = false;
            }
    }
    if (!keepNdsp) cfgSnap.valid = 0;   /* the final close: a later audioPlayerInit reads audio.cfg again */
    if (!A.up) {
        if (!keepNdsp && ndspKept) { ndspExit(); ndspKept = 0; }
        return readersStopped;
    }
    audioPlayerRainStop();
    audioPlayerCityStop();
    audioPlayerReceptionStop();
    free(A.city.data);
    A.city.data = NULL;
    audioPlayerEngineStop();
    for (int ch = 0; ch < CH_COUNT; ch++) chClear(ch);
    if (A.ndspUp) {
        if (keepNdsp) ndspKept = 1;
        else ndspExit();
    }
    for (int i = 0; i < AUDIO_MAX_BANKS; i++) if (A.banks[i].data) { linearFree(A.banks[i].data); A.banks[i].data = NULL; }
    for (int voice = 0; voice < MUSIC_VOICES; voice++) {
        if (A.music[voice].mem) linearFree(A.music[voice].mem);
        A.music[voice].mem = NULL;
        A.music[voice].memBytes = 0;
        A.music[voice].depth = 0;
    }
    A.ndspUp = 0;
    A.up = 0;
    return readersStopped;
}

bool audioPlayerExit(void) { return shutdownPlayer(false); }
bool audioPlayerRelease(void) { return shutdownPlayer(true); }
#else
/* Host build: no playback.  Keeps the translation unit non-empty for -Wpedantic. */
typedef int audio_player_host_stub;
#endif
