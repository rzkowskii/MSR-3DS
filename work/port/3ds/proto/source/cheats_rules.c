/* Cheat modes (see cheats_rules.h and qa/evidence/E21-cheats-and-persistence.md). Pure C99. */
#include "cheats_rules.h"
#include "effects_wet.h"
#include "modes_rules.h"
#include <math.h>
#include <string.h>

static const struct {
	const char *code;
	const char *label;
	bool resets;
} kCheats[CHEATS_COUNT] = {
	{"CHALL",  "Skip Car Challenge", false},
	{"AUTO",   "Unlock All",         false},
	{"TOD",    "Time of day",        false},
	{"SILLY",  "Stretch view",       true},
	{"GRASS",  "Green roads",        true},
	{"BUBBLE", "Wobble view",        true},
	{"ADJCAM", "Custom camera",      false},
	{"WIDE",   "Widescreen",         false},
};

void cheatsInit(CheatsState *c)
{
	if (!c) return;
	memset(c, 0, sizeof *c);
	c->baseYScale = CHEATS_PROJ_YSCALE_NTSC;
	c->projYScale = CHEATS_PROJ_YSCALE_NTSC;
	c->adjDist = CHEATS_ADJCAM_DIST_DEFAULT;
	c->adjHeight = CHEATS_ADJCAM_HEIGHT_DEFAULT;
	c->adjRigidity = CHEATS_ADJCAM_RIGID_DEFAULT;
}

int cheatsIdFromCode(const char *code)
{
	if (!code) return -1;
	for (int i = 0; i < CHEATS_COUNT; i++)
		if (!strcmp(kCheats[i].code, code)) return i;
	return -1;
}

const char *cheatsDisplayName(const char *code)
{
	int id = cheatsIdFromCode(code);
	return id >= 0 ? kCheats[id].label : (code ? code : "");
}

bool cheatsResetsAfterRace(CheatId id)
{
	return (unsigned)id < CHEATS_COUNT && kCheats[id].resets;
}

bool cheatsAdjust(CheatsState *c, CheatId id, int dir)
{
	if (!c || (unsigned)id >= CHEATS_COUNT) return false;
	if (id == CHEAT_TOD) {
		int step = dir < 0 ? MR_TOD_MAX : 1;
		c->todHour = (c->todHour + step) % (MR_TOD_MAX + 1);
		c->enabled[CHEAT_TOD] = c->todHour != 0;
		return true;
	}
	c->enabled[id] = !c->enabled[id];
	return true;
}

void cheatsResetAfterRace(CheatsState *c)
{
	if (!c) return;
	for (int i = 0; i < CHEATS_COUNT; i++)
		if (kCheats[i].resets) c->enabled[i] = false;
	c->baseYScale = CHEATS_PROJ_YSCALE_NTSC;
	c->projYScale = CHEATS_PROJ_YSCALE_NTSC;
	c->bubblePhaseDeg = 0.0f;
}

float cheatsRaceLoad(CheatsState *c, bool multiplayer, bool mpWide)
{
	float y = CHEATS_PROJ_YSCALE_NTSC;
	if (!c) return y;
	if (c->enabled[CHEAT_SILLY]) y = CHEATS_PROJ_YSCALE_SILLY;
	if ((c->enabled[CHEAT_WIDE] && !multiplayer) || (mpWide && multiplayer))
		y = y * CHEATS_PROJ_YSCALE_WIDE_MUL;
	c->baseYScale = y;
	c->projYScale = y;
	c->bubblePhaseDeg = 0.0f;
	return y;
}

float cheatsRaceFrame(CheatsState *c, bool paused)
{
	if (!c) return CHEATS_PROJ_YSCALE_NTSC;
	if (!c->enabled[CHEAT_BUBBLE] || paused) return c->projYScale;
	c->projYScale = c->baseYScale + CHEATS_BUBBLE_AMP * sinf(c->bubblePhaseDeg / CHEATS_BUBBLE_RAD_DIV);
	c->bubblePhaseDeg += CHEATS_BUBBLE_STEP_DEG;
	if (c->bubblePhaseDeg > 360.0f) c->bubblePhaseDeg -= 360.0f;
	return c->projYScale;
}

