/* SFX engine law (lane r2-sfx): C port of the Dreamcast MSR.BIN engine sound code, decoded from SH-4 disassembly.
 *   sfxLayerStep   = FUN_8c02793e  (one engine layer voice: fade window, volume, pitch)
 *   sfxOppEngine   = FUN_8c028cf8  (opponent / 2-4 voice engine mixer, tables at 0x8c10a2c4..0x8c10a310)
 * Pure functions: the driver (AICA) calls are returned as events so a host test can compare them with the original.
 * No retail data is embedded; layer tables come from the caller (see engine_layers.h, local-only). */
#ifndef SFX_ENGINE_H
#define SFX_ENGINE_H
#include <stdint.h>

/* 0x20-byte layer record written by FUN_8c0207d0 (see lanes/5.4). */
typedef struct { float ref, inLo, inHi, outLo, outHi, vol; uint32_t pitchQ8; uint32_t key; } SfxLayer;

enum { SFX_EV_KEYON = 1, SFX_EV_VOL, SFX_EV_PITCH, SFX_EV_SETUP0, SFX_EV_SETUP1, SFX_EV_SETUP2, SFX_EV_FX1, SFX_EV_FX2 };
typedef struct { int op; int32_t a, b; } SfxEvent;     /* op, handle (or key), value */
#define SFX_MAX_EVENTS 16

/* Voice record, 12 bytes in the original (handle @+4, pitch @+8, vol @+10, started @+11). */
typedef struct { const SfxLayer *layer; int16_t handle; int16_t pitch; uint8_t vol; uint8_t started; } SfxLayerVoice;
/* Per-player slot bytes the layer step reads (slot = 0x8c1acb14 + player*200). */
typedef struct { uint8_t muteFlag60; uint8_t fxFlagB8; int8_t dopplerTrim; int16_t soundPitch; } SfxSlot;

/* One call of FUN_8c02793e: rpm is the engine-sound rpm, p5/p6 the two 0..255 volume factors.
 * keyOnHandle is the handle the driver returned if the voice has to be started (-1 = none).
 * Returns the number of events written to ev. */
int sfxLayerStep(SfxLayerVoice *v, float rpm, uint8_t p5, uint8_t p6, const SfxSlot *s, int16_t keyOnHandle, SfxEvent *ev);

/* FUN_8c028cf8 state: the 0x38-byte voice record fields it uses. */
typedef struct {
    int16_t h[4];            /* +0, +0x1e, +0x20, +0x22 voice handles */
    int16_t basePitch;       /* +8 */
    int16_t prevPitch[2];    /* +0x30, +0x32 */
    uint8_t prevOut[2], prevLoad; /* +0x34, +0x35, +0x36 */
} SfxOppState;
typedef struct { float rpm, throttle; /* car+0x304, car+0x324 */
                 int type;           /* the mode: 0 = the computer driven car's path (tables 3000/9000, 0..7000), nonzero = the other (4000..7000) */
                 int index;          /* car index */
                 int soloIndexPlus1; /* global 0x8c10a2c4 (0 = off) */
                 int playerCount;    /* 0x8c1860fc */
                 int8_t dopplerTrim; uint8_t atten[2]; /* slot +0xba, +0x4e, +0x4f */ } SfxOppIn;
int sfxOppEngine(SfxOppState *st, const SfxOppIn *in, SfxEvent *ev);

/* ---- SoundPitch / pitch units (decoded from the driver tables at 0x8c11784c / 0x8c1179cc, 384 entries, all match) ----
 * The game's pitch value p is a linear frequency ratio x256 (0x100 = unity, key-on default).  The host driver clamps it to
 * 0x80..0x1ff and converts it to a MIDI-style 14-bit pitch bend (MSB table 0x8c11784c, LSB table 0x8c1179cc):
 *   bend14 = min(16383, round(log2(p/128) * 8192)),  8192 = no bend.
 * CARS.INI SoundPitch is a signed byte stored in the car record and added unscaled to p of every layer voice. */
#define SFX_PITCH_UNITY 0x100
#define SFX_PITCH_MIN 0x80
#define SFX_PITCH_MAX 0x1ff
int sfxPitchClamp(int p);
int sfxPitchBend14(int p);          /* 0..16383 */
float sfxPitchRatio(int p);         /* clamped p / 256 */
#endif
