#include "audio_engine_layers.h"

#include <math.h>
#include <stddef.h>

void audioEngineLayersReset(AudioEngineLayerState *s, float maxRpm)
{
    if (!isfinite(maxRpm) || maxRpm <= 900.0f) maxRpm = 7000.0f;
    /* 0x8c01db94 cold-start values; 0x8c021b8c supplies the per-car RPM constants. */
    *s = (AudioEngineLayerState){
        .rpmScale = 6920.0f / maxRpm,
        .rpmLimit = maxRpm - 100.0f,
        .gearAge = 1,
        .attenuation = {255, 255},
        .effectLevel = 255,
        .turboRaw = 0x100,
    };
    for (int i = 0; i < AUDIO_ENGINE_LAYER_COUNT; ++i) s->pitchQ8[i] = 0x100;
}

static void advanceAttenuation(AudioEngineLayerState *s, float distanceSq)
{
    /* 0x8c026554 applies this separate two-group response to the player's engine. */
    if (!isfinite(distanceSq) || distanceSq < 0.0f || distanceSq > 48.0f) distanceSq = 48.0f;
    /* slot+0x52 (A2-9): the two far-field levels of this tick, scaled by 255/380 and, from distance 2 up, by 0.75. */
    const float past = distanceSq - 1.0f;
    float effect = ((220.0f - (past * 120.0f) / 47.0f) + (160.0f + (past * 90.0f) / 47.0f)) * 0x1.57943600p-1f;
    if (!(distanceSq < 2.0f)) effect *= 0.75f;
    s->effectLevel = (uint8_t)effect;
    if (distanceSq < 2.0f) {
        unsigned a = s->attenuation[0];
        unsigned b = s->attenuation[1];
        s->attenuation[0] = (uint8_t)(a < 240 ? a + 16 : 255);
        if (b > 91) b -= 32;
        else if (b < 45) b += 16;
        else b = 60;
        s->attenuation[1] = (uint8_t)b;
    } else {
        float distancePastNear = distanceSq - 1.0f;
        s->attenuation[0] = (uint8_t)(220.0f - (distancePastNear * 120.0f) / 47.0f);
        s->attenuation[1] = (uint8_t)(160.0f + (distancePastNear * 90.0f) / 47.0f);
    }
}

static void advanceLoad(AudioEngineLayerState *s, float rawRpm, float throttle)
{
    /* 0x8c0267bc reads the previous step's gear direction, age and over-limit counter. */
    if (!s->gearAge) {
        const bool raise = s->shiftDirection != 1 && s->rpm >= 1500.0f;
        s->load[0] = raise ? 220 : 180;
        s->load[1] = raise ? 255 : 200;
        return;
    }

    int target[2] = {180, 160};
    if (throttle > 0.0f && (rawRpm <= s->rpmLimit || s->overLimitTicks <= 32)) {
        float rpm = s->rpm;
        target[0] = rpm < 6000.0f ? (int)((rpm * 55.0f) / 6000.0f + 200.0f) : 255;
        if (rpm < 2000.0f) target[1] = (int)((rpm * 160.0f) / 2000.0f + 80.0f);
        else if (rpm < 6000.0f) target[1] = 240;
        else if (rpm < 7000.0f) target[1] = (int)(240.0f - ((rpm - 6000.0f) * 80.0f) / 1000.0f);
    }

    const int maxRise = s->shiftDirection == -1 ? 32 : 4;
    for (int group = 0; group < 2; ++group) {
        int previous = s->load[group];
        if (target[group] > previous + maxRise) target[group] = previous + maxRise;
        else if (target[group] < previous - 4) target[group] = previous - 4;
        s->load[group] = (uint8_t)target[group];
    }
}

int audioShiftTrimStep(AudioShiftTrim *s, int gear, int *direction)
{
    /* 0x8c026b10: the saved gear is a zero-extended byte (row+0x53) compared with the signed gear (car+0x314). A lower gear loads
     * the countdown (row+0x58) with 16 and the counter row+0x54 with 0; a higher one only clears the counter. While the countdown
     * runs, trim = (wave[(16 - countdown) & 3] * countdown) >> 4 (rounded toward zero) goes to the byte row+0xba, then the
     * countdown falls by one. The retail byte is read for the computer driven cars too (A2-doppler.md). */
    int previous = s->previousGear;
    if (direction) *direction = gear == previous ? 0 : gear < previous ? -1 : 1;
    if (gear < previous) s->ticks = 16;
    s->previousGear = (uint8_t)gear;
    if (!s->ticks) return 0;

    static const int wave[4] = {-32, 0, 32, 0};
    const unsigned phase = (16u - s->ticks) % 4u;
    const int trimQ8 = (wave[phase] * s->ticks) / 16;
    --s->ticks;
    return trimQ8;
}

