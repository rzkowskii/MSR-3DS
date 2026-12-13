/* input_map.h: retail Metropolis Street Racer pad -> car control mapping, plus the 3DS -> virtual Dreamcast pad adapter.
 *
 * Clean-room port of two MSR.BIN (USA Rev A) routines, decoded in lanes/3.6/notes/DECODE.md:
 *   0x8c095b7a  "CONTROL"/"FE_CONTROL" task (task tables 0x8c10a930, 0x8c10ad20): per port, Katana PDS_PERIPHERAL -> the
 *               0x7c byte pad record at 0x8c5452b4 + port*0x7c (buttons, edge states, stick/trigger floats, stick dead zone)
 *   0x8c03c282  per car, per tick: pad record -> car+0x320..0x332 for the six control configurations (profile word
 *               0x8c186044+0x3314 = 0x8c189358) and the racing controller.
 * No libctru dependency: the 3DS key bits are mirrored here so the module builds and is tested on the host. */
#ifndef MSR_INPUT_MAP_H
#define MSR_INPUT_MAP_H

#include <stdint.h>

/* Katana PDD_DGT bits as read from PDS_PERIPHERAL.on (+8) by 0x8c095b7a. */
enum {
    DC_BTN_C = 0x0001, DC_BTN_B = 0x0002, DC_BTN_A = 0x0004, DC_BTN_START = 0x0008,
    DC_BTN_UP = 0x0010, DC_BTN_DOWN = 0x0020, DC_BTN_LEFT = 0x0040, DC_BTN_RIGHT = 0x0080,
    DC_BTN_Z = 0x0100, DC_BTN_Y = 0x0200, DC_BTN_X = 0x0400, DC_BTN_D = 0x0800
};

/* The fields of PDS_PERIPHERAL that the game reads (offsets are those used by 0x8c095b7a). */
typedef struct {
    uint32_t on;      /* +0x08 held buttons (DC_BTN_*) */
    uint16_t r;       /* +0x18 right trigger 0..255 */
    uint16_t l;       /* +0x1a left trigger 0..255 */
    int16_t  x1;      /* +0x1c analogue x, -128..127, right positive */
    int16_t  y1;      /* +0x1e analogue y, -128..127, down positive */
    uint8_t  connected;  /* (+0x30)->word0 bit 0 */
    uint8_t  racingWheel;/* (+0x30)->+0x14 == 'Raci' (product name "Racing Controller") */
} DcPadRaw;

/* The 0x7c byte pad record (0x8c5452b4 + port*0x7c). Only the words the car fetch or the menus read are kept. */
typedef struct {
    int16_t  status;     /* +0x00 1 = connected */
    int16_t  type;       /* +0x02 1 = standard controller, 2 = racing controller */
    float    stickX;     /* +0x04 x1/128, then the dead-zone pass */
    float    stickY;     /* +0x08 y1/128 (no dead-zone pass) */
    int32_t  a, b, x, y; /* +0x0c +0x10 +0x14 +0x18 held (0/1); zeroed while START is held */
    int32_t  start;      /* +0x24 */
    int32_t  up, down, left, right;             /* +0x28 +0x2c +0x30 +0x34 held */
    int32_t  upE, downE, leftE, rightE;         /* +0x38 +0x3c +0x40 +0x44 edge states: 0 off, 3 first tick, 2 held */
    int32_t  navUpE, navDownE, navLeftE, navRightE; /* +0x48..+0x54 d-pad OR stick beyond 64/128 (menus) */
    float    l, r;       /* +0x58 +0x5c trigger/255 */
    int32_t  aE, bE, xE, yE;                    /* +0x60 +0x64 +0x68 +0x6c */
    int32_t  startE;     /* +0x78 */
    int32_t  softReset;  /* 0x8c1ac354 request (A+B+X+Y+START), reported, not acted on here */
} DcPadRecord;

