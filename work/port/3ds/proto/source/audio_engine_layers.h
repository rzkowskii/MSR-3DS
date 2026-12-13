#ifndef MSR_AUDIO_ENGINE_LAYERS_H
#define MSR_AUDIO_ENGINE_LAYERS_H

#include <stdbool.h>
#include <stdint.h>

#define AUDIO_ENGINE_LAYER_COUNT 6

typedef struct {
    float referenceRpm, inLo, inHi, outLo, outHi, gain;
    int pitchQ8;
} AudioEngineLayer;

/* Program order is 0, 2, 3, 5, 8, 11. The last two share a second load and attenuation. */
typedef struct {
    AudioEngineLayer layers[AUDIO_ENGINE_LAYER_COUNT];
} AudioEngineProfile;

typedef struct {
    float rpm, rpmScale, rpmLimit;
    uint32_t gearAge, overLimitTicks;
    uint8_t previousGear, shiftTicks;
    int8_t shiftDirection;
    uint8_t load[2], attenuation[2];
    uint16_t pitchQ8[AUDIO_ENGINE_LAYER_COUNT];
    bool started;
    /* the voices outside the six layers (A2-8..A2-12) */
    uint8_t effectLevel;               /* slot+0x52: their volume byte, from the listener distance */
    uint32_t popCountdown, popRandom;  /* slot+0x5c; the C library rand() state it draws from */
    bool reverseOn, limiterOn, turboOn;
    uint8_t reverseGain, limiterGain, turboGain, turboLevel;
    uint16_t reversePitchQ8, turboPitchQ8;
    int16_t turboRaw;                  /* slot+0x64: the pitch last asked for, before the driver clamp */
    float previousSpeed;               /* slot+0x94 */
} AudioEngineLayerState;

/* What the extra voices read besides the layer inputs: horizontal car speed in units per tick (slot+0xac), the car's
 * CARS.INI Turbo byte (definition +0xfc) and whether a human drives it (car+0x418 == 1). */
typedef struct {
    float speed;
    bool turbo, human;
} AudioEngineCarInput;

/* One extra voice after a tick: on = sounding, keyed = started by this tick. gain is the volume byte, pitchQ8 the
 * driver pitch (0x100 = the sample's root rate). */
typedef struct {
    bool on, keyed;
    uint8_t gain;
    uint16_t pitchQ8;
} AudioEngineVoiceOutput;

/* pop: program 0x22, one-shot, category PLAYER CAR (on = keyed); reverse: layer 2's program (3), loop; limiter: program
 * 0x0e, loop, volume fixed at key-on; turbo: program 0x17, loop. The loops are category PLAYER ENGINE. */
typedef struct {
    uint8_t effectLevel;
    AudioEngineVoiceOutput pop, reverse, limiter, turbo;
} AudioEngineExtraOutput;

/* dipped: this tick keyed the pop and the layer was inside its window, so pitchQ8 is the half-speed dip (A2-8). It is a
 * flag of its own: the normal pitch is clamped to 0x80 too, so the value cannot tell the two apart. */
typedef struct {
    uint8_t gain;
    uint16_t pitchQ8;
    bool dipped;
} AudioEngineLayerOutput;

/* Initialise the controller with the source-backed cold-start values. */
void audioEngineLayersReset(AudioEngineLayerState *s, float maxRpm);

/* The gear-shift pitch trim of 0x8c026b10 (A2-doppler.md; the "dopplerTrim" byte at row+0xba, a downshift wobble, not a Doppler effect).
 * One step per game tick with the signed gear. Returns the signed byte the original writes (-32..32, Q8 pitch units: it is added to the
 * pitch of the player's engine layers and, through the player's row, of every computer driven car's engine voices). direction (may be
 * NULL) gets 0 unchanged, -1 downshift, +1 upshift. */
typedef struct { uint8_t previousGear, ticks; } AudioShiftTrim;
int audioShiftTrimStep(AudioShiftTrim *s, int gear, int *direction);

/* Call once per audio voice update with the simulator's published RPM, normalized throttle,
 * signed gear (-1 is reverse), squared distance from listener eye to the car record origin,
 * and the car's signed SoundPitch (additive Q8). The first step advances controller state
 * and returns zero gain and unity pitch for key-on. Layer gain is 0..255 and output pitch is
 * clamped to 0x80..0x1ff, where 0x100 is unity. Keep each layer's buffer queued at zero gain.
 * On the tick that keys the pop every layer inside its window is sent 0x80 (A2-8). car may be
 * NULL (standing car, no turbo) and extra may be NULL. The spatial filter write is not modelled. */
void audioEngineLayersStep(AudioEngineLayerState *s, const AudioEngineProfile *profile,
                           float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8,
                           AudioEngineLayerOutput out[AUDIO_ENGINE_LAYER_COUNT]);
void audioEngineStep(AudioEngineLayerState *s, const AudioEngineProfile *profile,
                     float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8,
                     const AudioEngineCarInput *car,
                     AudioEngineLayerOutput out[AUDIO_ENGINE_LAYER_COUNT], AudioEngineExtraOutput *extra);