static int advanceGear(AudioEngineLayerState *s, int gear)
{
    AudioShiftTrim t = {s->previousGear, s->shiftTicks};
    int direction;
    const int trimQ8 = audioShiftTrimStep(&t, gear, &direction);
    s->previousGear = t.previousGear; s->shiftTicks = t.ticks;
    ++s->gearAge;
    if (direction) { s->gearAge = 0; s->shiftDirection = (int8_t)direction; }
    return trimQ8;
}

static unsigned engineLayerGain(const AudioEngineLayer *layer, float rpm)
{
    float gain = layer->gain;
    if (rpm < layer->inHi) gain = (gain * (rpm - layer->inLo)) / (layer->inHi - layer->inLo);
    else if (rpm >= layer->outLo) gain = (gain * (layer->outHi - rpm)) / (layer->outHi - layer->outLo);
    if (!(gain > 0.0f)) return 0;
    return gain >= 255.0f ? 255 : (unsigned)gain;
}

/* The sound driver's pitch setter compares the 16-bit value unsigned (0x8c0cb75c). */
static uint16_t driverPitch(int p)
{
    const uint16_t v = (uint16_t)p;
    return v < 0x80 ? 0x80 : v > 0x1ff ? 0x1ff : v;
}

/* 0x8c026c94: after a downshift with the throttle closed, a random countdown keys the pop. True on the tick that keys it.
 * 0x8c02fc08 is the C library rand(); the original shares its state with the whole game, the port keeps its own. */
static bool advancePop(AudioEngineLayerState *s, float rpm, float throttle, int gear)
{
    if (throttle != 0.0f || s->shiftDirection >= 0 || s->gearAge <= 12 || s->gearAge >= 120 ||
        !(rpm > 2000.0f) || gear >= 4) return false;
    if (!s->popCountdown) {
        s->popRandom = s->popRandom * 0x41c64e6du + 0x3039u;
        s->popCountdown = ((s->popRandom >> 16) & 0x7fffu) % (s->gearAge + 2u) / 2u + 2u;
        return false;
    }
    return s->popCountdown-- == 1u;
}

/* Tail of 0x8c026e56: reverse gear adds a voice on layer 2's sample, half a unity faster and without SoundPitch. */
static bool advanceReverse(AudioEngineLayerState *s, const AudioEngineLayer *layer, int gear, float speed)
{
    if (gear >= 0) {
        s->reverseOn = false;
        return false;
    }
    if (!s->reverseOn) {   /* key-on tick: volume 0, the sample's own pitch */
        s->reverseOn = true;
        s->reverseGain = 0;
        s->reversePitchQ8 = 0x100;
        return true;
    }
    const float rpmPitch = (s->rpm - layer->referenceRpm) * 0.048f;
    const int term = rpmPitch >= -32768.0f && rpmPitch < 32768.0f ? (int)rpmPitch : 0;
    s->reversePitchQ8 = driverPitch((int)(uint16_t)term + (int)(uint16_t)layer->pitchQ8 + 128);
    float level = speed * 512.0f;
    if (level > 128.0f) level = 128.0f;
    s->reverseGain = (uint8_t)((level * (float)s->effectLevel) / 255.0f);
    return false;
}

/* 0x8c0273ec: a turbo car with a human driver; level 128 while the speed rises between 0.5 and 1.0. Without that gate the
 * routine returns at once, so a voice that is sounding stays as it is. */
static bool advanceTurbo(AudioEngineLayerState *s, float speed, bool gate)
{
    if (!gate) return false;
    const bool rising = s->previousSpeed < speed;
    const int old = s->turboLevel;
    int level = rising && speed > 0.5f && speed < 1.0f ? 128 : 0;
    bool keyed = false;
    if (level && !s->turboOn) keyed = s->turboOn = true;
    if (level > old + 4) level = keyed && level > old + 8 ? old + 8 : old + 4;
    else if (level < old - 4) level = old - 4;
    s->turboLevel = (uint8_t)level;
    if (level < 4) s->turboOn = false;
    else if (s->turboOn) {
        s->turboGain = (uint8_t)(((float)level * (float)s->effectLevel) / 255.0f);
        if (rising) s->turboRaw = (int16_t)(speed < 63.0f ? (int)(512.0f * speed) : 511);
        s->turboPitchQ8 = driverPitch(s->turboRaw);
    }
    s->previousSpeed = speed;
    return keyed;
}

