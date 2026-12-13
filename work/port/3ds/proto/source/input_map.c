/* input_map.c: see input_map.h. Addresses are MSR.BIN (USA Rev A, base 0x8c010000). Single precision throughout, in the
 * operation order of the SH-4 code (fmul by the pool reciprocal, not a division), so results match the oracle bit for bit. */
#include "input_map.h"
#include <math.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("fp-contract=off")
#endif

/* 0x8c095b7a edge machine for every button word: 0 released, 3 on the first update held, 2 afterwards. */
static void edgeStep(int32_t *e, int held)
{
    if (!held) *e = 0;
    else if ((*e & 2) == 0) *e = 3;
    else *e = 2;
}

static const float K_TRIGGER = 0.003921568859368563f; /* pool 0x8c096804 (0x3b808081) */
static const float K_STICK   = 0.0078125f;            /* pool 0x8c096810 */
static const float K_NAV     = 64.0f;                 /* pools 0x8c0965d4/dc, 0x8c0967f0/fc: -64.0 / 64.0 */

void dcPadUpdate(DcPadRecord *rec, const DcPadRaw *raw, float deadZone)
{
    uint32_t on = raw->on;
    if (raw->connected) {                              /* 0x8c095bf8 */
        rec->status = 1;
        rec->type = raw->racingWheel ? 2 : 1;          /* 0x8c095c14: product word 'Raci' */
    } else {
        rec->status = 0;                               /* 0x8c095ce4; type keeps its last value */
    }
    rec->start = (on & DC_BTN_START) != 0;             /* 0x8c095d0a.. */
    rec->a = (on & DC_BTN_A) != 0;
    rec->b = (on & DC_BTN_B) != 0;
    rec->x = (on & DC_BTN_X) != 0;
    rec->y = (on & DC_BTN_Y) != 0;
    rec->up = (on & DC_BTN_UP) != 0;
    rec->down = (on & DC_BTN_DOWN) != 0;
    rec->left = (on & DC_BTN_LEFT) != 0;
    rec->right = (on & DC_BTN_RIGHT) != 0;
    /* Soft reset chord (sets 0x8c1ac354 when 0x8c1ac36c != 0, 0x8c1857b8 == 0, 0x8c10ad9a != 1; those game flags are not
     * modelled, the chord alone is reported). */
    rec->softReset = (rec->type == 1 && rec->start && rec->a && rec->b && rec->x && rec->y) ||
                     (rec->type == 2 && rec->start && rec->a && rec->b && (rec->up || rec->down));
    if (rec->start) rec->a = rec->b = rec->x = rec->y = 0;  /* START held masks the face buttons */
    edgeStep(&rec->aE, rec->a);
    edgeStep(&rec->bE, rec->b);
    edgeStep(&rec->xE, rec->x);
    edgeStep(&rec->yE, rec->y);
    edgeStep(&rec->startE, rec->start);
    edgeStep(&rec->leftE, rec->left);
    edgeStep(&rec->rightE, rec->right);
    edgeStep(&rec->upE, rec->up);
    edgeStep(&rec->downE, rec->down);
    {
        float fx = (float)raw->x1, fy = (float)raw->y1;
        edgeStep(&rec->navLeftE, rec->left || -K_NAV > fx);
        edgeStep(&rec->navRightE, rec->right || fx > K_NAV);
        edgeStep(&rec->navUpE, rec->up || -K_NAV > fy);
        edgeStep(&rec->navDownE, rec->down || fy > K_NAV);
    }
    rec->l = (float)raw->l * K_TRIGGER;                /* 0x8c09673a: +0x1a -> +0x58 */
    rec->r = (float)raw->r * K_TRIGGER;                /* 0x8c09675c: +0x18 -> +0x5c */
    rec->stickX = (float)raw->x1 * K_STICK;            /* 0x8c09677a: +0x1c -> +0x04 */
    rec->stickY = (float)raw->y1 * K_STICK;            /* 0x8c09679c: +0x1e -> +0x08 */

    /* 0x8c096dae: dead-zone pass on stickX only, for connected ports. D = [0x8c1147ec]. */
    if (rec->status == 1) {
        float v = rec->stickX;
        if (v > 0.0f) {
            v = v - deadZone;
            if (v > 0.0f) { float k = 1.0f / (1.0f - deadZone); v = v * k; }
            else v = 0.0f;
        } else {
            v = -v;
            v = v - deadZone;
            if (v > 0.0f) { float k = 1.0f / (1.0f - deadZone); v = v * k; }
            else v = 0.0f;
            v = -v;                                    /* a centred stick ends as -0.0f, as in the original */
        }
        rec->stickX = v;
    }
}

static const float K_TRIG_BTN = 0.3f;   /* 0x8c03c368: trigger used as a button */
static const float K_STICK_BTN = 0.2f;  /* 0x8c03c364 / -0.2 at 0x8c03c360: stick used as camera-horn */