/* The car words 0x8c03c282 writes. Names from the controller screen strings 0x8c0f3684.. (table 0x8c1138b0). */
typedef struct {
    float   steer;       /* car+0x320 right positive, -1..1 */
    float   accel;       /* car+0x324 pedal A (sqrt of the analogue trigger) */
    float   brake;       /* car+0x328 pedal B */
    uint8_t handbrake;   /* car+0x32c */
    uint8_t gearUp;      /* car+0x32d 0/1, or 0/1/2 counter (1 = first tick) for trigger-as-button configurations */
    uint8_t gearDown;    /* car+0x32e "Reverse / Gear Down" */
    uint8_t flags332;    /* car+0x332: 8 view behind, 2/1 camera-horn up/down edge, 0x10/0x20 camera-horn left/right */
} CarControls;

typedef struct {
    uint32_t latch;      /* 0x8c11228c[player]: stick-y edge latch of configurations 3..5 */
} CarFetchState;

#define INPUT_DC_DEAD_ZONE_RETAIL 0.0f  /* 0x8c1147ec: static 0.0, only read (4 loads, no store) */

/* 0x8c095b7a for one port. rec persists between calls (edge states). deadZone = INPUT_DC_DEAD_ZONE_RETAIL for parity. */
void dcPadUpdate(DcPadRecord *rec, const DcPadRaw *raw, float deadZone);

/* 0x8c03c282: mode = control configuration 0..5 (other values write only the defaults), automatic = car+0x2e0,
 * gear = car+0x314. car holds the previous tick's car bytes on entry (gearUp/gearDown counters read them). */
void carControlsFetch(CarControls *car, CarFetchState *st, const DcPadRecord *rec, int mode, int automatic, int gear);

/* ---- 3DS -> virtual Dreamcast pad (port layer; every choice here is a port decision, see README) ---- */
enum {  /* libctru KEY_* values (3ds/services/hid.h) */
    N3DS_KEY_A = 1u<<0, N3DS_KEY_B = 1u<<1, N3DS_KEY_SELECT = 1u<<2, N3DS_KEY_START = 1u<<3,
    N3DS_KEY_DRIGHT = 1u<<4, N3DS_KEY_DLEFT = 1u<<5, N3DS_KEY_DUP = 1u<<6, N3DS_KEY_DDOWN = 1u<<7,
    N3DS_KEY_R = 1u<<8, N3DS_KEY_L = 1u<<9, N3DS_KEY_X = 1u<<10, N3DS_KEY_Y = 1u<<11,
    N3DS_KEY_ZL = 1u<<14, N3DS_KEY_ZR = 1u<<15,
    N3DS_KEY_CSTICK_RIGHT = 1u<<24, N3DS_KEY_CSTICK_LEFT = 1u<<25, N3DS_KEY_CSTICK_UP = 1u<<26, N3DS_KEY_CSTICK_DOWN = 1u<<27
};

typedef struct {
    int deadZone;      /* circle pad raw units treated as centre (hardware rest noise; retail has no software dead zone) */
    int fullScale;     /* circle pad raw value mapped to |x1| = 128 (per-unit calibration from the logger) */
    int faceByPosition;/* 0: 3DS A->DC A (letters match on-screen prompts); 1: by position (3DS B->DC A, A->B, Y->X, X->Y) */
} Input3dsConfig;

#define INPUT3DS_DEFAULT_DEAD_ZONE  12
#define INPUT3DS_DEFAULT_FULL_SCALE 150

void input3dsDefaultConfig(Input3dsConfig *cfg);
/* One axis: 3DS circle pad raw (up/right positive) -> Katana x1 style value -128..127. */
int16_t input3dsAxis(int raw, const Input3dsConfig *cfg);
/* keys = hidKeysHeld(); dx, dy = hidCircleRead(). */
void input3dsToDc(DcPadRaw *out, uint32_t keys, int dx, int dy, const Input3dsConfig *cfg);

#endif