void audioEngineStep(AudioEngineLayerState *s, const AudioEngineProfile *profile,
                     float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8,
                     const AudioEngineCarInput *car,
                     AudioEngineLayerOutput out[AUDIO_ENGINE_LAYER_COUNT], AudioEngineExtraOutput *extra)
{
    if (!isfinite(rpm)) rpm = 800.0f;
    else if (rpm < 0.0f) rpm = 0.0f;
    if (!isfinite(throttle)) throttle = 0.0f;

    /* 0x8c022adc scales raw RPM, caps it, then limits change in either direction per update. */
    float nextRpm = rpm * s->rpmScale;
    if (nextRpm > s->rpmLimit) nextRpm = s->rpmLimit;
    if (nextRpm > s->rpm + 256.0f) nextRpm = s->rpm + 256.0f;
    if (nextRpm < s->rpm - 256.0f) nextRpm = s->rpm - 256.0f;
    s->rpm = nextRpm;

    advanceAttenuation(s, distanceSq);
    advanceLoad(s, rpm, throttle);
    const int shiftQ8 = advanceGear(s, gear);
    const bool pop = advancePop(s, rpm, throttle, gear);
    const float speed = car && isfinite(car->speed) && car->speed > 0.0f ? car->speed : 0.0f;

    /* 0x8c02793e starts all voices at zero gain and updates their windows from the following tick. */
    for (int i = 0; i < AUDIO_ENGINE_LAYER_COUNT; ++i) {
        const AudioEngineLayer *layer = &profile->layers[i];
        unsigned gain = 0;
        bool dipped = false;
        if (s->started && nextRpm >= layer->inLo && nextRpm < layer->outHi) {
            const int group = i < 4 ? 0 : 1;
            gain = (engineLayerGain(layer, nextRpm) * s->load[group] * s->attenuation[group]) / 65025u;
            const float rpmPitchQ8 = (nextRpm - layer->referenceRpm) * 0.048f;
            if (rpmPitchQ8 >= -32768.0f && rpmPitchQ8 < 32768.0f) {
                const int64_t layerPitchQ8 = (int64_t)(int)rpmPitchQ8 + layer->pitchQ8;
                const int64_t pitch = layerPitchQ8 + pitchTrimQ8 + shiftQ8;
                s->pitchQ8[i] = driverPitch((int)pitch);   /* a negative sum is 0x1ff */
            }
            if (pop) s->pitchQ8[i] = 0x80, dipped = true;   /* half speed for this one tick */
        }
        out[i] = (AudioEngineLayerOutput){(uint8_t)gain, s->pitchQ8[i], dipped};
    }
    s->started = true;
    const bool reverseKeyed = advanceReverse(s, &profile->layers[2], gear, speed);
    const bool turboKeyed = advanceTurbo(s, speed, car && car->turbo && car->human);
    /* 0x8c027738: more than 32 ticks over the limit keys the limiter loop at that tick's level. */
    bool limiterKeyed = false;
    if (rpm > s->rpmLimit) {
        ++s->overLimitTicks;
        if (!s->limiterOn && s->overLimitTicks > 32) {
            limiterKeyed = s->limiterOn = true;
            s->limiterGain = s->effectLevel;
        }
    } else {
        s->overLimitTicks = 0;
        s->limiterOn = false;
    }
    if (extra) *extra = (AudioEngineExtraOutput){
        .effectLevel = s->effectLevel,
        .pop = {pop, pop, pop ? s->effectLevel : 0, 0x100},
        .reverse = {s->reverseOn, reverseKeyed, s->reverseOn ? s->reverseGain : 0, s->reversePitchQ8},
        .limiter = {s->limiterOn, limiterKeyed, s->limiterOn ? s->limiterGain : 0, 0x100},
        .turbo = {s->turboOn, turboKeyed, s->turboOn ? s->turboGain : 0, s->turboPitchQ8},
    };
}

