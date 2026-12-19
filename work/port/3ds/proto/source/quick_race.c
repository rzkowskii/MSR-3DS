/* Single-player Quick Race & WATCH DEMO rules: see quick_race.h and qa/evidence/E24-quick-race-demo-ghost.md. */
#include "quick_race.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t qrRandNext(uint32_t *state)
{
	/* Retail LCG 0x8c02fc08: state = state * 0x41c64e6d + 0x3039; return (state >> 16) & 0x7fff. */
	if (!state) return 0;
	*state = (*state) * 0x41c64e6du + 0x3039u;
	return (*state >> 16) & 0x7fffu;
}

static int carGroupOf(const MenusPack *pack, int carIdx)
{
	if (!pack || carIdx < 0 || carIdx >= pack->carCount) return -1;
	for (int g = 0; g < pack->carGroupCount; g++) {
		const MenusCarGroup *cg = &pack->carGroups[g];
		if (carIdx >= cg->firstCar && carIdx < cg->firstCar + cg->carCount) return g;
	}
	return -1;
}

bool qrCarEligible(const MenusPack *pack, const uint8_t groupUnlocked[CAR_GROUP_MAX], int carIdx)
{
	if (!pack || !groupUnlocked || carIdx < 0 || carIdx >= pack->carCount) return false;
	const int g = carGroupOf(pack, carIdx);
	if (g < 0 || g >= CAR_GROUP_MAX) return false;
	return groupUnlocked[g] != 0;
}

int32_t qrCycleOpponent(const MenusPack *pack, const uint8_t groupUnlocked[CAR_GROUP_MAX],
                        int32_t curCar, int dir)
{
	if (!pack || !groupUnlocked || pack->carCount <= 0) return -1;
	int eligible[CAR_LIST_MAX + 1];
	int n = 0;
	eligible[n++] = -1;
	for (int i = 0; i < pack->carCount && i < CAR_LIST_MAX; i++) {
		if (qrCarEligible(pack, groupUnlocked, i)) eligible[n++] = i;
	}
	if (n <= 1) return -1;
	int pos = 0;
	for (int i = 0; i < n; i++) {
		if (eligible[i] == curCar) { pos = i; break; }
	}
	const int step = dir < 0 ? -1 : 1;
	pos = (pos + step + n) % n;
	return (int32_t)eligible[pos];
}

int qrCountOpponents(const int32_t slotCar[QR_MAX_OPPONENTS])
{
	if (!slotCar) return 0;
	int n = 0;
	for (int i = 0; i < QR_MAX_OPPONENTS; i++) {
		if (slotCar[i] >= 0) n++;
	}
	return n;
}

void qrBuildFieldPlan(const MenusPack *pack, const int32_t slotCar[QR_MAX_OPPONENTS],
                      const int32_t slotColour[QR_MAX_OPPONENTS], int32_t handicapSec,
                      QrFieldPlan *out)
{
	if (!out) return;
	memset(out, 0, sizeof *out);
	int count = 0;
	for (int i = 0; i < QR_MAX_OPPONENTS; i++) {
		if (!slotCar || slotCar[i] < 0) continue;
		const int32_t carIdx = slotCar[i];
		if (pack && pack->carCount > 0 && carIdx >= pack->carCount) continue;
		QrGridEntry *e = &out->opp[count];
		e->slotIndex = i;
		e->carIdx = carIdx;
		e->colour = slotColour ? slotColour[i] : 0;
		e->scale = (pack && carIdx < pack->carCount) ? pack->cars[carIdx].scale : 0.0f;
		e->gridSlot = count;
		memcpy(e->plate, "STREET 1", 9);
		e->plate[7] = (char)('1' + count);
		count++;
	}
	/* 0x8c01b978: stable ascending sort by CARS.INI Scale; gridSlot receives sorted rank 0..count-1. */
	int order[QR_MAX_OPPONENTS];
	for (int i = 0; i < count; i++) order[i] = i;
	for (int i = 1; i < count; i++) {
		const int key = order[i];
		int j = i - 1;
		while (j >= 0 && out->opp[order[j]].scale > out->opp[key].scale) {
			order[j + 1] = order[j];
			j--;
		}
		order[j + 1] = key;
	}
	for (int rank = 0; rank < count; rank++) out->opp[order[rank]].gridSlot = rank;

	out->oppCount = count;
	out->mode = (count == 1) ? EVENT_ONE_ON_ONE : EVENT_STREET_RACE;
	out->playerGridSlot = count;
	int32_t h = (out->mode == EVENT_ONE_ON_ONE) ? handicapSec : 0;
	if (h < QR_HANDICAP_MIN) h = QR_HANDICAP_MIN;
	if (h > QR_HANDICAP_MAX) h = QR_HANDICAP_MAX;
	out->handicapSec = h;
	/* 0x8c01b68e: h >= 0 delays player by 4 + h; h < 0 delays opponent by 4 + |h|. */
	out->playerStartDelaySec = 4.0f + (h > 0 ? (float)h : 0.0f);
	out->oppStartDelaySec = 4.0f + (h < 0 ? (float)(-h) : 0.0f);
	out->scoreKudos = false;
	out->evaluateBonuses = false;
	out->recordTimeAttack = true;
	out->showTargetPassFail = (out->mode == EVENT_ONE_ON_ONE);
}

