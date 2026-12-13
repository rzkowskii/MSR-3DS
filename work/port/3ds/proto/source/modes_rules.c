#include "modes_rules.h"
#include <stdio.h>

const char *mrWeatherName(int32_t sel)
{
	static const char *const names[] = {"Random", "Clear", "Wet", "Drizzle", "Raining", "Heavy Rain",
	                                    "Downpour", "Misty", "Foggy"};
	return sel >= MR_WEATHER_RANDOM && sel <= MR_WEATHER_MAX ? names[sel + 1] : "?";
}

void mrTimeOfDayName(int32_t hour, char *out, int capacity)
{
	if (hour <= 0 || hour > MR_TOD_MAX) snprintf(out, (size_t)capacity, "Real");
	else if (hour == 12) snprintf(out, (size_t)capacity, "Midday");
	else if (hour == 24) snprintf(out, (size_t)capacity, "Midnight");
	else snprintf(out, (size_t)capacity, "%d%s", (int)(hour % 12), hour < 12 ? "AM" : "PM");
}

void mrQuickWeather(int32_t sel, uint32_t *state, int32_t *rain, int32_t *fog)
{
	int32_t draw = 0;
	if (sel == MR_WEATHER_RANDOM) {
		*state = *state * 0x41c64e6du + 0x3039u;
		draw = (int32_t)((*state >> 16) & 0x7fffu) % 10;
	}
	mrWeatherSplit(sel, draw, rain, fog);
}

void mrWeatherSplit(int32_t weatherSel, int32_t randomDraw, int32_t *a, int32_t *b)
{
	int32_t v = weatherSel;
	if (v == -1)
		v = randomDraw < 2 ? 0 : randomDraw - 2;
	if (v < 6) { *a = v; *b = 0; }
	else { *a = 0; *b = v - 5; }
}

void mrQuickRaceBuild(const MrQuickIn *in, const MrQuickTables *t, MrQuickOut *out)
{
	int n = 0;
	out->circuitId = t->circuitIdByIndex[in->circuitSel];
	out->laps = in->laps;
	out->flag2 = 1;
	for (int i = 0; i < MR_QR_SLOTS; i++) {
		out->oppCar[i] = 0; out->oppSkin[i] = 0;
		if (in->slotDriver[i] != -1) {
			out->oppCar[n] = t->carOf(t->ctx, in->slotDriver[i]);
			out->oppSkin[n] = t->skinOf(t->ctx, in->slotDriver[i], in->slotColour[i]);
			n++;
		}
	}
	out->oppCount = (uint8_t)n;
	out->mode = n == 1 ? 3 : 5;
	mrWeatherSplit(in->weatherSel, in->randomDraw, &out->weatherA, &out->weatherB);
}

bool mrTimeAttackLaunch(int item, MrTimeAttackLaunch *out)
{
	out->needsGhostFile = false;
	if (item == 0) { out->mode18611c = 2; out->kind186120 = 5; return true; }
	if (item == 1) { out->mode18611c = 2; out->kind186120 = 6; out->needsGhostFile = true; return true; }
	return false;
}

static const char *const kSingle[MR_MP_SINGLE_COUNT] = {
	"Head To Head", "Time Attack", "Ghost Attack", "First To Split", "Split Match Play", "Match Play", "Pursuit"};
static const char *const kSeries[MR_MP_SERIES_COUNT] = {"Best Of...", "World Tour", "Knock Out", "Winner Stays On"};
const char *mrMpSingleName(int i) { return i >= 0 && i < MR_MP_SINGLE_COUNT ? kSingle[i] : 0; }
const char *mrMpSeriesName(int i) { return i >= 0 && i < MR_MP_SERIES_COUNT ? kSeries[i] : 0; }
bool mrMpSingleEnabled(int n) { return n >= 2; }
bool mrMpSeriesEnabled(int i, int n)
{
	static const int minDrivers[MR_MP_SERIES_COUNT] = {2, 2, 4, 3};
	return i >= 0 && i < MR_MP_SERIES_COUNT && n >= minDrivers[i];
}
int mrMpChampionshipRounds(int32_t r) { return r < 3 ? 3 : r > 0x20 ? 0x20 : (int)r; }
int mrMpChampionshipTotalRaces(int a, int b) { return a * b; }

