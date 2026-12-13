#ifndef MSR_AUDIO_CODEC_H
#define MSR_AUDIO_CODEC_H
/* Portable audio core for the 3DS port (track: audioplayer).  No libctru, no I/O, no playback: this file is
 * built on the host by tools/check_audioplayer.py and on the console by the normal Makefile.
 *
 * Decoders reproduce tools/audio_extract.py (qa/AUDIO.md): CRI ADX (encoding 3, 4-bit, 18-byte frames) and the
 * Yamaha AICA 4-bit ADPCM / PCM8 used by the SMPB banks.  Pack formats (.msa music, .mss sample bank,
 * audio.cfg) are written by tools/prepare_audio_pack.py and documented in qa/AUDIOPLAYER.md. */
#include <stddef.h>
#include <stdint.h>
#include "audio_engine_layers.h"

#define AUDIO_CODEC_PCM16 0
#define AUDIO_CODEC_ADX   1
#define AUDIO_LOOP_NONE   0xffffffffu
#define AUDIO_HEADER_SIZE 64u
#define AUDIO_SFX_ENTRY_SIZE 32u
#define AUDIO_ENGINE_MAX  8

/* Manatee boot config, copied into each voice before its radius is applied. */
#define AUDIO_CITY_NEAR_DISTANCE 16.0f
#define AUDIO_CITY_HEADER_SIZE 1100u
#define AUDIO_CITY_RECORD_SIZE 78u
#define AUDIO_CITY_MAX_LAYOUTS 12u
#define AUDIO_CITY_MAX_EMITTERS 32u
#define AUDIO_CITY_MAX_SIZE (AUDIO_CITY_HEADER_SIZE + AUDIO_CITY_MAX_LAYOUTS * (1u + AUDIO_CITY_MAX_EMITTERS * AUDIO_CITY_RECORD_SIZE))

typedef struct {
    unsigned layoutCount;
    unsigned emitterCount;
    unsigned cityBank;
    uint16_t layoutOffset[AUDIO_CITY_MAX_LAYOUTS];
} AudioCityTable;

/* Validates a circuit-local MSAE table. Returns 0 on success. */
int audioParseCityTable(const uint8_t *data, size_t size, const char *circuit, AudioCityTable *table);

typedef struct {
    float position[3], radius;
    unsigned slot, mode, variant, program, gain;
} AudioCityEmitter;

void audioReadCityEmitter(const uint8_t record[AUDIO_CITY_RECORD_SIZE], AudioCityEmitter *emitter);
unsigned audioCityDistanceGain(float distance, float near, float radius);
unsigned audioCityPan(float right, float forward);
void audioCityPanGains(unsigned pan, float *left, float *right);

/* ---- music (.msa) */
typedef struct {
    uint16_t version, codec;
    uint32_t rate;
    uint16_t channels, highpass;
    uint32_t frames, dataOffset, dataSize, loopStart;
} AudioMusicHeader;
/* Parses the 64-byte header; returns 0 or a negative error.  Does not check the payload length (see open). */
int audioParseMusicHeader(const uint8_t *b, size_t n, AudioMusicHeader *h);

/* ---- decoders */
/* ADX prediction coefficients from the header high-pass cutoff and rate (double maths, truncated like Python int()). */
void audioAdxCoefs(uint32_t highpass, uint32_t rate, int32_t *c1, int32_t *c2);
/* One 18-byte ADX frame -> 32 samples written to out[0], out[stride], ...; hist = {s1, s2} is updated. */
void audioAdxFrame(const uint8_t *fr, int32_t c1, int32_t c2, int32_t *hist, int16_t *out, int stride);
/* AICA ADPCM, low nibble first, reads (n+1)/2 bytes from src; returns n. */
uint32_t audioAicaAdpcm(const uint8_t *src, uint32_t n, int16_t *out);
/* Signed PCM8 -> PCM16 (sample << 8). */
void audioPcm8(const uint8_t *src, uint32_t n, int16_t *out);