static int roofCodeFromModel(const char *renderModel)
{
	if (!renderModel) return 0;
	if (strstr(renderModel, ".HRD") || strstr(renderModel, ".hrd")) return 1;
	if (strstr(renderModel, ".SFT") || strstr(renderModel, ".sft")) return 2;
	return 0;
}

/* E27 (0x8c035368): a missing saved roof falls back to Topless, Softtop,
 * Hardtop in that order. Keep the actual car and paint slot together. */
static int roofPriority(int roof, int style)
{
	return roof == style ? 3 : roof == 0 ? 2 : roof == 2 ? 1 : 0;
}

const MenusVehicle *qrRoofVariant(const MenusPack *pack, const MenusVehicle *choice, int style)
{
	if (!pack || !choice || !choice->sharedCircuit || !choice->carId || !choice->paintSlot || !choice->renderModel)
		return choice;
	const MenusVehicle *best = choice;
	int priority = roofPriority(roofCodeFromModel(choice->renderModel), style);
	for (int i = 0; priority < 3 && i < pack->vehicleCount; i++) {
		const MenusVehicle *v = &pack->vehicles[i];
		if (!v->sharedCircuit || !v->carId || !v->paintSlot || !v->renderModel || !v->slug ||
		    strcmp(v->carId, choice->carId) || strcmp(v->paintSlot, choice->paintSlot)) continue;
		int score = roofPriority(roofCodeFromModel(v->renderModel), style);
		if (score > priority) { priority = score; best = v; }
	}
	return best;
}

const char *qrFindVehicleSlug(const MenusPack *pack, int carIdx, int colour, bool night, bool wet, int *outRoof)
{
	if (outRoof) *outRoof = 0;
	if (!pack || carIdx < 0 || carIdx >= pack->carCount || !pack->cars[carIdx].ident) return NULL;
	const char *ident = pack->cars[carIdx].ident;
	const MenusVehicle *best = NULL;
	int bestScore = -1;
	for (int i = 0; i < pack->vehicleCount; i++) {
		const MenusVehicle *v = &pack->vehicles[i];
		if (!v->sharedCircuit || !v->slug || !v->carId) continue;
		if (strcmp(v->carId, ident) != 0) continue;
		const int paint = v->paintSlot ? atoi(v->paintSlot) : 0;
		const int roof = roofCodeFromModel(v->renderModel);
		int score = 1;
		if (paint == colour) score += 100;
		else if (paint == 0) score += 20;
		/* 0x8c0352d0. Rain takes precedence over night. Paint stays primary. */
		score += wet ? (roof == 1 ? 3 : roof == 2 ? 2 : 1) : roofPriority(roof, night ? 2 : 0);
		if (score > bestScore) {
			bestScore = score;
			best = v;
		}
	}
	if (!best) return NULL;
	if (outRoof) *outRoof = roofCodeFromModel(best->renderModel);
	return best->slug;
}

bool qrDemoIsTesting(const char *name)
{
	return name != NULL && strncmp(name, "TESTING", 7) == 0;
}

int qrListPublicDemos(const MenusPack *pack, int out[MENUS_MAX_DEMOS])
{
	if (!pack || !out) return 0;
	int n = 0;
	for (int i = 0; i < pack->demoCount && i < MENUS_MAX_DEMOS; i++) {
		if (!qrDemoIsTesting(pack->demos[i].name)) out[n++] = i;
	}
	return n;
}