static uint8_t counter(uint8_t prev, int on) { return on ? (prev == 0 ? 1 : 2) : 0; }
static float sqrtNz(float v) { return v != 0.0f ? sqrtf(v) : v; }

/* Configurations 3..5: the analogue stick is Camera / Horn. */
static void stickCamera(CarControls *car, CarFetchState *st, const DcPadRecord *rec)
{
    if (-K_STICK_BTN > rec->stickX) car->flags332 |= 0x10;
    if (rec->stickX > K_STICK_BTN) car->flags332 |= 0x20;
    if (-K_STICK_BTN > rec->stickY) {
        if ((st->latch & 2) == 0) { car->flags332 |= 2; st->latch |= 2; }
    } else if (rec->stickY > K_STICK_BTN) {
        if ((st->latch & 1) == 0) { car->flags332 |= 1; st->latch |= 1; }
    } else {
        st->latch &= ~3u;
    }
}

/* Configurations 0..2: the d-pad is Camera / Horn. */
static void dpadCamera(CarControls *car, const DcPadRecord *rec)
{
    if (rec->upE & 1) car->flags332 |= 2;
    if (rec->downE & 1) car->flags332 |= 1;
    if (rec->left) car->flags332 |= 0x10;
    if (rec->right) car->flags332 |= 0x20;
}

static float dpadSteer(const DcPadRecord *rec)
{
    return rec->left ? -1.0f : rec->right ? 1.0f : 0.0f;
}

/* Automatic gearbox (car+0x2e0 != 0): the reverse control is a held button, and holding it in reverse gear (-1) is full
 * throttle. Manual: the control is the button's first-tick edge (gear down). */
static void reverseControl(CarControls *car, int automatic, int gear, int held, int32_t edge)
{
    if (!automatic) car->gearDown = (edge & 1) != 0;
    else {
        car->gearDown = held != 0;
        if (car->gearDown && gear == -1) car->accel = 1.0f;
    }
}

void carControlsFetch(CarControls *car, CarFetchState *st, const DcPadRecord *rec, int mode, int automatic, int gear)
{
    car->flags332 = 0;                                 /* 0x8c03c2a0: +0x32f, +0x330, +0x332 cleared */
    if (rec->type == 2) {                              /* racing controller (0x8c03c2c2) */
        car->steer = rec->stickX;
        car->brake = rec->l;
        car->accel = sqrtNz(rec->r);
        car->handbrake = (uint8_t)rec->a;
        if (rec->b) car->flags332 |= 8;
        car->gearUp = (uint8_t)(rec->upE & 1);
        if (!automatic) car->gearDown = (rec->downE & 1) != 0;
        else {
            car->gearDown = rec->down != 0;
            if (car->gearDown && gear == -1) car->accel = 1.0f;
        }
    } else switch (mode) {
    case 0:  /* Steering stick, Brake L, Accelerate R, Handbrake A, Gear Up B, View Behind Y, Reverse X, Camera d-pad */
        car->steer = rec->stickX;
        car->brake = rec->l;
        car->accel = sqrtNz(rec->r);
        car->handbrake = (uint8_t)rec->a;
        car->gearUp = (uint8_t)(rec->bE & 1);
        if (rec->y) car->flags332 |= 8;
        dpadCamera(car, rec);
        reverseControl(car, automatic, gear, rec->x, rec->xE);
        break;
    case 1:  /* Accelerate A, Brake B, Handbrake X, Gear Up R, Reverse L, View Y */
        car->steer = rec->stickX;
        car->brake = rec->b ? 1.0f : 0.0f;
        car->accel = rec->a ? 1.0f : 0.0f;
        car->handbrake = (uint8_t)rec->x;
        car->gearUp = counter(car->gearUp, rec->r > K_TRIG_BTN);
        car->gearDown = counter(car->gearDown, rec->l > K_TRIG_BTN);
        if (rec->y) car->flags332 |= 8;
        dpadCamera(car, rec);
        if (automatic) {
            car->gearDown = rec->l > K_TRIG_BTN;
            if (car->gearDown && gear == -1) car->accel = 1.0f;
        }
        break;
    case 2:  /* Accelerate R, Brake A, Handbrake L, Gear Up B, Reverse X, View Y */
        car->steer = rec->stickX;
        car->brake = rec->a ? 1.0f : 0.0f;
        car->accel = sqrtNz(rec->r);
        car->handbrake = rec->l > K_TRIG_BTN;
        car->gearUp = (uint8_t)(rec->bE & 1);
        if (rec->y) car->flags332 |= 8;
        dpadCamera(car, rec);
        reverseControl(car, automatic, gear, rec->x, rec->xE);
        break;
    case 3:  /* Steering d-pad, Accelerate A, Brake B, Handbrake X, Gear Up R, Reverse L, View Y, Camera stick */
        car->steer = dpadSteer(rec);
        car->brake = rec->b ? 1.0f : 0.0f;
        car->accel = rec->a ? 1.0f : 0.0f;
        car->handbrake = (uint8_t)rec->x;
        car->gearUp = counter(car->gearUp, rec->r > K_TRIG_BTN);
        car->gearDown = counter(car->gearDown, rec->l > K_TRIG_BTN);
        if (rec->y) car->flags332 |= 8;
        stickCamera(car, st, rec);
        if (automatic) {
            car->gearDown = rec->l > K_TRIG_BTN;
            if (car->gearDown && gear == -1) car->accel = 1.0f;
        }
        break;
    case 4:  /* Steering d-pad, Brake L, Handbrake R, Accelerate A, Gear Up B, Reverse X, View Y, Camera stick */
        car->steer = dpadSteer(rec);
        car->brake = rec->l;
        car->accel = rec->a ? 1.0f : 0.0f;
        car->handbrake = rec->r > K_TRIG_BTN;
        car->gearUp = (uint8_t)(rec->bE & 1);
        if (rec->y) car->flags332 |= 8;
        stickCamera(car, st, rec);
        reverseControl(car, automatic, gear, rec->x, rec->xE);
        break;
    case 5:  /* Steering d-pad, Brake L, Accelerate R, Reverse A, Gear Up B, Handbrake X, View Y, Camera stick */
        car->steer = dpadSteer(rec);
        car->brake = rec->l;
        car->accel = sqrtNz(rec->r);
        car->handbrake = (uint8_t)rec->x;
        car->gearUp = (uint8_t)(rec->bE & 1);
        if (rec->y) car->flags332 |= 8;
        stickCamera(car, st, rec);
        reverseControl(car, automatic, gear, rec->a, rec->aE);
        break;
    default:
        break;
    }
    /* 0x8c03ccxx: [0x8c548ae4] forces 0x10 and is cleared; not modelled (no writer found in this lane). */
}