/* ---- streaming music reader */
typedef size_t (*AudioReadFn)(void *ctx, void *dst, size_t n);
typedef int (*AudioSeekFn)(void *ctx, uint32_t offset);   /* absolute offset in the .msa file; 0 = ok */
typedef struct {
    AudioMusicHeader h;
    AudioReadFn read;
    AudioSeekFn seek;
    void *ctx;
    int loop, error;
    uint32_t pos;                 /* frame position in the track */
    int32_t c1, c2;
    int32_t hist[2][2];
    int16_t block[64];            /* one decoded ADX frame group, interleaved */
    uint32_t blockFill, blockPos;
    int haveAdxLoopHistory;
    int32_t adxLoopHistory[2][2]; /* predictor state before the block containing loopStart */
    const uint8_t *mem;           /* memory source (audioStreamOpenMemory) */
    size_t memSize, memPos;
} AudioStream;
uint32_t audioStreamSize(void);
/* loop != 0: at the end restart at h->loopStart (0 when AUDIO_LOOP_NONE).  Returns 0 or negative. */
int audioStreamOpen(AudioStream *s, const AudioMusicHeader *h, AudioReadFn rd, AudioSeekFn sk, void *ctx, int loop);
int audioStreamOpenMemory(AudioStream *s, const uint8_t *buf, size_t n, int loop);
/* Writes up to `frames` interleaved PCM16 frames; returns frames written (fewer only at the end or on error). */
uint32_t audioStreamRead(AudioStream *s, int16_t *out, uint32_t frames);

/* ---- resampler and pitch */
/* 16.16 phase step for an output/input ratio = srcRate/dstRate (round half up, minimum 1). */
uint32_t audioResampleStep(double ratio);
/* Linear interpolation; *pos is the 16.16 read phase (frames < 65536 per call).  Returns frames written. */
uint32_t audioResampleLinear(const int16_t *src, uint32_t frames, int channels, uint32_t step, uint32_t *pos,
                             int16_t *dst, uint32_t dstMax);
/* Equal-tempered ratio 2^((note-root)/12 + cents/1200). */
double audioKeyRatio(int note, int root, int cents);
/* AICA slot rate from OCT (4-bit signed) and FNS (10 bits): 44100 * 2^oct * (1024+fns)/1024 (AICA hardware law). */
double audioAicaRate(int oct4, uint32_t fns);

/* ---- settings (audio.cfg).  Default is MUTED: sound needs enabled=1 and master_volume>0. */
typedef struct { int enabled, masterPercent, musicPercent, sfxPercent; } AudioSettings;
void audioSettingsDefault(AudioSettings *s);
void audioSettingsParse(AudioSettings *s, const char *text, size_t n);
float audioSettingsMaster(const AudioSettings *s);           /* 0..1, 0 unless enabled */
float audioSettingsChannel(const AudioSettings *s, int which); /* master * (0 music | 1 sfx) percent */

/* ---- sample bank (.mss) */
typedef struct {
    uint16_t prog; uint8_t layer, flags;     /* flags bit0 looped layer, bit1 format uncertain (PCM8 guess / fmt 0) */
    uint32_t rate, offset, frames, loopStart; /* rate: playback Hz at the game's note 60 (audioRootRate), not the file's
                                                 field; offset in bytes from the data block, PCM16 mono */
    uint8_t root, srcFormat;
} AudioSfxEntry;
int audioParseSfxBank(const uint8_t *b, size_t n, uint32_t *count, uint32_t *dataOffset, uint32_t *dataSize);
/* The game keys every sample as MIDI note 60, so a sample with base note `root` plays at rate * 2^((60 - root) / 12)
 * (E1-2).  Applied once, by audioSfxEntry.  root 0 or above 127 (not a note): the rate is left alone. */
uint32_t audioRootRate(uint32_t rate, unsigned root);
int audioSfxEntry(const uint8_t *b, size_t n, uint32_t i, AudioSfxEntry *e);
int audioSfxEngineCount(const uint8_t *b, size_t n);
int audioSfxEngineEntry(const uint8_t *b, size_t n, int k);   /* entry index or -1 */
int audioSfxFindProgram(const uint8_t *b, size_t n, int prog); /* first entry with prog, or -1 */

/* Engine layer table (audio/engine_layers.msel, tools/engine_layers_pack.py): MSEL v1 = 8-byte header, four Group A rows,
 * then two Group B rows, 32 bytes each = {ref, inLo, inHi, outLo, outHi, gain (6 x f32), pitchQ8, key}, retail programs
 * 0, 2, 3, 5 (A) and 8, 11 (B).  The bank must list exactly those six engine entries.  audioParseEngineLayers returns
 * 1 (valid), -2 (bad table) or -3 (bank does not match the table). */