bool qrBuildQuickDemo(const MenusPack *pack, const char *circuit,
                      const int32_t slotCar[QR_MAX_OPPONENTS],
                      const int32_t slotColour[QR_MAX_OPPONENTS],
                      uint32_t *randState, QrDemoPlan *out)
{
	if (!out || !circuit || !circuit[0] || !slotCar) return false;
	memset(out, 0, sizeof *out);
	int count = 0;
	for (int i = 0; i < QR_MAX_OPPONENTS; i++) {
		if (slotCar[i] < 0) continue;
		if (pack && pack->carCount > 0 && slotCar[i] >= pack->carCount) continue;
		out->carIdx[count] = slotCar[i];
		out->colour[count] = slotColour ? slotColour[i] : 0;
		memcpy(out->plate[count], "STREET 1", 9);
		out->plate[count][7] = (char)('1' + count);
		count++;
	}
	if (count < 1) return false; /* 0x8c0c1930 requires >= 1 opponent */
	out->origin = QR_DEMO_QUICK_RACE;
	out->name = "TESTING";
	out->circuit = circuit;
	out->timeoutSec = QR_DEFAULT_DEMO_TIMEOUT;
	out->carCount = count;
	out->viewedCar = randState ? (int)(qrRandNext(randState) % (uint32_t)count) : 0;
	out->clearWeather = true;
	out->suppressResults = true;
	out->suppressSave = true;
	return true;
}

bool qrBuildPackDemo(const MenusPack *pack, int demoIndex, QrDemoOrigin origin,
                     const uint8_t groupUnlocked[CAR_GROUP_MAX],
                     uint32_t *randState, QrDemoPlan *out)
{
	if (!pack || !out || demoIndex < 0 || demoIndex >= pack->demoCount) return false;
	const MenusDemo *d = &pack->demos[demoIndex];
	if (!d->circuit || !d->circuit[0]) return false;
	memset(out, 0, sizeof *out);
	out->origin = origin;
	out->name = d->name;
	out->circuit = d->circuit;
	out->timeoutSec = d->timeoutSec > 0 ? (float)d->timeoutSec : QR_DEFAULT_DEMO_TIMEOUT;
	uint8_t count = 0;
	const MenusDemoGrid *g = &pack->demoGrids[demoIndex];
	if (g->count) {
		if (g->count < 1 || g->count > QR_MAX_DEMO_CARS || g->viewedCar < -1 || g->viewedCar >= g->count) return false;
		for (int i = 0; i < g->count; i++) {
			out->carIdx[i] = g->car[i];
			out->colour[i] = g->paint[i];
			memcpy(out->plate[i], g->plate[i], sizeof g->plate[i]);
		}
		count = (uint8_t)g->count;
	}
	/* Older packs have only D rows. Keep their unlocked-car fallback. */
	for (int i = 0; !g->count && i < pack->carCount && count < 3; i++) {
		if (groupUnlocked && !qrCarEligible(pack, groupUnlocked, i)) continue;
		out->carIdx[count] = i;
		out->colour[count] = 0;
		snprintf(out->plate[count], sizeof out->plate[count], "DEMO %d", count + 1);
		count++;
	}
	if (count == 0) {
		for (int i = 0; i < pack->carCount && count < 3; i++) {
			out->carIdx[count] = i;
			out->colour[count] = 0;
			snprintf(out->plate[count], sizeof out->plate[count], "DEMO %d", count + 1);
			count++;
		}
	}
	if (count == 0) {
		out->carIdx[0] = 0;
		out->colour[0] = 0;
		snprintf(out->plate[0], sizeof out->plate[0], "DEMO 1");
		count = 1;
	}
	out->carCount = count;
	out->viewedCar = g->count && g->viewedCar >= 0 ? g->viewedCar :
	                 randState ? (int)(qrRandNext(randState) % (uint32_t)count) : 0;
	out->clearWeather = true;
	out->suppressResults = true;
	out->suppressSave = true;
	return true;
}

bool qrDemoShouldExit(float elapsedSec, float timeoutSec, bool startPressed)
{
	if (startPressed) return true;
	return timeoutSec > 0.0f && elapsedSec > timeoutSec;
}
