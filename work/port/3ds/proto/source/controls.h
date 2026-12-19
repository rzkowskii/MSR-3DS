/* controls.h: 3DS control map for the hardware playtest (step UX1). Pure C, no libctru (host-tested: tools/test_ux1.c).
 *
 * ORIGINAL (Dreamcast, MSR.BIN USA Rev A; lanes/3.6/notes/DECODE.md, oracle-verified 600/600 + 400/400):
 *   pad task 0x8c095b7a reads the stick as x1/128 and the triggers as value/255; car fetch 0x8c03c282 has six control
 *   configurations. Configuration 0 (first on the controller screen 0x8c113940, strings 0x8c1138b0):
 *     analogue stick  steer            R trigger  accelerate (sqrt of the trigger)      L trigger  brake
 *     A               handbrake        B          gear up                               X          reverse / gear down
 *     Y               view behind      D-pad      camera / horn                         START      pause
 *   Dead zone: NONE in retail (0x8c1147ec is a static 0.0, never written). Response: LINEAR, full left -1.0, full right
 *   0.9921875 (127/128), then the 8-bit quantisation 0x8c0115fc. Configurations 3..5 give digital +-1.0 steering.
 *   The original HAS a handbrake (car+0x32c), so Y is the handbrake here (look back stays on the original's Y only in
 *   configuration 0; on the 3DS it is folded into the C-stick: push down = look back).
 *
 * 3DS PORT MAP, the optional layout 0 (port decisions; New 2DS XL has ZL/ZR and the C-stick):
 *   Circle Pad   analogue steer: linear like retail; only the port's hardware rest-noise dead zone (12 raw) and the
 *                full-scale calibration (150 raw) from lane 3.6 input3dsAxis, then clamped to -1 .. 127/128
 *   D-pad L/R    digital steer +-1.0 (as configurations 3..5); D-pad = menu navigation in menus
 *   A / ZR       accelerate          B / ZL   brake   (ZR / ZL accelerate and brake in the Classic layouts too)
 *   Hold L       reverse in automatic (drives automatically once in gear -1, as 0x8c03c282)
 *   R / L        gear up / gear down (manual only; automatic is the default, SavesSettings.transmission 0)
 *   X            change camera       Y        handbrake (car+0x32c)
 *   START        pause menu          SELECT   tap: toggle the bottom-screen page; hold 1 s: debug console
 *   C-stick      look around / camera orbit (yaw, pitch -1..1); C-stick down past half = look back
 * Manual shifts are queued separately from held driving inputs. */
#ifndef MSR_CONTROLS_H
#define MSR_CONTROLS_H

#include <stdbool.h>
#include <stdint.h>

/* libctru KEY_* bit values (3ds/services/hid.h), mirrored for the host build. */
enum {
    CTL_KEY_A = 1u<<0, CTL_KEY_B = 1u<<1, CTL_KEY_SELECT = 1u<<2, CTL_KEY_START = 1u<<3,
    CTL_KEY_DRIGHT = 1u<<4, CTL_KEY_DLEFT = 1u<<5, CTL_KEY_DUP = 1u<<6, CTL_KEY_DDOWN = 1u<<7,
    CTL_KEY_R = 1u<<8, CTL_KEY_L = 1u<<9, CTL_KEY_X = 1u<<10, CTL_KEY_Y = 1u<<11,
    CTL_KEY_ZL = 1u<<14, CTL_KEY_ZR = 1u<<15, CTL_KEY_TOUCH = 1u<<20,
    CTL_KEY_CSTICK_RIGHT = 1u<<24, CTL_KEY_CSTICK_LEFT = 1u<<25, CTL_KEY_CSTICK_UP = 1u<<26, CTL_KEY_CSTICK_DOWN = 1u<<27
};

#define CTL_SELECT_HOLD_FRAMES 60   /* 1 s of display refreshes */
#define CTL_CSTICK_FULL 146         /* raw C-stick magnitude treated as full deflection (port guess, like the circle pad) */
#define CTL_CSTICK_DEAD 15
#define CTL_PEDAL_RAMP_FRAMES 6     /* about 0.1 s at 60 Hz to full trigger travel; release is twice as fast */
#define CTL_STEER_RIGHT_MAX (127.0f/128.0f)
/* SavesSettings.reserved[CTL_SETTINGS_SOUND_BYTE]: port sound toggle (UX1). The 32-byte M3DS settings trailer is
 * port-owned (saves_vms.c), so this does not touch the retail VMS image.
 *   bit 0 = sound on, bit 1 = the player has chosen (explicit). A fresh profile is all zeros = unchosen, which means
 *   the build default: ON for the console build (MSR_HW_BUILD), OFF elsewhere. Older saves with bit 0 set keep sound
 *   on; older saves with both bits clear read as unchosen (the toggle was console-only and defaulted off, so an old
 *   explicit "off" cannot be told from "never touched"; the player can switch it off again once). */