void audioEngineLayersStep(AudioEngineLayerState *s, const AudioEngineProfile *profile,
                           float rpm, float throttle, int gear, float distanceSq, int pitchTrimQ8,
                           AudioEngineLayerOutput out[AUDIO_ENGINE_LAYER_COUNT])
{
    audioEngineStep(s, profile, rpm, throttle, gear, distanceSq, pitchTrimQ8, NULL, out, NULL);
}

/* ---- city program layers (A2-19) ---- */

float audioCitySecondLayerRatio(unsigned variant, unsigned program)
{
    const int rootFirst = 84, rootSecond = 86;   /* LONDON.MPB program 6, layers 0 and 1: same sample, same pan and level */
    return variant == 1 && program == 6 ? exp2f((float)(rootFirst - rootSecond) / 12.0f) : 0.0f;
}

/* ---- wheel impact one-shot (A4) ---- */

/* The two floats at 0x8c10a29c and 0x8c10a2a0 (140 and 200) and the divisor 2.0 interpolate the volume with the speed. */
static int emit(unsigned rainLevel, float speed, unsigned effectLevel, uint32_t (*rnd)(void *), void *arg, AudioWheelImpactCue *out)
{
    float base;
    if (rainLevel > 1) {
        out->rain = true;
        out->program = 5;
        base = 180.0f;
    } else {
        out->rain = false;
        out->program = (rnd(arg) & 1u) ? 0x14 : 0x13;
        float s = speed < 0.0f ? 0.0f : speed;   /* the original keeps 0 when 0 > speed */
        float span = 200.0f - 140.0f;
        base = 140.0f + span * s / 2.0f;
    }
    float v = (float)(effectLevel & 255u) * base / 255.0f;
    if (v > 255.0f) v = 255.0f;
    out->volume = (int)v;
    out->pitchQ8 = 0xec + (int)(rnd(arg) % 40u);
    return 1;
}

int audioWheelImpactStep(AudioWheelImpactState *s, const float wheel[4], unsigned rainLevel, float speed,
                         unsigned effectLevel, uint32_t (*rnd)(void *), void *rndArg, AudioWheelImpactCue out[2])
{
    int n = 0;
    for (int pair = 0; pair < 2; pair++) {
        if (AUDIO_WHEEL_THRESHOLD > wheel[2 * pair] || AUDIO_WHEEL_THRESHOLD > wheel[2 * pair + 1]) {
            if (++s->counter[pair] == 1) n += emit(rainLevel, speed, effectLevel, rnd, rndArg, &out[n]);
        } else {
            s->counter[pair] = 0;
        }
    }
    return n;
}

/* ---- A2 opponent extra layers: tyre skid, collision impact, horn (qa/evidence/A2-opp-engine-layers.md) ---- */

#define PUSH(o, n, opcode, val) do { (o)[(n)].op = (opcode); (o)[(n)].value = (uint32_t)(val); (n)++; } while (0)

void audioOppLayerInit(AudioOppLayerState *s)
{
    *s = (AudioOppLayerState){0};
    s->skidHandle = -1;
    s->hornHandle = -1;
}

int audioOppSkidStep(AudioOppLayerState *s, const float slip[4], AudioOppRand rnd, void *arg, AudioOppLayerEvent *out)
{
    int n = 0;
    float sum = slip[0];
    sum += slip[1];
    sum += slip[2];
    sum += slip[3];
    if (sum > 4.0f) sum = 4.0f;
    if (!(sum > 0.5f)) {
        s->skidCounter = 0;
        if (s->skidHandle != -1) { PUSH(out, n, AUDIO_OPP_OP_STOP, 0); s->skidHandle = -1; }
        return n;
    }
    s->skidCounter++;
    const uint32_t phase = s->skidCounter % 13u;
    if (phase == rnd(arg) % 13u) s->skidJitter = (uint8_t)(rnd(arg) & 0x1fu);
    float volume = 60.0f + 40.0f * (sum + -0.5f);
    volume -= (float)s->skidJitter;
    if (volume > 255.0f) volume = 255.0f;
    else if (!(volume > 0.0f)) volume = 0.0f;
    if (s->skidHandle == -1) {   /* keyed silent, pitch from the base; level and position start next frame */
        s->skidHandle = 5;       /* any valid handle: the host gives the real one */
        PUSH(out, n, AUDIO_OPP_OP_KEY, AUDIO_OPP_KEY_SKID);
        PUSH(out, n, AUDIO_OPP_OP_CATEGORY, 2);
        PUSH(out, n, AUDIO_OPP_OP_VOLUME, 0);
        s->skidBase = (uint16_t)(0xf6u + rnd(arg) % 40U);
        PUSH(out, n, AUDIO_OPP_OP_PITCH, s->skidBase);
        return n;
    }
    if (s->skidCounter % 5u == rnd(arg) % 5u) PUSH(out, n, AUDIO_OPP_OP_PITCH, (uint16_t)(s->skidBase + rnd(arg) % 20u - 10u));
    PUSH(out, n, AUDIO_OPP_OP_VOLUME, (unsigned)volume);
    return n;
}

