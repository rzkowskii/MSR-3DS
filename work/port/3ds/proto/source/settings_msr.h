/* The original's settings block, in place inside the single-player save image
 * (offsets = RAM - 0x8c186044). Offsets, values and new-profile values:
 * qa/evidence/F4-language-settings.md; tools/check_f4_lang.py re-reads them from the
 * original's own settings pages. Header only, so that every build that links the
 * profile code gets it without a new object.
 *
 * Not covered: the three message texts the player can rewrite (17 bytes each at +0xec,
 * +0xfd, +0x10e; 0x8c018ce8 copies their new-profile literals from 0x8c0effa0/ac/b8,
 * left blank here because they are disc data), and the multiplayer-only in-game map and
 * wide screen words (they are in the multiplayer file). */
#ifndef MSR_SETTINGS_H
#define MSR_SETTINGS_H
#include "saves_profile.h"
#include "saves_vms.h"

/* X(name, offset, lowest, highest, step, new-profile value) */
#define MSR_SETTINGS_FIELDS(X)                                   \
	X(soundStereo,    0x178,  0,   1,   1,   1)  /* console flash (0x8c06bb4c); audio_settings.c */ \
	X(frontendMusic,  0x17c,  0,   1,   1,   1)                  \
	X(volCd,          0x180,  0,   100, 10,  70)                 \
	X(volDemoMusic,   0x188,  0,   100, 10,  100)                \
	X(volSfx,         0x190,  0,   100, 10,  100)                \
	X(volEngine,      0x198,  0,   100, 10,  100)                \
	X(volPlayerCar,   0x1a0,  0,   100, 10,  100)                \
	X(volOtherCars,   0x1a8,  0,   100, 10,  100)                \
	X(volAmbient,     0x1b0,  0,   100, 10,  100)                \
	X(volEvent,       0x1b8,  0,   100, 10,  100)                \
	X(volMenu,        0x1c0,  0,   100, 10,  100)                \
	X(lastCamera,     0x3e8,  0,   4,   1,   2)                  \
	X(defaultCamera,  0x3ec,  -1,  4,   1,   2)  /* -1 last used */ \
	X(centreX,        0x3294, -42, 70,  1,   13) /* TV centring (step 2 in UI, 0x8c05cca0/d4) */ \
	X(centreY,        0x3298, -14, 32,  1,   0)  /* TV centring (step 2 in UI, 0x8c05cd42/76) */ \
	X(miles,          0x3308, 0,   1,   1,   1)                  \
	X(ghostCar,       0x330c, 0,   1,   1,   1)                  \
	X(controls,       0x3314, 0,   5,   1,   0)  /* type A..F */    \
	X(vibration,      0x3318, 0,   1,   1,   1)                  \
	X(ghostSeeThrough,0x331c, 0,   1,   1,   0)                  \
	X(scaleMap,       0x3320, 0,   1,   1,   0)                  \
	X(tyreSmoke,      0x3324, 0,   1,   1,   1)                  \
	X(vmuSounds,      0x332c, 0,   1,   1,   1)                  \
	X(flythroughOff,  0x3330, 0,   1,   1,   0)  /* stored 1 = off */ \
	X(mirrorLowDetail,0x3334, 0,   1,   1,   0)                  \
	X(mirror,         0x3338, 0,   1,   1,   0)

typedef struct {
#define MSR_X(n, o, lo, hi, st, def) int32_t n;
	MSR_SETTINGS_FIELDS(MSR_X)
#undef MSR_X
} MsrSettings;

static inline void msrSettingsDefault(MsrSettings *s)
{
#define MSR_X(n, o, lo, hi, st, def) s->n = (def);
	MSR_SETTINGS_FIELDS(MSR_X)
#undef MSR_X
}

/* False for the all-zero block that port profiles made before this module carry. lastCamera (0x3e8) does not count: the
 * race wrote it alone into such a block (12 Dec console log, F13), which made every other word read as a real zero (stereo
 * off, menu music off, five volumes 0). A block that holds only that word is absent, and reads as new-profile. A real
 * block cannot look like that: the original's own new-profile values are vibration, miles, ghost car, tyre smoke, VMU
 * sounds and a centre of 13, and the page would have to be set to all-off with every volume at 0. */
static inline bool msrSettingsPresent(const SavesProfile *p)
{
	uint32_t any = 0;
#define MSR_X(n, o, lo, hi, st, def) any |= (o) == 0x3e8 ? 0u : savesGetU32(p, (o));
	MSR_SETTINGS_FIELDS(MSR_X)
#undef MSR_X
	return any != 0;
}

/* An absent block, or a value the original's page cannot produce, reads as new-profile. */
static inline void msrSettingsRead(const SavesProfile *p, MsrSettings *s)
{
	msrSettingsDefault(s);
	if (!msrSettingsPresent(p)) {   /* the camera the race wrote into an absent block is kept */
		const int32_t cam = savesGetI32(p, 0x3e8);
		if (cam > 0 && cam <= 4) s->lastCamera = cam;   /* 0 is an empty word */
		return;
	}
#define MSR_X(n, o, lo, hi, st, def) \
	do { int32_t v = savesGetI32(p, (o)); if (v >= (lo) && v <= (hi)) s->n = v; } while (0);
	MSR_SETTINGS_FIELDS(MSR_X)
#undef MSR_X
}