size_t cheatsGrassCorners(const float *position, uint8_t *rgba, size_t corners, bool night)
{
	if (!position || !rgba) return 0;
	const uint8_t green = night ? 0x40u : 0x80u;   /* 0x8c112418: 0xFF008000 day, 0xFF004000 night */
	size_t rewritten = 0;
	for (size_t first = 0; first + 3 <= corners; first += 3) {
		const float *p = position + 3 * first;
		if (!(wetRoadNormalY(p, p + 3, p + 6) > 0.7f)) continue;
		for (unsigned k = 0; k < 3; k++) {
			uint8_t *col = rgba + 4 * (first + k);
			col[0] = 0u;
			col[1] = green;
			col[2] = 0u;
			col[3] = 0xffu;
			rewritten++;
		}
	}
	return rewritten;
}

static float clampStep(float v, int dir, float lo, float hi)
{
	/* Quantize to tenths to avoid float drift across repeated 0.1 steps. */
	int tenths = (int)lroundf(v * 10.0f) + (dir < 0 ? -1 : dir > 0 ? 1 : 0);
	int loT = (int)lroundf(lo * 10.0f);
	int hiT = (int)lroundf(hi * 10.0f);
	if (tenths < loT) tenths = loT;
	if (tenths > hiT) tenths = hiT;
	return (float)tenths / 10.0f;
}

bool cheatsAdjCamStep(CheatsState *c, int which, int dir)
{
	if (!c || !dir) return false;
	float before;
	if (which == 0) {
		before = c->adjDist;
		c->adjDist = clampStep(c->adjDist, dir, CHEATS_ADJCAM_DIST_MIN, CHEATS_ADJCAM_DIST_MAX);
		return c->adjDist != before;
	}
	if (which == 1) {
		before = c->adjHeight;
		c->adjHeight = clampStep(c->adjHeight, dir, CHEATS_ADJCAM_HEIGHT_MIN, CHEATS_ADJCAM_HEIGHT_MAX);
		return c->adjHeight != before;
	}
	if (which == 2) {
		before = c->adjRigidity;
		c->adjRigidity = clampStep(c->adjRigidity, dir, CHEATS_ADJCAM_RIGID_MIN, CHEATS_ADJCAM_RIGID_MAX);
		return c->adjRigidity != before;
	}
	return false;
}

void cheatsAdjCamApply(const CheatsState *c, CamChase *chase)
{
	if (!c || !chase) return;
	chase->presets[5].eye[0] = 0.0f;
	chase->presets[5].eye[1] = c->adjHeight;
	chase->presets[5].eye[2] = c->adjDist;
	chase->blendAlt[0] = c->adjRigidity;
	chase->blendAlt[1] = c->adjRigidity;
	chase->blendAlt[2] = c->adjRigidity;
}

void cheatsApplyAuto(SavesProfile *p, const SavesUnlockContext *u, bool on, float realKudos)
{
	if (!p || !u) return;
	SavesUnlockContext uc = *u;
	uc.cheat = on;
	savesApplyUnlocks(p, &uc, on ? SAVES_CHEAT_KUDOS : realKudos);
}

void cheatsClearAutoOnLoad(SavesProfile *p, int raceCount, int groupCount)
{
	if (!p) return;
	int rn = raceCount < SAVES_RACES ? raceCount : SAVES_RACES;
	for (int i = 0; i < rn; i++) {
		uint8_t *f = p->data + SAVES_OFF_RACES + 16u * (size_t)i;
		if ((*f & 0x80u) && !(*f & 2u)) *f = 0;
	}
	int gn = groupCount < SAVES_GROUPS ? groupCount : SAVES_GROUPS;
	for (int g = 0; g < gn; g++) {
		size_t o = SAVES_OFF_GROUP_FLAGS + 4u * (size_t)g;
		if (savesGetU32(p, o) & 0x80u) savesSetU32(p, o, 0);
	}
}