/* A2-19: London's city program 6 has two program layers on one sample, roots 84 and 86 (SOUND/LONDON.MPB; the only
 * program on the disc with a second layer), and the sound driver keys a voice per layer. variant is the city emitter's
 * bank (1 = London). Returns the second voice's rate relative to the first voice's, or 0 when the program has no second
 * layer. */
float audioCitySecondLayerRatio(unsigned variant, unsigned program);

/* ---- wheel impact one-shot ---- */
#define AUDIO_WHEEL_THRESHOLD 0.06f   /* 0x8c10a298, copied into slot+0x80 and +0x88 at 0x8c021c70 */

typedef struct { uint32_t counter[2]; } AudioWheelImpactState;

typedef struct {
    bool rain;       /* true: program 5 of the weather bank; false: program 0x13/0x14 of the car bank */
    int program;
    int volume;      /* volume byte 0..255 */
    int pitchQ8;     /* driver pitch word, 0x100 = the sample's root rate */
} AudioWheelImpactCue;

/* One tick. wheel[i] = wheel record i's +0x08 float. speed = slot+0xac (horizontal car speed, units per tick).
 * effectLevel = slot+0x52. rainLevel = 0x8c1a3f34 (0..5). Returns the number of cues written to out[2]: front pair first. */
int audioWheelImpactStep(AudioWheelImpactState *s, const float wheel[4], unsigned rainLevel, float speed,
                         unsigned effectLevel, uint32_t (*rnd)(void *), void *rndArg, AudioWheelImpactCue out[2]);


/* ---- A2 opponent extra layers (merged here so every audio build already carries them) ---- */
/* A2 (D17 follow-up): the extra voices of a computer driven car, decoded from the retail per-frame loop (qa/evidence/A2-opp-engine-layers.md).
 * Pure laws, no audio device: each step takes one frame of the car's inputs and the voice state and returns the driver calls the original
 * makes (0x8c088914 key, 0x8c088f08 category, 0x8c088e48 volume, 0x8c088f94 pitch, 0x8c0891be near, 0x8c088ba0 stop). The position and
 * velocity calls the original also makes are the caller's business (the port derives pan and distance itself).
 *  - tyre skid        FUN_8c028744  loops key 0x02001515 while the four wheel slips sum above 0.5
 *  - collision impact FUN_8c028a48  one shot, key 0x02001919 / 0x02001818, on the first frame of a contact
 *  - horn             mode 0 block of FUN_8c0281f0, key 0x02000f0f, patterned with the table at 0x8c10a319
 * Checked against the original's answers in tools/audio_opp_layers_vectors.h by tools/test_audio_opp_layers.py. */
#include <stdint.h>

typedef uint32_t (*AudioOppRand)(void *arg);   /* the original's rand() 0x8c02fc08: 15 bits, 0..0x7fff */

typedef struct {
    int16_t skidHandle;       /* slot +0x10, -1 = no voice */
    uint16_t skidBase;        /* slot +0x12 */
    uint32_t skidCounter;     /* slot +0x14 */
    uint8_t skidJitter;       /* slot +0x0f */
    uint32_t impactCounter;   /* slot +0x18 */
    int16_t hornHandle;       /* slot +0x02, -1 = no voice */
    uint8_t hornPhase;        /* slot +0x0a */
    uint8_t hornPattern;      /* slot +0x0b */
    uint16_t hornCounter;     /* slot +0x0c */
} AudioOppLayerState;

enum { AUDIO_OPP_OP_KEY = 1, AUDIO_OPP_OP_STOP, AUDIO_OPP_OP_CATEGORY, AUDIO_OPP_OP_VOLUME, AUDIO_OPP_OP_PITCH, AUDIO_OPP_OP_NEAR };
typedef struct { int op; uint32_t value; } AudioOppLayerEvent;   /* KEY: the key word; the others: the argument (NEAR: 60) */
#define AUDIO_OPP_EVENTS_MAX 8

#define AUDIO_OPP_KEY_SKID 0x02001515u
#define AUDIO_OPP_KEY_HORN 0x02000f0fu
#define AUDIO_OPP_HORN_RANGE 50.0f
#define AUDIO_OPP_HORN_DENOMINATOR 30u    /* 0x8c1ad503 outside the attract demo (200 inside it) */

void audioOppLayerInit(AudioOppLayerState *s);
/* slip[4] = the wheel records' +0x50 floats at car+0xac, 0x118, 0x184, 0x1f0. Returns the number of events. */
int audioOppSkidStep(AudioOppLayerState *s, const float slip[4], AudioOppRand rnd, void *arg, AudioOppLayerEvent *out);
/* contactFlags = car+0x344 (u16), velocity3 = car+0x3a0 (the y part is ignored). */
int audioOppImpactStep(AudioOppLayerState *s, unsigned contactFlags, const float velocity3[3], AudioOppRand rnd, void *arg, AudioOppLayerEvent *out);
/* distance = the engine voice's 3D distance (0x8c089468), negative when the voice is not active. */
int audioOppHornStep(AudioOppLayerState *s, float distance, unsigned denominator, AudioOppRand rnd, void *arg, AudioOppLayerEvent *out);

#endif