static inline void msrSettingsWrite(SavesProfile *p, const MsrSettings *s)
{
#define MSR_X(n, o, lo, hi, st, def) savesSetI32(p, (o), s->n);
	MSR_SETTINGS_FIELDS(MSR_X)
#undef MSR_X
}

/* The player's home time zone (D28). The original keeps it in session RAM only (0x8c1a4110, qa/evidence/E22 section 3), so
 * its save has no word for it; the port keeps one in 0x333c, the gap between the mirror word (0x3338) and the attack
 * splits (0x3340). No code of MSR.BIN names 0x8c189380 as a literal, and a retail save leaves it 0. Stored as zone + 100,
 * so 0 means "not chosen" (the home city's default applies) and any word outside 89..112 is read the same way. */
#define MSR_HOME_GMT_OFF 0x333cu
static inline bool msrSettingsHomeGmt(const SavesProfile *p, int *gmt)
{
	const int32_t v = savesGetI32(p, MSR_HOME_GMT_OFF);
	if (v < 100 - 12 || v > 100 + 14) return false;
	if (gmt) *gmt = (int)(v - 100);
	return true;
}

static inline void msrSettingsSetHomeGmt(SavesProfile *p, int gmt)
{
	if (gmt < -12) gmt = -12;
	if (gmt > 14) gmt = 14;
	savesSetI32(p, MSR_HOME_GMT_OFF, 100 + gmt);
}

/* The block of a new profile. */
static inline void msrSettingsInit(SavesProfile *p)
{
	MsrSettings s;
	msrSettingsDefault(&s);
	msrSettingsWrite(p, &s);
}

/* The camera the player ended a race in. Writes the new-profile block first when the profile has none, so that this one
 * word never makes an otherwise empty block look real. */
static inline void msrSettingsSetLastCamera(SavesProfile *p, int view)
{
	MsrSettings s;
	msrSettingsRead(p, &s);   /* defaults when absent */
	s.lastCamera = view >= 0 && view <= 4 ? view : s.lastCamera;
	msrSettingsWrite(p, &s);
}

/* The port's own settings that have an original word. A word is changed only when the
 * port's choice no longer matches it, so an imported value the port's coarser menu cannot
 * show (an in-car camera, a volume the port left alone) survives.
 * Port layout 0 is the 3DS layout, which the original has no value for. */
static inline void msrSettingsFromPort(SavesProfile *p, const SavesSettings *port, int layout)
{
	MsrSettings s;
	msrSettingsRead(p, &s);
	s.miles = port->units != 1;
	if ((s.defaultCamera == 4) != (port->defaultCamera == 1)) s.defaultCamera = port->defaultCamera == 1 ? 4 : 2;
	if (port->musicVolume <= 10 && s.volCd / 10 != port->musicVolume) s.volCd = port->musicVolume * 10;
	if (port->sfxVolume <= 10 && s.volSfx / 10 != port->sfxVolume) s.volSfx = port->sfxVolume * 10;
	if (port->engineVolume <= 10 && s.volEngine / 10 != port->engineVolume) s.volEngine = port->engineVolume * 10;
	if (layout >= 1 && layout <= 6) s.controls = layout - 1;
	msrSettingsWrite(p, &s);
}

/* For a Dreamcast save imported without the port's trailer. */
static inline void msrSettingsToPort(const SavesProfile *p, SavesSettings *port, uint8_t *layout)
{
	if (!msrSettingsPresent(p)) return;
	MsrSettings s;
	msrSettingsRead(p, &s);
	port->units = s.miles ? 0 : 1;
	port->defaultCamera = s.defaultCamera == 4;
	port->musicVolume = (uint8_t)(s.volCd / 10);
	port->sfxVolume = (uint8_t)(s.volSfx / 10);
	port->engineVolume = (uint8_t)(s.volEngine / 10);
	if (layout) *layout = (uint8_t)(s.controls + 1);
}

static inline bool msrSettingsFlythroughOff(const SavesProfile *p)
{
	MsrSettings s;
	msrSettingsRead(p, &s);
	return s.flythroughOff != 0;
}

static inline bool msrSettingsTyreSmoke(const SavesProfile *p)
{
	MsrSettings s;
	msrSettingsRead(p, &s);
	return s.tyreSmoke != 0;
}

static inline bool msrSettingsGhostCar(const SavesProfile *p)
{
	MsrSettings s;
	msrSettingsRead(p, &s);
	return s.ghostCar != 0;
}

static inline bool msrSettingsGhostSeeThrough(const SavesProfile *p)
{
	MsrSettings s;
	msrSettingsRead(p, &s);
	return s.ghostSeeThrough != 0;
}
#endif