#define AUDIO_ENGINE_LAYER_SIZE (8u + 32u * AUDIO_ENGINE_LAYER_COUNT)
int audioEngineSoundSet(const char *bankPath);   /* retail SoundSet (0..6) of "audio/sfx/<CAR>.mss", or -1 */

/* The car's own SoundSet (qa/evidence/A2-soundset.md).  The original stores it per car definition, byte +0xfd, from the
 * CARS.INI key SoundSet (loader 0x8c016bac, name -> index through the table at 0x8c0f09f0 with FUN_8c02958c) and loads the
 * bank and layer table of the PLAYER's car (0x8c01fc4a, from the definition of driver 0).  The port has no such byte in
 * selected_carparams.bin (its +0xfd is 0 and must stay so: the packet and every digest of it are unchanged); it takes the
 * set from the car's number instead.  The vehicle folders vehicles/retail-NN-... are numbered by CARS.INI order, 1 to 56.
 *   audioEngineSoundSetOfCar(NN)            SoundSet 0..6 of car NN, or -1
 *   audioEngineSoundSetOfVehicleRoot(root)  the same from a vehicle folder path (".../vehicles/retail-NN-.../uk/"), or -1
 *   audioEngineBankRel(set), ...LayersRel   "audio/sfx/<BANK>.mss", "audio/engine_layers_<BANK>.msel" (NULL for a bad set)
 * audioEngineBankForCar picks the bank for a race: the car's own when the pack holds both its bank and its table, else the
 * pack's selector bank is kept (returns 0).  Returns 1 when the car's own bank was written to out. *setOut (optional) gets
 * the car's SoundSet, or -1 when the folder names no car. */
#define AUDIO_ENGINE_SETS 7
#define AUDIO_ENGINE_CARS 56
typedef int (*AudioFileExists)(void *user, const char *rel);
int audioEngineSoundSetOfCar(int car);
int audioEngineSoundSetOfVehicleRoot(const char *vehicleRoot);
const char *audioEngineBankRel(int soundSet);
const char *audioEngineLayersRel(int soundSet);
int audioEngineBankForCar(const char *vehicleRoot, AudioFileExists exists, void *user, char *out, size_t size, int *setOut);
int audioParseEngineLayers(const uint8_t *data, size_t size, int soundSet,
                           const uint8_t *bank, size_t bankSize, AudioEngineProfile *out);

/* ---- output policy (track: audio wiring, qa/integration/AUDIO-WIRE.md).  Two independent locks keep test builds silent:
 * compiledMute (the 3DS player sets it unless built with -DAUDIO_ALLOW_SOUND and without -DAUDIO_FORCE_MUTE) and testRun
 * (any automated QA run).  Either one, or a muted audio.cfg, pins the master to 0.  The sink is NULL (no NDSP at all: buffers
 * are decoded, hashed and retired on a software clock) unless audio.cfg says ndsp_output=1. */
#define AUDIO_SINK_NULL 0
#define AUDIO_SINK_NDSP 1
/* Console (HW) build master volume percent when audio.cfg is absent or gives 0: conservative, headroom for soft clipping. */
#define AUDIO_HW_DEFAULT_MASTER 80
#define AUDIO_MUTE_CONFIG   1u   /* audio.cfg enabled=0 or master_volume=0 (the default) */
#define AUDIO_MUTE_COMPILED 2u   /* build without AUDIO_ALLOW_SOUND, or with AUDIO_FORCE_MUTE */
#define AUDIO_MUTE_TEST     4u   /* automated test run (render/drive/event test, diag test hooks) */
typedef struct { int sink; float master; unsigned muteReasons; } AudioOutputPlan;
/* Integer value of `key` in audio.cfg text (same line rules as audioSettingsParse, last one wins), or dflt. */
int audioConfigInt(const char *text, size_t n, const char *key, int dflt);
void audioOutputPlan(const AudioSettings *s, int ndspRequested, int compiledMute, int testRun, AudioOutputPlan *p);
/* HOTFIX-3.1: settings + sink request for a build.  cfg = audio.cfg bytes (NULL/0 = no file).
 * Default/test builds (hwBuild=0): audio.cfg as before (missing = enabled 0, master 0, NULL sink).
 * Hardware build (hwBuild=1): audio.cfg may set levels only; it can no longer mute the build or drop the NDSP
 * sink (enabled=0 / master_volume<=0 / ndsp_output=0 are overridden), so the player's sound toggle is the gate. */
