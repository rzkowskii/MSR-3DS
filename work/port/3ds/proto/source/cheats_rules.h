#ifndef MSR_CHEATS_RULES_H
#define MSR_CHEATS_RULES_H
/* Cheat modes (queue G5, qa/evidence/E21-cheats-and-persistence.md).
 * Pure C99, no 3DS dependency. All 8 cheats from master table 0x8c53aa58
 * (registered in 0x8c05f7d4):
 *   0 CHALL   (0x8c1ac1f8, reset 0): skip Car Challenge race (0x8c052594)
 *   1 AUTO    (0x8c1ac1f4, reset 0): open all callback (0x8c05cad4)
 *   2 TOD     (0x8c1ac1fc, reset 0): forced time of day 0..24 (0x8c011cfc)
 *   3 SILLY   (0x8c1ac384, reset 1): g_ProjYScale = 4.0f (0x8c012b60)
 *   4 GRASS   (0x8c1ac38c, reset 1): upward city tris green (0x8c04cf28, 1)
 *   5 BUBBLE  (0x8c1ac394, reset 1): sinusoidal g_ProjYScale wobble (0x8c01cc50)
 *   6 ADJCAM  (0x8c1ac398, reset 0): unlocks Camera 5 + Distance/Height/Rigidity
 *   7 WIDE    (0x8c1ac390, reset 0): g_ProjYScale *= 1.31f (0x8c012b80)
 *
 * Persistence (E21 sec 3): ONLY P+0x32a8..P+0x32b7 unlock bytes are saved in
 * MSRSINGL.SAV. Toggle state and ADJCAM parameters live in session RAM only.
 * On return to frontend (0x8c05f868), reset=1 entries (SILLY, GRASS, BUBBLE)
 * reset to OFF and g_ProjYScale restores to 0.9f (0x8c059828). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "camera.h"
#include "saves_profile.h"
#include "saves_unlock.h"

#define CHEATS_COUNT 8

typedef enum {
	CHEAT_CHALL = 0,
	CHEAT_AUTO = 1,
	CHEAT_TOD = 2,
	CHEAT_SILLY = 3,
	CHEAT_GRASS = 4,
	CHEAT_BUBBLE = 5,
	CHEAT_ADJCAM = 6,
	CHEAT_WIDE = 7
} CheatId;

#define CHEATS_PROJ_YSCALE_NTSC 0.9f
#define CHEATS_PROJ_YSCALE_SILLY 4.0f
#define CHEATS_PROJ_YSCALE_WIDE_MUL 1.31f
#define CHEATS_BUBBLE_AMP 0.5f
#define CHEATS_BUBBLE_STEP_DEG 10.0f
#define CHEATS_BUBBLE_RAD_DIV 57.29578f

#define CHEATS_ADJCAM_DIST_DEFAULT 6.0f
#define CHEATS_ADJCAM_DIST_MIN 3.0f
#define CHEATS_ADJCAM_DIST_MAX 8.0f
#define CHEATS_ADJCAM_HEIGHT_DEFAULT 3.0f
#define CHEATS_ADJCAM_HEIGHT_MIN 1.2f
#define CHEATS_ADJCAM_HEIGHT_MAX 4.0f
#define CHEATS_ADJCAM_RIGID_DEFAULT 0.8f
#define CHEATS_ADJCAM_RIGID_MIN 0.5f
#define CHEATS_ADJCAM_RIGID_MAX 0.9f
#define CHEATS_ADJCAM_STEP 0.1f

typedef struct {
	bool enabled[CHEATS_COUNT];  /* binary toggles; for CHEAT_TOD, todHour != 0 */
	int todHour;                 /* 0 = Real, 1..24 = hour at :30 (0x8c1ac1fc) */
	float baseYScale;            /* 0x8c10a040 snapshot after SILLY & WIDE */
	float projYScale;            /* 0x8c10a01c current vertical projection scale */
	float bubblePhaseDeg;        /* 0..360 deg, +10/frame when BUBBLE active */
	float adjDist;               /* 0x8c114580 Camera 5 eye Z [3.0, 8.0] */
	float adjHeight;             /* 0x8c11457c Camera 5 eye Y [1.2, 4.0] */
	float adjRigidity;           /* 0x8c114370..78 blendAlt [0.5, 0.9] */
} CheatsState;

/* Initialize session cheat state to retail boot defaults (all OFF, NTSC 0.9f, ADJCAM defaults). */
void cheatsInit(CheatsState *c);

/* Map master table code ("CHALL".."WIDE") to CheatId, or -1 if unknown. */
int cheatsIdFromCode(const char *code);
/* Neutral port display name for a cheat code (no verbatim retail UI strings). */
const char *cheatsDisplayName(const char *code);
/* True for reset=1 entries (SILLY, GRASS, BUBBLE) cleared by 0x8c05f868 on frontend return. */
bool cheatsResetsAfterRace(CheatId id);

/* Adjust cheat value from menu input (dir = -1 left, +1 right/select). Returns true if changed. */
bool cheatsAdjust(CheatsState *c, CheatId id, int dir);

/* 0x8c05f868 + 0x8c059828: reset transient cheats (SILLY, GRASS, BUBBLE) and restore yScale = 0.9f. */
void cheatsResetAfterRace(CheatsState *c);

/* 0x8c012b60..0x8c012ba2: apply SILLY then WIDE at race load and snapshot baseYScale for BUBBLE. */
float cheatsRaceLoad(CheatsState *c, bool multiplayer, bool mpWide);

/* 0x8c01cc50..0x8c01cc94: advance BUBBLE phase on unpaused render frames and return current projYScale. */
float cheatsRaceFrame(CheatsState *c, bool paused);

/* 0x8c04cf28(..., 1): GRASS cheat city vertex recoloring pass. Upward-facing triangles
 * (normal.y > 0.7f) overwrite corner RGB to (0, 128, 0, 255) day or (0, 64, 0, 255) night.
 * Returns number of corners rewritten. */
size_t cheatsGrassCorners(const float *position, uint8_t *rgba, size_t corners, bool night);

/* 0x8c08246c: step ADJCAM Distance (which=0), Height (which=1), or Rigidity (which=2) by dir * 0.1f,
 * clamped to retail bounds. Returns true if changed. */
bool cheatsAdjCamStep(CheatsState *c, int which, int dir);
/* Apply ADJCAM parameters to Camera 5 preset (eye Y/Z) and blendAlt[0..2]. */
void cheatsAdjCamApply(const CheatsState *c, CamChase *chase);

/* 0x8c05cad4: AUTO cheat toggle callback on the live profile. */
void cheatsApplyAuto(SavesProfile *p, const SavesUnlockContext *u, bool on, float realKudos);
/* 0x8c019284 / 0x8c05993a: clear 0x80-only cheat race flags and 0x80 cheat groups on profile load. */
void cheatsClearAutoOnLoad(SavesProfile *p, int raceCount, int groupCount);

#endif