void mrSplitHudAnchor(int s, int p, int *x, int *y)
{
	if (s == MR_SPLIT_NONE) { *x = 0x140; *y = 0x80; }
	else if (s == MR_SPLIT_HORIZONTAL) { *x = 0x140; *y = p * 0xf0 + 0x40; }
	else { *x = p * 0x140 + 0xa0; *y = 0x80; }
}

void mrSplitRect3ds(int s, int p, int w, int h, int *x, int *y, int *rw, int *rh)
{
	*x = 0; *y = 0; *rw = w; *rh = h;
	if (s == MR_SPLIT_HORIZONTAL) { *rh = h / 2; *y = p ? h / 2 : 0; }
	else if (s == MR_SPLIT_VERTICAL) { *rw = w / 2; *x = p ? w / 2 : 0; }
}

int mrRumbleStep(bool enabled, const MrRumbleIn *in, int32_t *active)
{
	if (in->flag3f40 == 0 && in->flag3f3c == 0 && in->flag53b380 == 0 && enabled) {
		if (in->car344 == 0 || in->car418 != 1) { *active = 0; return 0; }
		if (*active == 0) { *active = 1; return 1; }
	}
	return 0;
}

static int32_t clampI(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static int32_t forceOdd(int32_t v) { return (v & 1) == 0 ? v + 1 : v; }   /* (v & 1) == 0 -> v + 1, also for negatives */

bool mrMpSetup(int gameType, const MrMpCfg *c, int drivers, MrMpSetup *o)
{
	o->gameType = gameType; o->target = 0; o->aux = 1; o->flag3f58 = -1; o->timersSet = false;
	switch (gameType) {
	case MR_GT_HEAD_TO_HEAD: o->target = clampI(c->headToHead, 1, 0x20); o->flag3f58 = 0; return true;
	case MR_GT_TIME_ATTACK: o->target = clampI(c->timeAttack, 0, 0x20); o->flag3f58 = 1; return true;
	case MR_GT_GHOST_ATTACK: o->target = clampI(c->ghostAttack, 0, 0x20); return true;
	case MR_GT_FIRST_TO_SPLIT: o->target = clampI(forceOdd(c->firstToSplit), 1, 9); return true;
	case MR_GT_MATCH_PLAY: o->target = clampI(forceOdd(c->matchPlay), 3, 0x1f); o->timersSet = true; return true;
	case MR_GT_SPLIT_MATCH_PLAY: o->target = clampI(forceOdd(c->splitMatchPlay), 1, 9); o->timersSet = true; return true;
	case MR_GT_PURSUIT: o->target = 0; return true;
	case MR_GT_BEST_OF:
		o->aux = clampI(forceOdd(c->bestOfPlayers), 3, 0x1f); o->target = clampI(c->bestOfRounds, 1, 0x20); return true;
	case MR_GT_WORLD_TOUR:
		o->aux = c->worldTourClass < 4 ? 3 : c->worldTourClass < 7 ? 6 : 9;
		o->target = clampI(c->worldTourRounds, 3, 0x20); return true;
	case MR_GT_KNOCK_OUT:
		o->aux = drivers < 7 ? (drivers < 5 ? 3 : 6) : 7; o->target = c->knockOut; return true;
	case MR_GT_WINNER_STAYS_ON:
		o->aux = clampI(forceOdd(c->winnerStaysPlayers), 3, 0x1f); o->target = clampI(c->winnerStaysRounds, 1, 0x20); return true;
	default: return false;
	}
}