/* ---------------- 3DS adapter ---------------- */

void input3dsDefaultConfig(Input3dsConfig *cfg)
{
    cfg->deadZone = INPUT3DS_DEFAULT_DEAD_ZONE;
    cfg->fullScale = INPUT3DS_DEFAULT_FULL_SCALE;
    cfg->faceByPosition = 0;
}

int16_t input3dsAxis(int raw, const Input3dsConfig *cfg)
{
    int dz = cfg->deadZone < 0 ? 0 : cfg->deadZone;
    int full = cfg->fullScale > dz + 1 ? cfg->fullScale : dz + 1;
    int mag = raw < 0 ? -raw : raw;
    if (mag <= dz) return 0;
    /* Linear from the edge of the dead zone to full scale, so small deflections still reach x1 = +-1 (the retail stick has
     * no software dead zone; this only hides the circle pad's rest noise). Rounded to nearest, clamped to -128..127. */
    int v = ((mag - dz) * 128 + (full - dz) / 2) / (full - dz);
    if (raw < 0) return (int16_t)(v > 128 ? -128 : -v);
    return (int16_t)(v > 127 ? 127 : v);
}

void input3dsToDc(DcPadRaw *out, uint32_t keys, int dx, int dy, const Input3dsConfig *cfg)
{
    uint32_t on = 0;
    if (cfg->faceByPosition) {
        if (keys & N3DS_KEY_B) on |= DC_BTN_A;   /* bottom */
        if (keys & N3DS_KEY_A) on |= DC_BTN_B;   /* right */
        if (keys & N3DS_KEY_Y) on |= DC_BTN_X;   /* left */
        if (keys & N3DS_KEY_X) on |= DC_BTN_Y;   /* top */
    } else {
        if (keys & N3DS_KEY_A) on |= DC_BTN_A;
        if (keys & N3DS_KEY_B) on |= DC_BTN_B;
        if (keys & N3DS_KEY_X) on |= DC_BTN_X;
        if (keys & N3DS_KEY_Y) on |= DC_BTN_Y;
    }
    if (keys & N3DS_KEY_START) on |= DC_BTN_START;
    if (keys & N3DS_KEY_DUP) on |= DC_BTN_UP;
    if (keys & N3DS_KEY_DDOWN) on |= DC_BTN_DOWN;
    if (keys & N3DS_KEY_DLEFT) on |= DC_BTN_LEFT;
    if (keys & N3DS_KEY_DRIGHT) on |= DC_BTN_RIGHT;
    out->on = on;
    /* Digital shoulders stand in for the analogue triggers at full travel (ZL/ZR on New models alias L/R). (queue E12) */
    out->r = (keys & (N3DS_KEY_R | N3DS_KEY_ZR)) ? 255 : 0;
    out->l = (keys & (N3DS_KEY_L | N3DS_KEY_ZL)) ? 255 : 0;
    out->x1 = input3dsAxis(dx, cfg);
    out->y1 = input3dsAxis(-dy, cfg);            /* 3DS up is +dy; Dreamcast up is -y1 */
    out->connected = 1;
    out->racingWheel = 0;
}