void audioSettingsForBuild(AudioSettings *s, int *ndspRequested, const char *cfg, size_t n, int hwBuild);
/* Master actually applied: 0 while any plan lock or the runtime (player toggle) mute is held, or for NaN/<=0; max 1. */
float audioGateMaster(unsigned muteReasons, int userMute, float v);

/* ---- buffer tap: every PCM16 buffer handed to the sink is hashed (FNV-1a 64 over the little-endian sample bytes, in
 * submission order per channel), counted and peak-measured, so the audio path is verifiable from the log with no sound. */
#define AUDIO_TAP_CHANNELS 24
#define AUDIO_FNV_OFFSET 0xcbf29ce484222325ull
#define AUDIO_FNV_PRIME  0x100000001b3ull
typedef struct { uint64_t hash, samples; uint32_t buffers; int32_t peak; } AudioTapChannel;
typedef struct { AudioTapChannel ch[AUDIO_TAP_CHANNELS]; } AudioTap;
void audioTapReset(AudioTap *t);
/* samples = total int16 values (frames * channels). ch outside 0..AUDIO_TAP_CHANNELS-1 is ignored. */
void audioTapFeed(AudioTap *t, int ch, const int16_t *pcm, uint32_t samples);
/* FNV-1a fold of every channel's (buffers, samples, hash): one number for a whole run. */
uint64_t audioTapDigest(const AudioTap *t);

/* Console runs skip the per-sample tap hash (two 64-bit multiplies per sample on the ARM11): the tap is wanted in every
 * non-console build, in any automated test run, and when audio.cfg asks for it (audio_tap=1, a QA run on the console). */
int audioTapWanted(int hwBuild, int testRun, int cfgTap);

/* ---- music reader thread (3DS).  A reader at the lowest priority starves behind a busy game frame, so it runs at the main
 * thread's priority (the AC3DS and Halo3DS pattern); on a New 3DS it is bound to core 2, on an Old 3DS it uses the default
 * core.  The stack holds the stdio and decoder frames: not below 32 KB. */
#define AUDIO_READER_STACK 32768u
#define AUDIO_READER_DEFAULT_CORE (-2)
#define AUDIO_READER_NEW_CORE 2
typedef struct { int priority, core; unsigned stack; } AudioReaderPlan;
/* mainPriority: svcGetThreadPriority of the calling thread (outside 0x18..0x3f it is replaced by 0x30). */
void audioReaderPlan(int mainPriority, int newModel, AudioReaderPlan *p);

/* A failed DSP_FlushDataCache on a music buffer is retried on the next update before the stream is given up. */
#define AUDIO_FLUSH_RETRY_FRAMES 8
/* consecutiveFailures counts failures including the one just seen; returns 1 = retry next update, 0 = stop the stream. */
int audioFlushShouldRetry(int consecutiveFailures);

/* ---- engine linkage to vehicle_sim.  Converts the car record values to the engine mixer's inputs:
 * rpm car+0x304, throttle car+0x324 (pedal A 0..1), maxRevs car+0x220 (CARS.INI MaxRevs), soundPitch CARS.INI SoundPitch
 * (signed byte, definition +0xfe; decoded by r2-sfx: an offset in 1/256 ratio units added to every layer's pitch, clamped
 * to -128..255).  Non-finite inputs give idle. */
typedef struct { float rpm, throttle, idleRpm, maxRpm; int pitchTrimQ8; } AudioEngineInput;   /* pitchTrimQ8 = soundPitch, clamped */
void audioEngineInputFromCar(float rpm, float throttle, float maxRevs, int soundPitch, AudioEngineInput *o);
/* ---- the original level law (qa/evidence/E1-tyre-skid.md E1-6..E1-10, A2-engine-law.md).
 * Every sample voice gets one volume byte: B = M * G * v / 255^2 (0x8c088520; the listener byte is 255), M the MASTER SFX
 * slider and G the slider of the voice's category as bytes, v the byte the cue asks for; a positional voice then takes
 * B * D / 255. The driver sends CC7 = B >> 1 and looks up the AICA attenuation: amplitude ~ ((2 * CC7 + 1) / 255)^2.9
 * (within 0.93 dB of the driver table for B 24..255). Music does not go through this (music_fade.h). */