#define CTL_SETTINGS_SOUND_BYTE 0
#define CTL_SETTINGS_LAYOUT_BYTE 9 /* see ctlLayoutFromByte. Bytes 1..8 hold vehicle identity. */
/* Layouts: 0 = the port's "3DS" map, 1..6 = the original's configurations 0..5 ("Classic"). A new profile of the
 * original uses configuration 0 (word 0x8c189358, qa/evidence/E12-steering-padmap-mirror.md), so the port's default
 * is Classic 1: accelerate and brake on R and L, where the Dreamcast triggers are (docs/DECISIONS.md D2).
 * Stored byte: 0 = never chosen (the default), 1..6 = Classic 1..6, 7 = 3DS. Before 7 Dec 2026 a stored 0 meant 3DS;
 * such a save cannot be told from an untouched one and now reads as the default. */
#define CTL_LAYOUT_DEFAULT 1
#define CTL_LAYOUT_BYTE_3DS 7
#define CTL_SOUND_ON_BIT 1u
#define CTL_SOUND_CHOSEN_BIT 2u
#ifndef CTL_SOUND_DEFAULT_ON
#ifdef MSR_HW_BUILD
#define CTL_SOUND_DEFAULT_ON 1
#else
#define CTL_SOUND_DEFAULT_ON 0
#endif
#endif
static inline int ctlSoundFromByte(unsigned char b)
{
	return (b & CTL_SOUND_CHOSEN_BIT) ? (b & CTL_SOUND_ON_BIT) != 0 : ((b & CTL_SOUND_ON_BIT) != 0 || CTL_SOUND_DEFAULT_ON);
}
static inline unsigned char ctlSoundToByte(unsigned char old, int on)
{
	return (unsigned char)((old & ~(CTL_SOUND_ON_BIT | CTL_SOUND_CHOSEN_BIT)) | CTL_SOUND_CHOSEN_BIT | (on ? CTL_SOUND_ON_BIT : 0u));
}

static inline uint8_t ctlLayoutFromByte(uint8_t b)
{
	return b == CTL_LAYOUT_BYTE_3DS ? 0 : b >= 1 && b <= 6 ? b : CTL_LAYOUT_DEFAULT;
}
static inline uint8_t ctlLayoutToByte(uint8_t layout)
{
	return layout == 0 ? CTL_LAYOUT_BYTE_3DS : layout <= 6 ? layout : 0;
}

typedef struct {
    int deadZone, fullScale;  /* circle pad, raw units (lane 3.6 defaults 12 / 150) */
    bool manual;              /* false: automatic gearbox (default) */
    uint8_t layout;           /* 0 = 3DS, 1..6 = Dreamcast-based presets (CTL_LAYOUT_DEFAULT). */
    int rampFrames;           /* digital pedal -> simulated trigger pull: display refreshes to full travel (0 = instant). Port tuning, not an original constant */
    unsigned sampleVblanks;   /* one per display refresh, two for an input sample at 30 fps */
} ControlsConfig;

typedef struct {
    unsigned selectFrames;    /* SELECT held, in display refreshes */
    bool selectLong;          /* the current hold already fired the long action */
    uint8_t cameraStickLatch; /* Classic 4..6: stick directions already used (1 down, 2 up) */
    float accelTrig, brakeTrig; /* simulated trigger travel 0..1 (see ControlsConfig.rampFrames) */
} ControlsState;

typedef struct {
    float steer;              /* -1 .. 127/128, right positive: the original's car+0x320 sign */
    float pedal;              /* signed pedal for scripted driving and inspection, with accelerator priority */
    float accel, brake;       /* both pedals, 0/1 (retail carries both) */
    bool handbrake, reverse;  /* held driving controls */
    bool gearUp, gearDown;    /* edges, manual only */
    bool camera, pause;       /* edges */
    int viewStep;             /* As the original (E12): +1 a view farther out, -1 closer. Classic 1..3 d-pad down/up, Classic 4..6 stick down/up */
    bool pageToggle;          /* SELECT released before 1 s */
    bool debugToggle;         /* SELECT held 1 s (fires once per hold) */
    float lookYaw, lookPitch; /* C-stick, -1..1 each */
    bool lookBack;
} ControlsFrame;

/* ControlsFrame.steer -> the Race.yaw convention main.c and the drivers use, where positive increases yaw: a LEFT turn
 * (yaw 0 faces +z, and the car's right, forward x up, is -x). 0 - x keeps a centred stick at +0. */
static inline float controlsRaceSteer(float padSteer) { return 0.0f - padSteer; }

/* 0x8c03c282 (E12): in automatic mode, holding the reverse button while already in reverse gear (-1)
 * forces full throttle (1.0) so the player backs up without holding accelerate too. */
static inline bool controlsReverseAccelerates(const ControlsConfig *cfg, const ControlsFrame *f, int gear)
{
    return cfg && f && !cfg->manual && f->reverse && gear == -1;
}

void controlsDefaultConfig(ControlsConfig *cfg);
/* One loop frame. held/down = hidKeysHeld/hidKeysDown; cpad = hidCircleRead; cstick = analogue C-stick if read (irrst), else pass 0,0 and the
 * digital KEY_CSTICK_* bits in `held` (New 3DS HID reports them) give full deflection. */
void controlsUpdate(ControlsFrame *out, ControlsState *st, const ControlsConfig *cfg, uint32_t held, uint32_t down,
                    int cpadX, int cpadY, int cstickX, int cstickY);
/* Circle pad x raw -> steer, exactly the race path (exported for the tests). */
float controlsSteerFromPad(int rawX, const ControlsConfig *cfg);

#endif
