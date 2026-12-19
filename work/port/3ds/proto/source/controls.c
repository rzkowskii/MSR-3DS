/* controls.c: see controls.h. */
#include "controls.h"
#include "input_map.h"
#include <math.h>

void controlsDefaultConfig(ControlsConfig *cfg)
{
    cfg->deadZone = INPUT3DS_DEFAULT_DEAD_ZONE;
    cfg->fullScale = INPUT3DS_DEFAULT_FULL_SCALE;
    cfg->manual = false;
    cfg->layout = CTL_LAYOUT_DEFAULT;
    cfg->rampFrames = CTL_PEDAL_RAMP_FRAMES;
    cfg->sampleVblanks = 1;
}

float controlsSteerFromPad(int rawX, const ControlsConfig *cfg)
{
    Input3dsConfig ic;
    input3dsDefaultConfig(&ic);
    ic.deadZone = cfg->deadZone;
    ic.fullScale = cfg->fullScale;
    /* Katana x1 (-128..127) / 128, linear: the retail pad task 0x8c095b7a with dead zone 0. */
    return (float)input3dsAxis(rawX, &ic) / 128.0f;
}

/* The retail pad gives analogue triggers: pedal A = sqrt(trigger/255) (0x8c095b7a), pedal B = trigger/255. A digital button has no travel,
 * so it is eased like a quick trigger pull; with rampFrames 0 it is the old on/off. */
static float trigStep(float level, bool held, int ramp)
{
    if (ramp <= 0) return held ? 1.0f : 0.0f;
    float r = 1.0f / (float)ramp;
    level += held ? r : -2.0f * r;
    return level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
}

static float cstickAxis(int raw)
{
    int m = raw < 0 ? -raw : raw;
    if (m <= CTL_CSTICK_DEAD) return 0.0f;
    float v = (float)(m - CTL_CSTICK_DEAD) / (float)(CTL_CSTICK_FULL - CTL_CSTICK_DEAD);
    if (v > 1.0f) v = 1.0f;
    return raw < 0 ? -v : v;
}