#define AUDIO_LEVEL_EXPONENT 2.9
#define AUDIO_SETTING_MAX 10u
/* Port setting 0..10 (larger: the retail default, 10) -> retail slider 0..100 -> byte 0..255 (0x8c06989a). */
unsigned audioSliderByte(unsigned setting);
unsigned audioLevelByte(unsigned v, unsigned master, unsigned category);   /* all bytes; values above 255 are 255 */
float audioLevelGain(unsigned byte);                                       /* 256-entry table; 0 -> 0 */

/* ---- mix headroom.  A PORT DESIGN CHOICE, not original behaviour (the original keeps no guaranteed headroom).
 * One factor k scales every channel mix, music included, so the balance does not change:
 *   k = K0 * min(1, CEILING / (K0 * S)),  S = sum of the audible channel gains on the louder side (sample peak 1.0).
 * k falls at once and rises at most AUDIO_MIX_RISE_DB per 30 Hz tick. */
#define AUDIO_MIX_K0 0.5f
#define AUDIO_MIX_CEILING 0.98f
#define AUDIO_MIX_RISE_DB 0.5f
float audioHeadroomStep(float k, float sum, float ticks);   /* ticks = 30 Hz ticks since the last call (0: only fall) */

/* ---- tyre skid cue: MSR.BIN 0x8c02320c, one call per 30 Hz race tick (E1; vectors in qa/evidence/receipts-T2).
 * The cue is on while min(slip, 4) > 0.5, the horizontal speed > 0.1 units per tick and the race is not paused.  It keys
 * program 0x15 (looped), or 0x25 on the first tick of a skid on surface mode 1, at volume 0 and pitch 246 + rand % 40.
 * The RNG has the original's recurrence (0x8c02fc08) but is a stream of its own: the original shares one generator. */
#define AUDIO_TYRE_LOOP_PROGRAM 0x15
#define AUDIO_TYRE_SHOT_PROGRAM 0x25
#define AUDIO_TYRE_SHOT_LIFE 36u   /* SAMPLES.HSI: the sound system frees the 0x25 voice when this count falls to 1 */
typedef struct {
    uint32_t rng, counter;
    unsigned jitter;      /* kept across skids */
    unsigned basePitch;   /* of the live voice */
    unsigned pitch;       /* last pitch written (ratio pitch / 256) */
    int program;          /* live voice: 0 none, 0x15 or 0x25 */
    unsigned life;        /* 0x25 only */
} AudioTyre;
typedef struct {
    int key;       /* program to key this tick, or 0 */
    int off;       /* program that gets a note-off this tick, or 0 */
    int freed;     /* the 0x25 voice reached the end of its life */
    int volume;    /* volume byte to write, or -1 */
    int pitch;     /* pitch to write, or -1 */
} AudioTyreStep;
unsigned audioRand15(uint32_t *state);                         /* 0x8c02fc08 */
int audioSurfaceMode(const int16_t surfaces[4]);               /* 0x8c024178: 0, 1 or 2 */
void audioTyreReset(AudioTyre *t);                             /* drops the voice and counter; keeps rng and jitter */
void audioTyreStep(AudioTyre *t, float slip, float speed, int surfaceMode, int paused, AudioTyreStep *out);
/* Note-off of 0x15 (release rate 15, the loop keeps playing): attenuation added per 30 Hz tick, up to 96 dB where the
 * voice ends.  EMULATOR-MODEL evidence (Flycast v2.7 sgc_if.cpp: effective rate 30, or 31 when the pitch is below unity;
 * 920 / 790 ms for 96 dB), not measured on hardware.  0x25 (rate 31 -> 62) ends within 4 ms. */
#define AUDIO_RELEASE_END_DB 96.0f
float audioTyreReleaseDb(unsigned pitch);
/* The weather bank of a race's rain level, or NULL when it has no weather sound. Retail plays slot 3 cues only from rain 2
 * up, and slot 3 always holds Rain: Snow is never loaded (qa/evidence/E2-snow.md). Fog never selects a bank. */
const char *audioWeatherBank(unsigned rain);
#endif