int audioOppImpactStep(AudioOppLayerState *s, unsigned contactFlags, const float velocity3[3], AudioOppRand rnd, void *arg, AudioOppLayerEvent *out)
{
    int n = 0;
    contactFlags &= 0xffffu;
    if (!contactFlags) { s->impactCounter = 0; return 0; }
    if (!(contactFlags & 1u)) return 0;
    if (++s->impactCounter != 1) return 0;
    float planar = velocity3[0] * velocity3[0];
    planar += velocity3[2] * velocity3[2];
    const float speed = sqrtf(planar);
    PUSH(out, n, AUDIO_OPP_OP_KEY, (rnd(arg) & 3u) ? 0x02001818u : 0x02001919u);
    float volume = (110.0f + (140.0f - 110.0f) * (speed / 2.0f)) * 0.5f;
    if (volume > 255.0f) volume = 255.0f;
    PUSH(out, n, AUDIO_OPP_OP_CATEGORY, 2);
    PUSH(out, n, AUDIO_OPP_OP_VOLUME, (unsigned)volume);
    PUSH(out, n, AUDIO_OPP_OP_PITCH, 0xecu + rnd(arg) % 40U);
    return n;
}

/* 0x8c10a319, five per pattern, rows overlap (stride 5, index up to 6): 2 = volume 0, 1 = volume 0x96, 0 = leave */
static const uint8_t HORN_PATTERN[48] = {2, 1, 0, 0, 0, 2, 1, 2, 1, 2, 0, 0, 0, 2, 1, 0, 0, 0, 0, 0, 2, 1, 2, 0,
                                         1, 0, 2, 0, 1, 2, 2, 0, 1, 0, 0, 0, 0, 0, 2, 1, 0, 0, 1, 0, 1, 0, 1, 0};

int audioOppHornStep(AudioOppLayerState *s, float distance, unsigned denominator, AudioOppRand rnd, void *arg, AudioOppLayerEvent *out)
{
    int n = 0;
    if (distance < 0.0f || distance > AUDIO_OPP_HORN_RANGE) {
        s->hornCounter = 0;
        if (s->hornHandle != -1) { PUSH(out, n, AUDIO_OPP_OP_STOP, 0); s->hornHandle = -1; s->hornPhase = 0; }
        return n;
    }
    s->hornCounter++;
    if (s->hornCounter < 5u) {
        if (rnd(arg) % (denominator ? denominator : 1u) == 0 && s->hornHandle == -1) {
            s->hornHandle = 5;
            PUSH(out, n, AUDIO_OPP_OP_KEY, AUDIO_OPP_KEY_HORN);
            PUSH(out, n, AUDIO_OPP_OP_CATEGORY, 2);
            PUSH(out, n, AUDIO_OPP_OP_VOLUME, 0x96);
            PUSH(out, n, AUDIO_OPP_OP_PITCH, 0xf8u + (rnd(arg) & 0x1fu));
            PUSH(out, n, AUDIO_OPP_OP_NEAR, 60);
            s->hornPattern = (uint8_t)(rnd(arg) & 7u);
        }
    }
    if (s->hornHandle != -1) {
        if (s->hornPhase > 30) { PUSH(out, n, AUDIO_OPP_OP_STOP, 0); s->hornHandle = -1; s->hornPhase = 0; }
        else {
            if (s->hornPhase != 0 && (s->hornPhase & 3u) == 0) {
                const unsigned e = HORN_PATTERN[(unsigned)s->hornPattern * 5u + (unsigned)(s->hornPhase / 4u - 1u)];
                if (e == 2) PUSH(out, n, AUDIO_OPP_OP_VOLUME, 0);
                else if (e == 1) PUSH(out, n, AUDIO_OPP_OP_VOLUME, 0x96);
            }
            s->hornPhase++;
        }
    }
    return n;
}