void controlsUpdate(ControlsFrame *out, ControlsState *st, const ControlsConfig *cfg, uint32_t held, uint32_t down,
                    int cpadX, int cpadY, int cstickX, int cstickY)
{
    static const struct {
        uint32_t accel, brake, handbrake, up, reverse;
    } bindings[] = {
        {CTL_KEY_A, CTL_KEY_B, CTL_KEY_Y, CTL_KEY_R, CTL_KEY_L},
        {CTL_KEY_R, CTL_KEY_L, CTL_KEY_A, CTL_KEY_B, CTL_KEY_X},
        {CTL_KEY_A, CTL_KEY_B, CTL_KEY_X, CTL_KEY_R, CTL_KEY_L},
        {CTL_KEY_R, CTL_KEY_A, CTL_KEY_L, CTL_KEY_B, CTL_KEY_X},
        {CTL_KEY_A, CTL_KEY_B, CTL_KEY_X, CTL_KEY_R, CTL_KEY_L},
        {CTL_KEY_A, CTL_KEY_L, CTL_KEY_R, CTL_KEY_B, CTL_KEY_X},
        {CTL_KEY_R, CTL_KEY_L, CTL_KEY_X, CTL_KEY_B, CTL_KEY_A},
    };
    const unsigned layout = cfg->layout <= 6 ? cfg->layout : 0;
    const bool digital = layout >= 4;
    *out = (ControlsFrame){0};
    float steer = digital ? 0.0f : controlsSteerFromPad(cpadX, cfg);
    if (!layout || digital) {
        if (held & CTL_KEY_DLEFT) steer = -1.0f;
        else if (held & CTL_KEY_DRIGHT) steer = CTL_STEER_RIGHT_MAX;
    }
    if (steer < -1.0f) steer = -1.0f;
    if (steer > CTL_STEER_RIGHT_MAX) steer = CTL_STEER_RIGHT_MAX;
    out->steer = steer;
    /* New 3DS: ZR and ZL are a second accelerate and brake in every layout (docs/DECISIONS.md D2).
     * 0x8c03c282 (E12): where a Classic layout puts a pedal on a face button (A/B), the original writes
     * 1.0 immediately with no trigger curve; trigger pedals (R/L, ZR/ZL) and layout 0 keep rampFrames. */
    const uint32_t accelKey = bindings[layout].accel, brakeKey = bindings[layout].brake;
    const bool digitalAccel = layout != 0 && (accelKey & (CTL_KEY_A | CTL_KEY_B)) != 0;
    const bool digitalBrake = layout != 0 && (brakeKey & (CTL_KEY_A | CTL_KEY_B)) != 0;
    const bool accelFace = digitalAccel && (held & accelKey) != 0;
    const bool brakeFace = digitalBrake && (held & brakeKey) != 0;
    const bool accelTrigHeld = (held & ((digitalAccel ? 0u : accelKey) | CTL_KEY_ZR)) != 0;
    const bool brakeTrigHeld = (held & ((digitalBrake ? 0u : brakeKey) | CTL_KEY_ZL)) != 0;
    /* A frame can span two display refreshes. Take the same trigger steps
     * as the 60 Hz path, capped at two even if rendering stalled. */
    const unsigned ticks = cfg->sampleVblanks && cfg->sampleVblanks <= 6 ? cfg->sampleVblanks : 1;
    for (unsigned t = 0; t < (ticks > 1 ? 2u : 1u); ++t) {
        st->accelTrig = trigStep(st->accelTrig, accelTrigHeld, cfg->rampFrames);
        st->brakeTrig = trigStep(st->brakeTrig, brakeTrigHeld, cfg->rampFrames);
    }
    if ((brakeTrigHeld || brakeFace) && !accelTrigHeld && !accelFace) st->accelTrig = 0.0f;   /* braking cuts the throttle at once (accel would otherwise outrank the brake) */
    out->accel = accelFace ? 1.0f : (st->accelTrig > 0.0f ? sqrtf(st->accelTrig) : 0.0f);
    out->brake = brakeFace ? 1.0f : st->brakeTrig;
    out->pedal = out->accel > 0.0f ? out->accel : out->brake > 0.0f ? -out->brake : 0.0f;
    out->handbrake = (held & bindings[layout].handbrake) != 0;
    out->reverse = !cfg->manual && (held & bindings[layout].reverse);
    out->gearUp = cfg->manual && (down & bindings[layout].up);
    out->gearDown = cfg->manual && (down & bindings[layout].reverse);
    out->camera = !digital && (down & (layout ? CTL_KEY_DRIGHT : CTL_KEY_X)) != 0;
    if (layout >= 1 && layout <= 3) out->viewStep = (down & CTL_KEY_DUP) ? -1 : (down & CTL_KEY_DDOWN) ? 1 : 0;
    /* Classic 4..6, where the d-pad steers: the stick is the camera button (0x8c03c282, input_map.c stickCamera).
     * Past 0.2 up is one view closer, down one farther; each direction fires once until the stick is neutral. */
    const float stickUp = digital ? controlsSteerFromPad(cpadY, cfg) : 0.0f;
    if (stickUp > 0.2f) {
        if (!(st->cameraStickLatch & 2u)) { out->viewStep = -1; st->cameraStickLatch |= 2u; }
    } else if (-0.2f > stickUp) {
        if (!(st->cameraStickLatch & 1u)) { out->viewStep = 1; st->cameraStickLatch |= 1u; }
    } else st->cameraStickLatch = 0;
    out->pause = (down & CTL_KEY_START) != 0;
    if (held & CTL_KEY_SELECT) {
        if (st->selectFrames < CTL_SELECT_HOLD_FRAMES) st->selectFrames += ticks;
        if (st->selectFrames >= CTL_SELECT_HOLD_FRAMES && !st->selectLong) { st->selectLong = true; out->debugToggle = true; }
    } else {
        if (st->selectFrames && !st->selectLong) out->pageToggle = true;
        st->selectFrames = 0;
        st->selectLong = false;
    }
    if (!cstickX && !cstickY) {
        cstickX = (held & CTL_KEY_CSTICK_RIGHT) ? CTL_CSTICK_FULL : (held & CTL_KEY_CSTICK_LEFT) ? -CTL_CSTICK_FULL : 0;
        cstickY = (held & CTL_KEY_CSTICK_UP) ? CTL_CSTICK_FULL : (held & CTL_KEY_CSTICK_DOWN) ? -CTL_CSTICK_FULL : 0;
    }
    out->lookYaw = cstickAxis(cstickX);
    out->lookPitch = cstickAxis(cstickY);
    out->lookBack = (layout && (held & CTL_KEY_Y)) ||
                    (out->lookPitch < -0.5f && out->lookYaw > -0.5f && out->lookYaw < 0.5f);
}
