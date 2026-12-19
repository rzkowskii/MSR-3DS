/* Frontend flow skeleton. Behaviour sources (MSR.BIN, decompiled with ghidra-sh4 unless noted):
 *   FUN_8c058920 home: items GARAGE..QUIT, SAVE GAME only when _DAT_8c1857ac == -1, STREET RACING /
 *     QUICK RACE / TIME ATTACK disabled while _DAT_8c186424 (profile +0x3e0 garage slot) == -1,
 *     cursor kept in 0x8c189018, QUIT asks "QUIT GAME". OBSERVED.
 *   FUN_8c0af918 street racing: "WELCOME" page, then FUN_8c0afcac, back = home. OBSERVED.
 *   FUN_8c0afcac chapters: button i disabled when i > profile +0xa0; select stores i in +0x3b0
 *     and calls FUN_8c0af71e (opens FUN_8c06902c when the chapter has races); back = home. OBSERVED.
 *   FUN_8c06902c events: N = number of the chapter's race records with a nonzero flag byte; the
 *     first N buttons are enabled, the rest disabled; cursor kept at chapter flags +4 (0x8c186614 +
 *     8*chapter); back = FUN_8c0afcac. OBSERVED.
 *   FUN_8c0194ac unlocks (FRONTEND-SAVE.md 3.3 steps 1 and 3). CONFIRMED there.
 *   Attempt flags 0x8c01b68e: sets 3, clears 4|8|0x10 (FRONTEND-SAVE.md 3.4). CONFIRMED there.
 * Everything else (splash order/timing, attract, results navigation, pause QUIT -> results) is
 * INFERRED from page strings; see qa/MENUS.md. (queue V9) */
#include "menus_flow.h"
#include "event.h"
#include "eventrules.h"
#include "eventresult.h"
#include "event_carchallenge.h"
#include "event_prerace.h"
#include "kudos_setup.h"
#include "modes_rules.h"

#include <stdio.h>
#include <stdlib.h>

#include <string.h>
#include <time.h>

#define FLAG_AVAILABLE 1u
#define FLAG_ATTEMPTED 2u
#define FLAG_COMPLETED 4u
#define FLAG_TARGET    8u
#define FLAG_JOKER     0x10u

static const int quickLapCounts[] = {1, 2, 3, 5, 10, 20, 30};
enum { QUICK_LAP_OPTIONS = sizeof quickLapCounts / sizeof quickLapCounts[0], QUICK_LAP_DEFAULT = 2 };

static int quickLapIndex(int count)
{
	for (int i=0; i<QUICK_LAP_OPTIONS; i++)
		if (quickLapCounts[i]==count) return i;
	return QUICK_LAP_DEFAULT;
}

/* Retail 4-screen boot splash sequence verified by live sh4_mini execution (V15-around-the-race.md). */
const MenusSplashInfo *menusSplashInfo(int index)
{
	static const MenusSplashInfo INFO[MENUS_SPLASH_PAGES] = {
		{"PIC_KUDOS_SCREEN", "",                        0,   120}, /* 0x8c05a01c backdrop 41 */
		{"PIC_ADX",          "",                        360, 120}, /* 0x8c05a128 backdrop 4  */
		{"PIC_SEGA",         "Presented by",            155, 150}, /* 0x8c05a0a4 backdrop 1  */
		{"PIC_BIZARRE",      "A Bizarre Creations Game",360, 150}, /* 0x8c05a0ec backdrop 0  */
	};
	if (index < 0 || index >= MENUS_SPLASH_PAGES) index = 0;
	return &INFO[index];
}

int menusQuickLapCount(int count)
{
	return quickLapCounts[quickLapIndex(count)];
}

static const MenusEvent *eventAt(const MenusFlow *f, int race)
{
	return f->pack && race >= 0 && race < f->pack->eventCount ? &f->pack->events[race] : NULL;
}

static bool countedMode(int mode)  /* FUN_8c05c286: only modes 0,1,3,5,6 score */
{
	return mode == 0 || mode == 1 || mode == 3 || mode == 5 || mode == 6;
}

void menusApplyUnlocks(MenusProfile *pr, const MenusPack *pack)
{
	if (!pack) return;
	float k = pr->kudos;
	for (int i = 0; i < pack->eventCount; i++) {
		const MenusEvent *e = &pack->events[i];
		/* step 1: !(kudos < threshold), mode != CAR CHALLENGE, flags == 0 -> flags |= 1 */
		if (e->hasThreshold && e->mode != 8 && pr->raceFlags[i] == 0 && !(k < e->threshold))
			pr->raceFlags[i] |= FLAG_AVAILABLE;
	}
	for (int c = 0; c < pack->chapterCount; c++) {
		if (k < pack->chapters[c].cumBase) continue;
		/* last chapter also needs current chapter == chapterCount - 2 */
		if (c == pack->chapterCount - 1 && c > 0 && pr->currentChapter != pack->chapterCount - 2) continue;
		if (c > pr->highestChapter) pr->highestChapter = c;
	}
}

static void recomputeKudos(MenusProfile *pr, const MenusPack *pack)
{
	float total = 0.0f;      /* FUN_8c05c2ba: sum of counted race scores (discarded = 0 here) */
	for (int i = 0; pack && i < pack->eventCount; i++)
		if (countedMode(pack->events[i].mode) && pack->events[i].chapter >= 0) total += pr->raceKudos[i];
	pr->kudos = total;
}

static void buildAreas(MenusFlow *f)
{
	f->areaCount = 0;
	for (int i = 0; f->pack && i < f->pack->circuitCount; i++) {
		const char *c = f->pack->circuits[i].circuit;
		const char *sp = strchr(c, ' ');
		size_t n = sp ? (size_t)(sp - c) : strlen(c);
		if (n == 0 || n >= sizeof f->areaNames[0]) continue;
		bool seen = false;
		for (int a = 0; a < f->areaCount && !seen; a++)
			seen = strlen(f->areaNames[a]) == n && !strncmp(f->areaNames[a], c, n);
		if (!seen && f->areaCount < MENUS_MAX_AREAS) {
			memcpy(f->areaNames[f->areaCount], c, n);
			f->areaNames[f->areaCount][n] = '\0';
			f->areaCount++;
		}
	}
}

void menusFlowInit(MenusFlow *f, const MenusPack *pack, MenusPackProbe probe, void *user)
{
	memset(f, 0, sizeof *f);
	f->pack = pack;
	f->probe = probe;
	f->probeUser = user;
	f->state = f->prev = MENUS_BOOT;
	f->attractReturn = MENUS_TITLE;
	f->profile.garageSlot = -1;
	f->trials.circuit = f->trials.slot = -1;
	f->profile.garageUsable = 3;
	for (int i = 0; i < 6; i++) f->profile.garageCar[i] = -1;
	f->discardSlot = -1;
	f->adjCamDist = 6.0f;
	f->adjCamHeight = 3.0f;
	f->adjCamRigidity = 0.8f;
	f->profile.currentChapter = 0;
	f->settings.homeTimeZone = (int8_t)menusVarInt(pack, "HomeTimeZone", 0);
	f->quickLaps = quickLapCounts[QUICK_LAP_DEFAULT];
	for (int i = 0; i < 5; i++) f->quickOppCar[i] = -1;
	f->randState = (uint32_t)time(NULL);
	for (int i = 0; i < MENUS_MAX_EVENTS; i++) f->profile.bestMs[i] = MENUS_NO_TIME;
	menusApplyUnlocks(&f->profile, pack);
	f->selectedEvent = f->selectedCircuit = -1;
	buildAreas(f);
}

const char *menusAreaName(const MenusFlow *f, int area)
{
	return area >= 0 && area < f->areaCount ? f->areaNames[area] : "";
}

bool menusChapterEnabled(const MenusFlow *f, int c)
{
	return f->pack && c >= 0 && c < f->pack->chapterCount && c <= f->profile.highestChapter;
}

bool menusEventAvailable(const MenusFlow *f, int race)
{
	const MenusEvent *e = eventAt(f, race);
	if (!e || e->chapter < 0 || e->chapter >= f->pack->chapterCount) return false;
	const MenusChapter *c = &f->pack->chapters[e->chapter];
	int slot = race - c->firstRace;
	if (slot < 0 || slot >= c->raceCount) return false;
	int open = 0;
	for (int i = 0; i < c->raceCount; i++) open += f->profile.raceFlags[c->firstRace + i] != 0;
	return slot < open;
}

static int garageRowCarIndex(const MenusFlow *f, int row)
{
	if (!f || !f->pack || !f->pack->carCount) return -1;
	const char *ident = NULL;
	if (row > 0 && row <= f->pack->vehicleCount) ident = f->pack->vehicles[row - 1].carId;
	else if (row == 0) ident = menusVar(f->pack, "PackedCarId", NULL);
	for (int i = 0; ident && i < f->pack->carCount; i++)
		if (!strcmp(f->pack->cars[i].ident, ident)) return i;
	return -1;
}

int menusGarageOwnedSlot(const MenusFlow *f, int row)
{
	if (!f) return -1;
	const int carIdx = garageRowCarIndex(f, row);
	if (carIdx < 0) return -1;
	int usable = f->profile.garageUsable;
	if (usable <= 0) usable = 3;
	if (usable > 6) usable = 6;
	if (f->profile.garageSlot >= 0 && f->profile.garageSlot < usable &&
	    f->profile.garageCar[f->profile.garageSlot] == carIdx)
		return f->profile.garageSlot;
	for (int i = 0; i < usable; i++)
		if (f->profile.garageCar[i] == carIdx) return i;
	return -1;
}

static bool currentCarIsCheat(const MenusFlow *f)
{
	if (!f || !f->pack || !f->pack->carCount) return false;
	int carIdx = -1;
	if (f->profile.garageSlot >= 0 && f->profile.garageSlot < 6 &&
	    f->profile.garageCar[f->profile.garageSlot] >= 0)
		carIdx = f->profile.garageCar[f->profile.garageSlot];
	else
		carIdx = garageRowCarIndex(f, f->vehicleChoice);
	if (carIdx < 0 || carIdx >= f->pack->carCount || !f->pack->cars[carIdx].style) return false;
	return !strncmp(f->pack->cars[carIdx].style, "CHEAT", 5);
}

bool menusCanPlayJoker(const MenusFlow *f)
{
	if (!f || f->source != MENUS_SRC_CHAPTER || f->jokerArmed || f->profile.jokers <= 0) return false;
	const MenusEvent *e = eventAt(f, f->selectedEvent);
	if (!e || e->chapter < 0 || evcSelected(f, f->selectedEvent)) return false;
	return countedMode(e->mode);
}

static const char *homeBlocker(const MenusFlow *f, MenusHomeItem item)
{
	switch (item) {
	case MENUS_HOME_STREET: case MENUS_HOME_TIMEATTACK: case MENUS_HOME_QUICK:
		if (!f->pack) return "Circuit catalog unavailable (frontend.msrfe)";
		if (f->vehicleSelectionMissing) return "Saved car missing. Choose a car in Garage";
		if (f->profile.garageSlot == -1) return "Choose a car in Garage first";
		if (item == MENUS_HOME_STREET && currentCarIsCheat(f)) return "Cheat cars cannot enter Street Racing";
		return NULL;
	case MENUS_HOME_INTERNET:
		return f->pack && f->pack->trialAreaCount && f->trialRequest ? NULL : "Online play unavailable";
	case MENUS_HOME_SAVE:
		if (f->saveEnabled) return NULL;
		return f->saveNotice ? f->saveNotice : "Profile saving unavailable";
	default: return NULL;
	}
}

bool menusHomeSaveShown(const MenusFlow *f)
{
	return !f->profilePages || f->profileHeld;
}

bool menusHomeEnabled(const MenusFlow *f, MenusHomeItem item)
{
	return homeBlocker(f, item) == NULL;
}

MenusPackStatus menusCircuitPackStatus(const MenusCircuit *c, MenusPackProbe probe, void *user,
                                       const char **packDir)
{
	if (packDir) *packDir = NULL;
	if (!c) return MENUS_PACK_MISSING;
	const char *dir = (c->flags & MENUS_PACK_ROOT) ? "" : c->dir;
	if (!(c->flags & MENUS_PACK_ROOT)) {
		if (!dir) return MENUS_PACK_UNREADABLE;
		size_t len = strlen(dir);
		if (!len || dir[len - 1] != '/') return MENUS_PACK_UNREADABLE;
	}
	MenusPackStatus status;
	if (probe) status = probe(dir, user);
	else status = (c->flags & (MENUS_PACK_ROOT | MENUS_PACK_SUBDIR)) ? MENUS_PACK_FOUND : MENUS_PACK_MISSING;
	if (packDir && status == MENUS_PACK_FOUND) *packDir = dir;
	return status;
}

const char *menusPackStatusBlocker(MenusPackStatus status)
{
	switch (status) {
	case MENUS_PACK_FOUND: return NULL;
	case MENUS_PACK_CHECKING: return "Checking circuit pack";
	case MENUS_PACK_MISSING: return "circuit pack not installed";
	case MENUS_PACK_INCOMPLETE: return "Circuit pack manifest missing";
	case MENUS_PACK_VEHICLE_MISSING: return "Selected car data missing for this region. Choose another car in Garage.";
	case MENUS_PACK_VEHICLE_UNREADABLE: return "Cannot read selected car data for this region. Check the vehicle pack.";
	default: return "Cannot read circuit pack manifest";
	}
}

const char *menusCircuitPackDirWithProbe(const MenusFlow *f, const char *circuit, MenusPackProbe probe, void *user)
{
	const char *dir;
	menusCircuitPackStatus(menusFindCircuit(f->pack, circuit), probe, user, &dir);
	return dir;
}

const char *menusCircuitPackDir(const MenusFlow *f, const char *circuit)
{
	return menusCircuitPackDirWithProbe(f, circuit, f->probe, f->probeUser);
}

static const char *launchCircuit(const MenusFlow *f, int race)
{
	if (race >= 0) {
		const MenusEvent *e = eventAt(f, race);
		return e && e->circuitCount ? e->circuits[0] : NULL;
	}
	return f->pack && f->selectedCircuit >= 0 && f->selectedCircuit < f->pack->circuitCount
		? f->pack->circuits[f->selectedCircuit].circuit : NULL;
}

const char *menusFlowSelectedCircuit(const MenusFlow *f)
{
	if (f->source == MENUS_SRC_CHAPTER)
		return f->selectedEvent >= 0 ? launchCircuit(f, f->selectedEvent) : NULL;
	return launchCircuit(f, -1);
}

bool menusTimeAttackCircuitAvailable(const MenusFlow *f, const MenusCircuit *circuit)
{
	if (!f->pack || !circuit) return false;
	if (!f->pack->routeCount) return true;
	int route = circuit->timeAttackRace - f->pack->eventCount;
	return route >= 0 && route < f->pack->routeCount &&
	    (f->pack->routes[route].starter || f->profile.routeAvailable[route]);
}

const char *menusChapterRulesBlocker(const MenusEvent *event)
{
	if (event->mode == EVENT_ONE_ON_ONE || event->mode == EVENT_STREET_RACE) {
		/* Finishing places come from the original AI (ai_race.c); pack availability is checked by
		 * menusOpponentsBlocker (docs/DECISIONS.md D3). The retail place table holds EVR_MAX_CIRCUITS rows. */
		if (event->circuitCount <= 0 || event->circuitCount > EVR_MAX_CIRCUITS)
			return "Race needs a circuit";
		for (int i = 0; i < event->circuitCount; i++) {
			int laps = event->circuitCount == 1 ? event->laps : event->circuitLaps[i];
			if (laps <= 0 || laps > EVENT_MAX_LAPS) return "Race needs valid laps for every circuit";
		}
		return NULL;
	}
	if (event->mode == EVENT_CHALLENGE) {
		const char *why = evpChallengeBlocker(event);
		if (why) return why;
		return event->circuitLaps[0] <= EVENT_MAX_LAPS ? NULL : "Race needs valid laps";
	}
	if (event->mode == EVENT_CAR_CHALLENGE)
		return event->circuitCount == 1 && event->timeMs > 0 ? NULL : "Challenge data not usable";
	if (event->mode != EVENT_HOTLAP && event->mode != EVENT_TIMED_RUN)
		return "Race mode unavailable";
	if (event->mode == EVENT_HOTLAP) return event->circuitCount == 1 ? NULL : "Single circuit required";
	if (event->circuitCount <= 0 || event->circuitCount > MENUS_MAX_EVENT_CIRCUITS ||
	    event->timeMs <= 0 || event->timeMs >= EVENT_NO_TIME)
		return "Timed Run needs a circuit and time limit";
	for (int i = 0; i < event->circuitCount; i++) {
		int laps = event->circuitCount == 1 ? event->laps : event->circuitLaps[i];
		if (laps <= 0 || laps > EVENT_MAX_LAPS) return "Timed Run needs valid laps for every circuit";
	}
	return NULL;
}

const char *menusOpponentsBlocker(const MenusFlow *f, int race)
{
	const MenusEvent *e = eventAt(f, race);
	for (int i = 0; e && f->opponentsCheck && i < e->circuitCount && i < MENUS_MAX_EVENT_CIRCUITS; i++) {
		const MenusCircuit *c = menusFindCircuit(f->pack, e->circuits[i]);
		const char *why = c ? f->opponentsCheck(e, race, i, (c->flags & MENUS_PACK_ROOT) ? "" : c->dir) : NULL;
		if (why) return why;
	}
	return NULL;
}

/* The car a launch would use (the pack's own car or an installed vehicle row; see garageRowCarIndex). */
static const char *launchCarIdent(const MenusFlow *f)
{
	int row = f->vehicleChoice;
	if (row > 0 && row <= f->pack->vehicleCount) return f->pack->vehicles[row - 1].carId;
	return menusVar(f->pack, "PackedCarId", NULL);
}

/* A scored Chapter event needs score inputs (the pack's car rows or a .kudos file per stage; menus_3ds.c asks). Without them
 * the race ran its 11 s load and then stopped on evsScoreBlocker's "Score data missing" (12 Dec console log, R003_C0 Timed
 * Run); refuse it here instead. evsScoreBlocker stays as the safety net. */
static const char *menusScoreBlocker(const MenusFlow *f, int race)
{
	const MenusEvent *e = eventAt(f, race);
	if (!e || !f->scoreCheck || e->chapter < 0 || menusChapterRulesBlocker(e)) return NULL;
	if (e->mode != EVENT_HOTLAP && e->mode != EVENT_TIMED_RUN && e->mode != EVENT_CHALLENGE &&
	    e->mode != EVENT_ONE_ON_ONE && e->mode != EVENT_STREET_RACE) return NULL;
	const char *car = launchCarIdent(f);
	if (!car) return NULL;
	return f->scoreCheck(f, race, car) ? NULL : "Score data missing for this race and car";
}

static const char *eventBlocker(const MenusFlow *f, int race, MenusPackProbe probe, void *user,
                                const char **packDir, const char **blockedCircuit)
{
	if (blockedCircuit) *blockedCircuit = NULL;
	if (!f->pack) return "frontend.msrfe missing";
	if (race >= 0) {
		const MenusEvent *e = eventAt(f, race);
		if (!e) return "no such event";
		if (!evcSelected(f, race) && !menusEventAvailable(f, race)) return "event locked";
		const char *rulesBlocker = menusChapterRulesBlocker(e);
		if (rulesBlocker) return rulesBlocker;
		if (e->circuitCount > 1) {
			for (int i = 0; i < e->circuitCount; i++) {
				const MenusCircuit *stage = menusFindCircuit(f->pack, e->circuits[i]);
				if (!stage) return "A series circuit is missing from the catalog";
				MenusPackStatus status = menusCircuitPackStatus(stage, probe, user, i == 0 ? packDir : NULL);
				if (status != MENUS_PACK_FOUND) {
					if (blockedCircuit && status != MENUS_PACK_CHECKING) *blockedCircuit = e->circuits[i];
					return menusPackStatusBlocker(status);
				}
			}
			{ const char *why = menusOpponentsBlocker(f, race); return why ? why : menusScoreBlocker(f, race); }
		}
	}
	const char *circuit = launchCircuit(f, race);
	if (!circuit) return "no circuit";
	const MenusCircuit *entry = menusFindCircuit(f->pack, circuit);
	if (!entry) return "circuit not in route catalog";
	if (race < 0 && f->source == MENUS_SRC_TIMEATTACK && !menusTimeAttackCircuitAvailable(f, entry))
		return "circuit locked";
	MenusPackStatus status = menusCircuitPackStatus(entry, probe, user, packDir);
	if (blockedCircuit && status != MENUS_PACK_FOUND && status != MENUS_PACK_CHECKING)
		*blockedCircuit = circuit;
	if (status == MENUS_PACK_FOUND && race >= 0) {
		const char *why = menusOpponentsBlocker(f, race);
		return why ? why : menusScoreBlocker(f, race);
	}
	return menusPackStatusBlocker(status);
}

const char *menusEventBlockerWithProbe(const MenusFlow *f, int race, MenusPackProbe probe, void *user)
{
	return eventBlocker(f, race, probe, user, NULL, NULL);
}

const char *menusEventBlockerDetail(const MenusFlow *f, int race, MenusPackProbe probe, void *user,
                                   const char **blockedCircuit)
{
	return eventBlocker(f, race, probe, user, NULL, blockedCircuit);
}

const char *menusEventBlocker(const MenusFlow *f, int race)
{
	return eventBlocker(f, race, f->probe, f->probeUser, NULL, NULL);
}

static void go(MenusFlow *f, MenusState s)
{
	if (s == MENUS_TRIAL_SELECT || s == MENUS_SPEED_CITY || s == MENUS_HOME) {
		f->trialVehicle = NULL;
		f->launch.trialKind = 0;
	}
	f->savedCursor[f->state] = f->cursor;
	f->prev = f->state;
	f->state = s;
	f->cursor = s == MENUS_PRERACE ? MENUS_PRERACE_START : f->savedCursor[s];
	/* A successful Home save removes SAVE GAME. OPTIONS now occupies its visible row. */
	if (s == MENUS_HOME && f->cursor == MENUS_HOME_SAVE && !menusHomeSaveShown(f))
		f->cursor = MENUS_HOME_OPTIONS;
	f->scroll = 0;
	f->idleFrames = 0;
	f->frames = 0;
	f->message = NULL;
}

/* The car options page of a CAR CHALLENGE (car_options.h; E27): the record the car starts with and the rows the original
 * lists (0x8c05437c, or the full page 0x8c054028 with the CHALL cheat). A row with nothing to choose from (a car whose
 * colours or roofs the pack does not describe) is left out. */
static void openCarOptions(MenusFlow *f)
{
	const bool cheat = menusCheatActive(f, "CHALL");
	CaoRow all[CAO_ROWS_MAX];
	memset(&f->carDef, 0, sizeof f->carDef);
	if (f->carInfo && f->pack && f->carChallengeCar >= 0 && f->carChallengeCar < f->pack->carCount)
		f->carInfo(f, f->pack->cars[f->carChallengeCar].ident, &f->carDef);
	caoNewRecord(&f->carRec, &f->carDef, f->carChallengeCar, cheat);
	f->carRecStaged = false;
	f->carPreviewRoof = caoRowValue(&f->carRec, CAO_ROW_DAYTIME);
	const int n = caoRows(all, &f->carDef, cheat ? CAO_PAGE_FULL : CAO_PAGE_CHALLENGE, cheat, true);
	f->carRowCount = 0;
	f->tintRow = 0;
	for (int i = 0; i < n; i++)
		if (all[i].kind == CAO_ROW_REGISTRATION || all[i].kind == CAO_ROW_CONTINUE || all[i].choiceCount > 0)
			f->carRows[f->carRowCount++] = all[i];
	go(f, MENUS_CAR_OPTIONS);
	f->cursor = 0;
}

/* For inline car options: A or right takes the next choice, left the one before. */
static void carOptionsStep(MenusFlow *f, bool a, unsigned pressed)
{
	if (f->cursor < 0 || f->cursor >= f->carRowCount) return;
	const CaoRow *row = &f->carRows[f->cursor];
	if (row->kind == CAO_ROW_CONTINUE) {
		if (a) {
			char lastPlate[SAVES_NAME_BYTES + 1];
			caoContinue(&f->carRec, &f->carDef, lastPlate);
			f->carRecStaged = true;
			go(f, MENUS_PRERACE);
		}
		return;
	}
	/* E74: WINDOWS opens a non-wrapping list. Keep the previous word until A. */
	if (row->kind == CAO_ROW_WINDOWS) {
		if (a) {
			f->tintRow = f->cursor + 1;
			f->cursor = (unsigned)f->carRec.windowsTint <= CAO_WINDOWS_MAX ? f->carRec.windowsTint : SAVES_WINDOWS_DEFAULT;
		}
		return;
	}
	if (row->kind == CAO_ROW_REGISTRATION) {
		if (a) f->message = "Numberplate entry is not ported";
		return;
	}
	if (!(a || (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT))) || row->choiceCount <= 0) return;
	const int value = caoRowValue(&f->carRec, row->kind);
	int at = 0;
	for (int i = 0; i < row->choiceCount; i++)
		if (row->choices[i].value == value) { at = i; break; }
	const int step = (pressed & MENUS_BTN_LEFT) ? row->choiceCount - 1 : 1;
	at = (at + step) % row->choiceCount;
	int roof = f->carPreviewRoof;
	if (caoRowApply(&f->carRec, &f->carDef, row->kind, row->choices[at].value, &roof)) f->carPreviewRoof = roof;
}

/* Leave the confirm page without storing its cursor over the page underneath. */
static void leaveConfirm(MenusFlow *f, MenusState s)
{
	f->prev = MENUS_CONFIRM;
	f->state = s;
	f->cursor = f->savedCursor[s];
	f->scroll = 0;
	f->idleFrames = f->frames = 0;
	f->message = NULL;
}

static void confirm(MenusFlow *f, MenusConfirmKind kind, MenusState yes, MenusState no)
{
	f->savedCursor[f->state] = f->cursor;
	f->confirm = kind;
	f->confirmYes = yes;
	f->confirmNo = no;
	f->prev = f->state;
	f->state = MENUS_CONFIRM;
	f->cursor = 1;           /* NO preselected */
	f->message = NULL;
}

/* The preview and the race setup must agree even after a saved target is restored. */
MenusEventTimes menusEventTimes(const MenusFlow *f, int race)
{
	MenusEventTimes t = {0};
	const MenusEvent *e = eventAt(f, race);
	if (!e || menusChapterRulesBlocker(e)) return t;
	float base = strtof(menusVar(f->pack, "GeneralCarBaseTime", "0"), NULL);
	float fast = strtof(menusVar(f->pack, "GeneralCarFastestTime", "0"), NULL);
	if (e->mode == EVENT_TIMED_RUN)
		t.timedRunDefaultMs = kudosTimedRunDefaultMs(e->timeMs, kudosChapterByte(e->chapter, KUDOS_CHAPTER_INDEX), base, fast);
	else if (e->mode == EVENT_HOTLAP)
		t.hotlapDefaultMs = kudosHotlapDefaultMs(e->timeMs, kudosChapterByte(e->chapter, KUDOS_CHAPTER_INDEX), base, fast);
	t.timedRunLimitMs = t.timedRunDefaultMs;
	int32_t remembered = (int32_t)f->profile.savedTimedRunTarget100[race] * 100;
	if (remembered >= 1000 && remembered <= t.timedRunDefaultMs && remembered % 1000 == 0)
		t.timedRunLimitMs = remembered;
	t.hotlapTargetMs = t.hotlapDefaultMs;
	remembered = (int32_t)f->profile.savedHotlapTarget100[race] * 100;
	/* 0x8c06581c (T4, E71, decompile only): the saved request (field2 * 100) counts only when the record's
	 * attempted bit is set, else the stage default; it is clamped to [1000 ms, default] (0x8c084c60), so it can
	 * only be lowered. */
	if (t.hotlapTargetMs > 0 && (f->profile.raceFlags[race] & FLAG_ATTEMPTED) && remembered > 0) {
		if (remembered < 1000) remembered = 1000;
		if (remembered < t.hotlapTargetMs) t.hotlapTargetMs = remembered;
	}
	return t;
}

static void openEvents(MenusFlow *f, int chapter)
{
	const MenusChapter *c = &f->pack->chapters[chapter];
	f->jokerArmed = false;   /* 0x8c06902c (E23) */
	f->chapter = chapter;
	f->eventCount = c->raceCount;
	for (int i = 0; i < c->raceCount; i++) f->eventList[i] = c->firstRace + i;
	go(f, MENUS_EVENTS);
	f->cursor = f->savedEventCursor[chapter];
	if (f->cursor >= f->eventCount) f->cursor = 0;
}

static int circuitBrowserIndex(MenusSource source)
{
	return source == MENUS_SRC_TIMEATTACK ? 1 : 0;
}

/* Count on entry to City Select. Use the same filter when filling the
 * selected list, so labels, the shortcut and actual unlocks agree. */
static int areaCircuits(const MenusFlow *f, int area, int *list, int *preview)
{
	const int saved = f->savedCircuitCursor[circuitBrowserIndex(f->source)][area];
	if (preview) *preview = -1;
	const char *name = menusAreaName(f, area);
	size_t n = strlen(name);
	int count = 0;
	for (int i = 0; i < f->pack->circuitCount; i++) {
		const MenusCircuit *entry = &f->pack->circuits[i];
		const char *c = entry->circuit;
		if (strncmp(c, name, n) || c[n] != ' ') continue;
		if (f->source == MENUS_SRC_TIMEATTACK && !menusTimeAttackCircuitAvailable(f, entry)) continue;
		if (preview && (count == 0 || count == saved)) *preview = i;
		if (list) list[count] = i;
		count++;
	}
	return count;
}

int menusNextOpenArea(const MenusFlow *f)
{
	if (f->source != MENUS_SRC_TIMEATTACK) return -1;
	for (int step = 1; step < f->areaCount; step++) {
		int area = (f->area + step) % f->areaCount;
		if (f->areaOpen[area]) return area;
	}
	return -1;
}

static void openCity(MenusFlow *f, MenusSource source)
{
	f->source = source;
	for (int a = 0; a < f->areaCount; a++)
		f->areaOpen[a] = areaCircuits(f, a, NULL, &f->areaPreview[a]);
	go(f, MENUS_CITY);
	f->cursor = f->savedCityCursor[circuitBrowserIndex(source)];
	if (f->cursor >= f->areaCount) f->cursor = 0;
}

static void openCircuits(MenusFlow *f, int area)
{
	f->area = area;
	f->circuitCount = areaCircuits(f, area, f->circuitList, NULL);
	go(f, MENUS_CIRCUITS);
	f->cursor = f->savedCircuitCursor[circuitBrowserIndex(f->source)][area];
	if (f->cursor >= f->circuitCount) f->cursor = 0;
}

const char *menusRecordOutcome(const MenusFlow *f, int race)
{
	if (!eventAt(f, race)) return NULL;
	const uint8_t flags = f->profile.raceFlags[race];
	if ((flags & FLAG_TARGET) && (flags & FLAG_COMPLETED)) return "Target met";
	if (flags & FLAG_COMPLETED) return "Completed";
	if (flags & FLAG_ATTEMPTED) return "Attempted";
	return NULL;
}

static void buildRecords(MenusFlow *f)
{
	f->recordCount = 0;
	if (f->recordBonusPage) {
		for (int i = 0; f->pack && i < f->pack->bonusCount && f->recordCount < MENUS_MAX_EVENTS; i++)
			f->recordList[f->recordCount++] = i;
		for (int c = 0; f->pack && c < f->pack->chapterCount && f->recordCount < MENUS_MAX_EVENTS; c++)
			f->recordList[f->recordCount++] = MENUS_MAX_BONUSES + c;
		return;
	}
	if (f->recordTimeAttack) {
		for (int i = 0; f->pack && i < f->pack->circuitCount; i++)
			if (f->timeAttackBestMs[i] > 0) f->recordList[f->recordCount++] = i;
		return;
	}
	for (int i = 0; f->pack && i < f->pack->eventCount; i++) {
		int32_t time = f->profile.bestMs[i];
		if ((time > 0 && time < MENUS_NO_TIME) || f->profile.savedHotlapMs[i] > 0 ||
		    (f->profile.raceFlags[i] & FLAG_COMPLETED) || f->profile.recordScoreKnown[i])
			f->recordList[f->recordCount++] = i;
	}
}

static void refreshRecords(MenusFlow *f)
{
	buildRecords(f);
	const int lastPage = f->recordCount ? (f->recordCount - 1) / MENUS_RECORDS_PER_PAGE : 0;
	if (f->recordPage > lastPage) f->recordPage = lastPage;
}

static void openRecords(MenusFlow *f)
{
	refreshRecords(f);
	go(f, MENUS_RECORDS);
	f->cursor = f->recordCount ? MENUS_RECORD_FIRST_EVENT : MENUS_RECORD_BACK;
}

static bool recordPageAvailable(const MenusFlow *f, int page)
{
	return page >= 0 && page * MENUS_RECORDS_PER_PAGE < f->recordCount;
}

const MenusVehicle *menusSelectedVehicle(const MenusFlow *f)
{
	if (!f || !f->pack || f->vehicleChoice<=0 || f->vehicleChoice>f->pack->vehicleCount) return NULL;
	return &f->pack->vehicles[f->vehicleChoice-1];
}

const MenusVehicle *menusRaceVehicle(const MenusFlow *f)
{
	if (!f || !f->trialVehicle) return menusSelectedVehicle(f);
	/* NULL is the per-circuit root selection, even when a different car is owned. */
	return f->trialVehicle == &f->pack->trialRoot ? NULL : f->trialVehicle;
}

bool menusVehiclePath(const MenusFlow *f, const char *root, const char *dir,
                     const char *file, char *out, size_t size)
{
	const MenusVehicle *vehicle=menusRaceVehicle(f);
	int n=vehicle && !vehicle->sharedCircuit ? snprintf(out,size,"%svehicles/%s/%s%s",root,vehicle->slug,dir,file) :
	                snprintf(out,size,"%s%s%s",root,dir,file);
	return n>=0 && (size_t)n<size;
}

bool menusVehicleRegionPath(const MenusVehicle *vehicle, const char *root, const char *circuit,
                           const char *file, char *out, size_t size)
{
	if (!vehicle || !vehicle->sharedCircuit || !circuit) return false;
	const char *space=strchr(circuit,' ');
	if (!space) return false;
	size_t length=(size_t)(space-circuit);
	const char *region=NULL;
	static const struct { const char *area, *region; } areas[] = {
		{"STJAMES","uk"}, {"TRAFALGAR","uk"}, {"WESTMINSTER","uk"},
		{"PACIFIC","sf"}, {"FINANCIAL","sf"}, {"FISHERMANS","sf"},
		{"ASAKUSA","jp"}, {"SHINJUKU","jp"}, {"SHIBUYA","jp"},
	};
	for (unsigned i=0;i<sizeof areas/sizeof areas[0];i++)
		if (strlen(areas[i].area)==length && !memcmp(circuit,areas[i].area,length)) {
			region=areas[i].region;
			break;
		}
	if (!region) return false;
	int n=snprintf(out,size,"%svehicles/%s/%s/%s",root,vehicle->slug,region,file);
	return n>=0 && (size_t)n<size;
}

/* D38 (original 0x8c0136ac): a human player's car takes the region of _DAT_8c1ac248, the disc's EXTRAS.INI HomeCity read once
 * at boot (SANFRAN on the USA disc); only opponents and ghosts take the circuit's city. The pack carries it as the frontend
 * variable HomeCity. A pack without it (or with a city the port has no folder for) gives sf. */
const char *menusHomeRegion(const MenusPack *pack, bool *fromPack)
{
	const char *city = menusVar(pack, "HomeCity", NULL);
	static const struct { const char *city, *region; } cities[] = {{"SANFRAN","sf"}, {"LONDON","uk"}, {"TOKYO","jp"}};
	if (fromPack) *fromPack = false;
	if (city)
		for (unsigned i = 0; i < sizeof cities / sizeof cities[0]; i++)
			if (!strcmp(city, cities[i].city)) {
				if (fromPack) *fromPack = true;
				return cities[i].region;
			}
	return "sf";
}

bool menusPlayerVehicleRegionPath(const MenusVehicle *vehicle, const char *root, const MenusPack *pack,
                                  const char *file, char *out, size_t size)
{
	if (!vehicle || !vehicle->sharedCircuit) return false;
	int n = snprintf(out, size, "%svehicles/%s/%s/%s", root, vehicle->slug, menusHomeRegion(pack, NULL), file);
	return n >= 0 && (size_t)n < size;
}

static bool handicapChoice(const MenusFlow *f)
{
	return f->source == MENUS_SRC_CHAPTER && f->pack && f->selectedEvent >= 0 &&
	    f->selectedEvent < f->pack->eventCount && f->pack->events[f->selectedEvent].mode == EVENT_ONE_ON_ONE;
}

int menusPracticeItem(const MenusFlow *f)
{
	return f->timedRunLimitMs > 0 || f->hotlapTargetMs > 0 || handicapChoice(f) ||
	    (f->source == MENUS_SRC_CHAPTER && (f->requestValue > 0 || evcSelected(f, f->selectedEvent)))
	    ? MENUS_PRERACE_TIMED_COUNT
	                                                                           : MENUS_PRERACE_FREE_DRIVE;
}

int menusPauseGhostItem(const MenusFlow *f)
{
	return menusCheatActive(f, "ADJCAM") ? MENUS_PAUSE_ADJCAM_COUNT : MENUS_PAUSE_COUNT;
}

int menusQuickOppCount(const MenusFlow *f)
{
	if (!f) return 0;
	int n = 0;
	for (int i = 0; i < 5; i++) if (f->quickOppCar[i] >= 0) n++;
	return n;
}

static bool quickCarEligible(const MenusFlow *f, int carIdx)
{
	if (!f || !f->pack || carIdx < 0 || carIdx >= f->pack->carCount) return false;
	for (int g = 0; g < f->pack->carGroupCount && g < CAR_GROUP_MAX; g++) {
		const MenusCarGroup *cg = &f->pack->carGroups[g];
		if (carIdx >= cg->firstCar && carIdx < cg->firstCar + cg->carCount)
			return f->profile.carGroupOpen[g];
	}
	return false;
}

static int32_t quickOppCycle(const MenusFlow *f, int32_t cur, int dir)
{
	if (!f || !f->pack || f->pack->carCount <= 0) return -1;
	int list[CAR_LIST_MAX + 1];
	int n = 0;
	list[n++] = -1;
	for (int i = 0; i < f->pack->carCount && i < CAR_LIST_MAX; i++)
		if (quickCarEligible(f, i)) list[n++] = i;
	if (n <= 1) return -1;
	int pos = 0;
	for (int i = 0; i < n; i++) if (list[i] == cur) { pos = i; break; }
	pos = (pos + (dir < 0 ? -1 : 1) + n) % n;
	return (int32_t)list[pos];
}

void menusQuickAdjust(MenusFlow *f, int row, unsigned pressed)
{
	if (f->state != MENUS_PRERACE || f->source != MENUS_SRC_QUICK ||
	    !(pressed & (MENUS_BTN_A | MENUS_BTN_LEFT | MENUS_BTN_RIGHT))) return;
	const int move = (pressed & MENUS_BTN_LEFT) ? -1 : 1;
	if (row == MENUS_PRERACE_QUICK_LAPS) {
		const int index = quickLapIndex(f->quickLaps);
		f->quickLaps = quickLapCounts[(index + move + QUICK_LAP_OPTIONS) % QUICK_LAP_OPTIONS];
	} else if (row == MENUS_PRERACE_QUICK_TIME) {
		f->quickTimeOfDay = (f->quickTimeOfDay + move + MR_TOD_MAX + 1) % (MR_TOD_MAX + 1);
	} else if (row == MENUS_PRERACE_QUICK_WEATHER) {
		const int choices = MR_WEATHER_MAX - MR_WEATHER_RANDOM + 1;
		f->quickWeather = (f->quickWeather - MR_WEATHER_RANDOM + move + choices) % choices + MR_WEATHER_RANDOM;
	} else if (row >= MENUS_PRERACE_QUICK_OPP1 && row <= MENUS_PRERACE_QUICK_OPP5) {
		const int slot = row - MENUS_PRERACE_QUICK_OPP1;
		/* 0x8c0c6e68: clicking an occupied slot clears it. */
		if ((pressed & MENUS_BTN_A) && f->quickOppCar[slot] >= 0) f->quickOppCar[slot] = -1;
		else f->quickOppCar[slot] = quickOppCycle(f, f->quickOppCar[slot], move);
		f->message = NULL;
	} else if (row == MENUS_PRERACE_QUICK_HANDICAP && menusQuickOppCount(f) == 1) {
		int h = f->quickHandicapSec + move;
		if (h < -60) h = -60;
		if (h > 60) h = 60;
		f->quickHandicapSec = h;
		f->message = NULL;
	}
}

/* 3DS shortcut. Keep the driver's choices. Use distinct unlocked cars before
 * repeating a model when the current garage has fewer than five choices. */
int menusQuickFill(MenusFlow *f)
{
	if (!f->pack || f->state != MENUS_PRERACE || f->source != MENUS_SRC_QUICK) return 0;
	int added = 0, next = 0;
	for (int slot = 0; slot < 5; ++slot) {
		if (f->quickOppCar[slot] >= 0) continue;
		int first = -1;
		for (int i = 0; i < f->pack->carCount && i < CAR_LIST_MAX; ++i) {
			const int car = (next + i) % f->pack->carCount;
			if (!quickCarEligible(f, car)) continue;
			if (first < 0) first = car;
			bool used = false;
			for (int j = 0; j < 5; ++j) used |= f->quickOppCar[j] == car;
			if (!used) { first = car; break; }
		}
		if (first < 0) break;
		f->quickOppCar[slot] = first;
		next = first + 1;
		++added;
	}
	if (added) f->message = NULL;
	return added;
}

static bool demoIsTesting(const char *name)
{
	return name && !strncmp(name, "TESTING", 7);
}

static int nextPublicDemo(const MenusPack *p, int cur, int dir)
{
	if (!p || p->demoCount <= 0) return 0;
	int pub[MENUS_MAX_DEMOS], n = 0;
	for (int i = 0; i < p->demoCount && i < MENUS_MAX_DEMOS; i++)
		if (!demoIsTesting(p->demos[i].name)) pub[n++] = i;
	if (!n) return -1;
	int pos = 0;
	for (int i = 0; i < n; i++) if (pub[i] == cur) { pos = i; break; }
	if (dir != 0) pos = (pos + (dir < 0 ? -1 : 1) + n) % n;
	return pub[pos];
}

/* E24: Options and the idle title both run an AI-only field. Their
 * overlays and destinations on return differ, their race setup does not. */
static void launchPackDemo(MenusFlow *f, int idx, const char *dir, bool attract)
{
	const MenusDemo *d = &f->pack->demos[idx];
	memset(&f->launch, 0, sizeof f->launch);
	for (int i = 0; i < 5; i++) f->launch.quickOppCar[i] = -1;
	f->launch.source = MENUS_SRC_QUICK;
	f->launch.raceIndex = -1;
	f->launch.chapter = -1;
	f->launch.mode = EVENT_STREET_RACE;
	f->launch.laps = 0;
	f->launch.circuitCount = 1;
	f->launch.targetMs = -1;
	f->launch.circuit = d->circuit;
	f->launch.packDir = dir;
	f->launch.watchDemo = true;
	f->launch.demoIndex = idx;
	f->launch.demoMode = attract;
	f->launch.demoTimeoutSec = d->timeoutSec > 0 ? (float)d->timeoutSec : 90.0f;
}

static const char *practicePack(const MenusFlow *f, int stage, MenusPackProbe probe, void *user, const char **dir)
{
	const MenusEvent *event = eventAt(f, f->selectedEvent);
	if (!event || stage < 0 || stage >= event->circuitCount) return "Choose a practice circuit";
	const MenusCircuit *circuit = menusFindCircuit(f->pack, event->circuits[stage]);
	if (!circuit) return "Practice circuit missing from catalog";
	return menusPackStatusBlocker(menusCircuitPackStatus(circuit, probe, user, dir));
}

const char *menusPracticeBlocker(const MenusFlow *f, int stage, MenusPackProbe probe, void *user)
{
	return practicePack(f, stage, probe, user, NULL);
}

int menusCheatList(const MenusFlow *f, int out[MENUS_MAX_CHEATS])
{
	int n = 0;
	for (int i = 0; f->pack && i < f->pack->cheatCount; i++)
		if (f->profile.cheatUnlocked[i]) out[n++] = i;
	return n;
}

const char *menusCheatLabel(const char *code)
{
	if (!code) return "";
	if (!strcmp(code, "CHALL"))  return "Skip Car Challenge";
	if (!strcmp(code, "AUTO"))   return "Unlock All";
	if (!strcmp(code, "TOD"))    return "Time of day";
	if (!strcmp(code, "SILLY"))  return "Stretch view";
	if (!strcmp(code, "GRASS"))  return "Green roads";
	if (!strcmp(code, "BUBBLE")) return "Wobble view";
	if (!strcmp(code, "ADJCAM")) return "Custom camera";
	if (!strcmp(code, "WIDE"))   return "Widescreen";
	return code;
}

bool menusCheatSupported(const MenusFlow *f, int cheat)
{
	if (!f || !f->pack || cheat < 0 || cheat >= f->pack->cheatCount) return false;
	const char *code = f->pack->cheats[cheat];
	return !strcmp(code, "CHALL") || !strcmp(code, "AUTO") || !strcmp(code, "TOD") ||
	       !strcmp(code, "SILLY") || !strcmp(code, "GRASS") || !strcmp(code, "BUBBLE") ||
	       !strcmp(code, "ADJCAM") || !strcmp(code, "WIDE");
}

bool menusCheatActive(const MenusFlow *f, const char *code)
{
	if (!f || !f->pack || !code) return false;
	for (int i = 0; i < f->pack->cheatCount && i < MENUS_MAX_CHEATS; i++) {
		if (!strcmp(f->pack->cheats[i], code)) {
			if (!strcmp(code, "TOD")) return f->cheatHour != 0;
			return f->cheatOn[i];
		}
	}
	return false;
}

void menusCheatsResetAfterRace(MenusFlow *f)
{
	if (!f || !f->pack) return;
	for (int i = 0; i < f->pack->cheatCount && i < MENUS_MAX_CHEATS; i++) {
		const char *code = f->pack->cheats[i];
		if (!strcmp(code, "SILLY") || !strcmp(code, "GRASS") || !strcmp(code, "BUBBLE"))
			f->cheatOn[i] = false;
	}
}

static float stepTenths(float v, int dir, int loT, int hiT)
{
	int t = (int)(v * 10.0f + 0.5f) + dir;
	if (t < loT) t = loT;
	if (t > hiT) t = hiT;
	return (float)t / 10.0f;
}

static int itemCount(const MenusFlow *f)
{
	switch (f->state) {
	case MENUS_SPLASH: case MENUS_TITLE: case MENUS_ENDGAME: return 1;
	case MENUS_CREDITS: return 0;
	case MENUS_ATTRACT: return f->attractReturn == MENUS_OPTIONS ? 2 : 1;
	case MENUS_MODE: return 2;
	case MENUS_HOME: return MENUS_HOME_COUNT;
	case MENUS_INTERNET: return INTERNET_ROWS;
	case MENUS_TRIAL_CREATE: return TRIAL_ROWS;
	case MENUS_TRIAL_SELECT: return f->trials.count + 1;
	case MENUS_SPEED_CAR: return MENUS_SPEED_CARS + 1;
	case MENUS_SPEED_CITY: return MENUS_SPEED_EVENTS + 1;
	case MENUS_GARAGE: return 1+(f->pack ? f->pack->vehicleCount : 0);
	case MENUS_CAR_CHALLENGE: { int cars[CAR_LIST_MAX]; return evcCars(f, cars, CAR_LIST_MAX); }
	case MENUS_CAR_OPTIONS: return f->tintRow ? CAO_WINDOWS_MAX + 1 : f->carRowCount;
	case MENUS_WELCOME: return MENUS_WELCOME_COUNT;
	case MENUS_CHAPTERS: return f->pack ? f->pack->chapterCount : 0;
	case MENUS_EVENTS: return f->eventCount;
	case MENUS_CITY: return f->areaCount;
	case MENUS_CIRCUITS: return f->circuitCount ? f->circuitCount : menusNextOpenArea(f) >= 0;
	case MENUS_PRERACE:
		if (f->source == MENUS_SRC_QUICK) return MENUS_PRERACE_QUICK_COUNT;
		if (f->source == MENUS_SRC_CHAPTER) return menusPracticeItem(f) + 1;
		return MENUS_PRERACE_TA_COUNT;
	case MENUS_PRACTICE_STAGES:
		return f->pack->events[f->selectedEvent].circuitCount + 1;
	case MENUS_PAUSE: {
		int base = menusCheatActive(f, "ADJCAM") ? MENUS_PAUSE_ADJCAM_COUNT : MENUS_PAUSE_COUNT;
		return f->launch.ghostAttack ? base + 1 : base;
	}
	case MENUS_RESULTS: return MENUS_RESULT_COUNT;
	case MENUS_OPTIONS: return MENUS_OPT_COUNT;
	case MENUS_CHEATS: { int cheats[MENUS_MAX_CHEATS]; return menusCheatList(f, cheats) + 1; }
	case MENUS_SETTINGS: return MENUS_SETTING_COUNT;
	case MENUS_RECORDS: {
		int left = f->recordCount - f->recordPage * MENUS_RECORDS_PER_PAGE;
		return MENUS_RECORD_FIRST_EVENT + (left < MENUS_RECORDS_PER_PAGE ? left : MENUS_RECORDS_PER_PAGE);
	}
	case MENUS_RECORD_DETAIL: case MENUS_CONTROLS: return 1;
	case MENUS_CONFIRM: return 2;
	case MENUS_SAVE_SELECT: return MENUS_SAVE_COUNT;
	case MENUS_PLAYER_DETAILS: return MENUS_DETAILS_COUNT;
	case MENUS_NAME_ENTRY: return MENUS_KEY_COUNT;
	case MENUS_FILE_SAVE: return MENUS_FILE_COUNT;
	default: return 0;
	}
}

/* Whether the cursor may rest on item i (retail disabled buttons are skipped by navigation). */
static bool itemSelectable(const MenusFlow *f, int i)
{
	switch (f->state) {
	case MENUS_CHAPTERS: return menusChapterEnabled(f, i);
	case MENUS_EVENTS: return menusEventAvailable(f, f->eventList[i]);
	case MENUS_SETTINGS:
		if (i == MENUS_SETTING_SOUND) return f->settingsSoundAvailable;
		if (i == MENUS_SETTING_MIRROR_DETAIL) return f->settingsDraft.mirror;   /* 0x8c05e4fe */
		return true;
	case MENUS_RECORDS:
		if (i == MENUS_RECORD_PREV) return recordPageAvailable(f, f->recordPage - 1);
		if (i == MENUS_RECORD_NEXT) return recordPageAvailable(f, f->recordPage + 1);
		return true;
	case MENUS_HOME: return i != MENUS_HOME_SAVE || menusHomeSaveShown(f);   /* the original has no such button then */
	case MENUS_FILE_SAVE: return menusFileSaveHas(f, i);
	case MENUS_OPTIONS: return i != MENUS_OPT_RADIO || f->stereoAvailable;
	default: return true;
	}
}

static void raiseCue(MenusFlow *f, MenusCue cue)
{
	if (cue > f->cue) f->cue = cue;
}

MenusCue menusFlowTakeCue(MenusFlow *f)
{
	MenusCue cue = f->cue;
	f->cue = MENUS_CUE_NONE;
	return cue;
}

/* Read once per selection, never once per frame. Launch reads and validates the file again. */
static void refreshTrialPreview(MenusFlow *f)
{
	f->trials.preview = (MenusTrialEntry){0};
	if (f->cursor >= 0 && f->cursor < f->trials.count && f->trialRequest)
		f->trialRequest(f, TRIAL_READ, &f->trials.preview);
}

void menusFlowFocusItem(MenusFlow *f, int item)
{
	if (item < 0 || item >= itemCount(f) || !itemSelectable(f, item)) return;
	if (f->state == MENUS_CHAPTERS && item != f->cursor) raiseCue(f, MENUS_CUE_NAVIGATE);
	f->cursor = item;
	if (f->state == MENUS_TRIAL_SELECT) refreshTrialPreview(f);
	f->scroll = 0;
	f->idleFrames = 0;
}

char menusKeyChar(int cell)
{
	if (cell < 0 || cell >= MENUS_KEY_SPC) return 0;
	if (cell < 26) return (char)('A' + cell);
	if (cell < 52) return (char)('a' + cell - 26);
	return cell < 62 ? (char)('0' + cell - 52) : '!';
}

bool menusFileSaveHas(const MenusFlow *f, int item)
{
	return item >= 0 && item < MENUS_FILE_COUNT && (item != MENUS_FILE_PROCEED || f->fileSaveNew);
}

bool menusDetailsComplete(const MenusFlow *f)
{
	return f->names[0][0] && f->names[1][0] && f->names[2][0];
}

static void openSaveSelect(MenusFlow *f)
{
	go(f, MENUS_SAVE_SELECT);
	f->cursor = f->profileFile ? MENUS_SAVE_LOAD : MENUS_SAVE_CREATE;   /* 0x8c0b5ca0 */
}

static void openFileSave(MenusFlow *f, bool fromNewGame)
{
	f->fileSaveNew = fromNewGame;
	go(f, MENUS_FILE_SAVE);
	f->cursor = MENUS_FILE_SAVE_GAME;
}

void menusFlowProfileDone(MenusFlow *f, bool ok)
{
	const MenusProfileRequest done = f->request;
	f->request = MENUS_PROF_NONE;
	if (done == MENUS_PROF_LOAD) {
		if (ok) { go(f, MENUS_HOME); f->cursor = 0; }
	} else if (done == MENUS_PROF_NEW) {
		if (!ok) return;
		memset(f->names, 0, sizeof f->names);
		go(f, MENUS_PLAYER_DETAILS);
		f->cursor = MENUS_NAME_FIRST;
	} else if (done == MENUS_PROF_SAVE && f->state == MENUS_SAVING) {
		/* After a new game's save the original returns to the save select page (lane 1.4 r02/o-post). */
		if (!ok) openFileSave(f, f->fileSaveNew);
		else if (f->fileSaveNew) openSaveSelect(f);
		else go(f, MENUS_HOME);
	}
}

/* The keyboard's A button (0x8c0c0128). */
static void pressKey(MenusFlow *f)
{
	const size_t n = strlen(f->nameEdit);
	if (f->cursor == MENUS_KEY_END) {
		if (!n) {   /* an empty field gets its default back and the keyboard stays */
			snprintf(f->nameEdit, sizeof f->nameEdit, "%s", f->nameDefault[f->nameField]);
			return;
		}
		snprintf(f->names[f->nameField], sizeof f->names[0], "%s", f->nameEdit);
		snprintf(f->nameDefault[f->nameField], sizeof f->nameDefault[0], "%s", f->nameEdit);
		go(f, MENUS_PLAYER_DETAILS);
		f->cursor = f->nameField;
	} else if (f->cursor == MENUS_KEY_DEL) {
		if (n) f->nameEdit[n - 1] = '\0';
	} else if (n < MENUS_NAME_MAX) {
		f->nameEdit[n] = f->cursor == MENUS_KEY_SPC ? ' ' : menusKeyChar(f->cursor);
		f->nameEdit[n + 1] = '\0';
	}
}

/* The save select grid's own links (read from the built page). */
static void moveSaveSelect(MenusFlow *f, unsigned pressed)
{
	int c = f->cursor;
	if (pressed & MENUS_BTN_UP) c = c >= MENUS_SAVE_LOAD ? (c == MENUS_SAVE_LOAD ? MENUS_SAVE_PREV : c - 1) : (c >= 2 ? c - 2 : c);
	if (pressed & MENUS_BTN_DOWN) c = c >= MENUS_SAVE_LOAD ? (c < MENUS_SAVE_BACK ? c + 1 : c) : (c >= MENUS_SAVE_PREV ? MENUS_SAVE_LOAD : c + 2);
	if ((pressed & MENUS_BTN_LEFT) && c < MENUS_SAVE_LOAD && c > 0) c--;
	if ((pressed & MENUS_BTN_RIGHT) && c < MENUS_SAVE_NEXT) c++;
	f->cursor = c;
}

static void moveKeyboard(MenusFlow *f, unsigned pressed)
{
	int row = f->cursor / MENUS_KEY_COLS, col = f->cursor % MENUS_KEY_COLS;
	if (pressed & MENUS_BTN_UP) row = (row + MENUS_KEY_ROWS - 1) % MENUS_KEY_ROWS;
	if (pressed & MENUS_BTN_DOWN) row = (row + 1) % MENUS_KEY_ROWS;
	if (pressed & MENUS_BTN_LEFT) col = (col + MENUS_KEY_COLS - 1) % MENUS_KEY_COLS;
	if (pressed & MENUS_BTN_RIGHT) col = (col + 1) % MENUS_KEY_COLS;
	f->cursor = row * MENUS_KEY_COLS + col;
}

static void moveCursor(MenusFlow *f, int dir)
{
	int n = itemCount(f);
	for (int c = f->cursor + dir; c >= 0 && c < n; c += dir)
		if (itemSelectable(f, c)) { f->cursor = c; f->scroll = 0; return; }
}

static void startRace(MenusFlow *f, int race, const char *packDir, bool freeDrive)
{
	const MenusEvent *e = eventAt(f, race);
	f->launch = (MenusLaunch){0};
	f->launch.source = f->source;
	f->launch.raceIndex = freeDrive ? -1 : race;
	f->launch.chapter = e ? e->chapter : -1;
	f->launch.circuitIndex = 0;
	f->launch.timedRunCarriedMs = 0;
	f->launch.timedRunCompletedLapsMs = 0;
	f->launch.circuitCount = e ? (unsigned)e->circuitCount : 1;
	f->launch.circuit = launchCircuit(f, race);
	f->launch.packDir = packDir;
	f->launch.freeDrive = freeDrive;
	f->launch.jokerArmed = !freeDrive && f->source == MENUS_SRC_CHAPTER && e && e->chapter >= 0 &&
	                       countedMode(e->mode) && f->jokerArmed;
	f->launch.jokerActive = false;
	f->jokerArmed = false;
	f->launch.hotlapTargetMs = e && e->mode == EVENT_HOTLAP ? f->hotlapTargetMs : 0;
	f->launch.timedRunLimitMs = e && e->mode == EVENT_TIMED_RUN ? f->timedRunLimitMs : 0;
	f->launch.handicapSec = e && e->mode == EVENT_ONE_ON_ONE ? f->handicapSec : 0;
	f->launch.requestValue = e && !freeDrive ? f->requestValue : 0;
	f->launch.quickHour = 0;
	f->launch.rain = f->launch.fog = 0;
	f->launch.quickOppCount = 0;
	for (int i = 0; i < 5; i++) { f->launch.quickOppCar[i] = -1; f->launch.quickOppColour[i] = 0; }
	f->launch.watchDemo = false;
	f->launch.demoIndex = -1;
	f->launch.demoTimeoutSec = 0.0f;
	f->launch.ghostAttack = f->source == MENUS_SRC_TIMEATTACK && !freeDrive && f->ghostEnabled;
	f->launch.ghostSolid = f->ghostSolid;
	if (f->source == MENUS_SRC_QUICK && !freeDrive) {
		int32_t rain, fog;
		mrQuickWeather(f->quickWeather, &f->randState, &rain, &fog);
		f->launch.quickHour = f->quickTimeOfDay;
		f->launch.rain = rain;
		f->launch.fog = fog;
		for (int i = 0; i < 5; i++) {
			if (f->quickOppCar[i] >= 0) {
				f->launch.quickOppCar[f->launch.quickOppCount] = f->quickOppCar[i];
				f->launch.quickOppColour[f->launch.quickOppCount] = f->quickOppColour[i];
				f->launch.quickOppCount++;
			}
		}
		if (f->launch.quickOppCount == 1) f->launch.handicapSec = f->quickHandicapSec;
	}
	if (e) {
		f->launch.mode = e->mode;
		f->launch.laps = e->circuitLaps[0] ? e->circuitLaps[0] : e->laps;
		f->launch.targetMs = e->timeMs;
		/* 0x8c01b68e: attempt sets 3 and clears completed/target/joker */
		if (!freeDrive) f->profile.raceFlags[race] = (uint8_t)((f->profile.raceFlags[race] | 3u) & ~(FLAG_COMPLETED | FLAG_TARGET | FLAG_JOKER));
	} else {
		f->launch.mode = f->source == MENUS_SRC_TIMEATTACK ? EVENT_TIME_ATTACK :
		                 (f->launch.quickOppCount == 1 && !freeDrive ? EVENT_ONE_ON_ONE : EVENT_STREET_RACE);
		f->launch.laps = f->source == MENUS_SRC_TIMEATTACK ? 0 : menusQuickLapCount(f->quickLaps);
		f->launch.targetMs = -1;
	}
	go(f, MENUS_RACE);
}

static MenusState trialReturn(const MenusLaunch *launch)
{
	return launch->trialKind == MENUS_TRIAL_SPEED ? MENUS_SPEED_CITY : MENUS_TRIAL_SELECT;
}

static MenusAction launchTrial(MenusFlow *f, bool speed)
{
	MenusTrialEntry e = {0};
	const char *why = f->trialRequest(f, speed ? TRIAL_BORROW : TRIAL_READ, &e);
	if (why) { f->message = why; return MENUS_ACT_NONE; }
	if (!e.vehicle || e.circuit < 0 || e.circuit >= f->pack->circuitCount ||
	    (unsigned)e.weather > MR_WEATHER_MAX) {
		f->message = "Trial data unavailable";
		return MENUS_ACT_NONE;
	}
	/* Probe the loan itself. Neither a locked course nor an unowned model in the
	 * regular browsers prevents a loan, but the installed assets must be readable. */
	const char *dir = NULL;
	f->trialVehicle = e.vehicle;
	why = menusPackStatusBlocker(menusCircuitPackStatus(&f->pack->circuits[e.circuit], f->probe, f->probeUser, &dir));
	if (why) {
		f->trialVehicle = NULL;
		f->message = why;
		return MENUS_ACT_NONE;
	}
	int city = f->cursor;
	f->source = MENUS_SRC_TIMEATTACK;
	f->selectedCircuit = e.circuit;
	startRace(f, -1, dir, false);
	f->launch.trialKind = speed ? MENUS_TRIAL_SPEED : MENUS_TRIAL_FILE;
	f->launch.speedCity = speed ? city : -1;
	f->launch.trialCar = e.car;
	f->launch.ghostAttack = false;
	int32_t rain, fog;
	mrWeatherSplit(e.weather, 0, &rain, &fog);
	f->launch.rain = rain;
	f->launch.fog = fog;
	return MENUS_ACT_START_RACE;
}

static int nextTrialCar(const MenusFlow *f, int slot, int step)
{
	for (int i = 0; i < SAVES_GARAGE_SLOTS; i++) {
		slot = (slot + step + SAVES_GARAGE_SLOTS) % SAVES_GARAGE_SLOTS;
		if (slot < f->profile.garageUsable && f->profile.garageCar[slot] >= 0) return slot;
	}
	return -1;
}

static void nextTrialName(MenusTrials *t)
{
	int start = t->name[0] == 'T' && t->name[1] >= '0' && t->name[1] <= '9' &&
	            t->name[2] >= '0' && t->name[2] <= '9' ? (t->name[1] - '0') * 10 + t->name[2] - '0' : 0;
	for (int i = 1; i <= 100; i++) {
		int n = (start + i) % 100;
		t->name[0] = 'T'; t->name[1] = '0' + n / 10; t->name[2] = '0' + n % 10; t->name[3] = 0;
		int j = 0;
		while (j < t->count && strcmp(t->files[j], t->name)) j++;
		if (j == t->count) return;
	}
}

static void trialPage(MenusFlow *f, bool create)
{
	if (!f->trialRequest) { f->message = "Trial storage unavailable"; return; }
	MenusTrials *t = &f->trials;
	if (create && (f->profile.garageSlot < 0 || f->profile.ownedCount < 1)) {
		f->message = "Win a car in Your Garage first";
		return;
	}
	if (create && !f->saveEnabled) { f->message = "Trial storage unavailable"; return; }
	f->message = f->trialRequest(f, TRIAL_LIST, NULL);
	if (f->message) return;
	if (create) {
		t->circuit = -1;
		t->slot = f->profile.garageSlot;
		t->letter = t->weather = 0;
		t->picking = false;
		nextTrialName(t);
	}
	go(f, create ? MENUS_TRIAL_CREATE : MENUS_TRIAL_SELECT);
	f->cursor = 0;
	if (!create) refreshTrialPreview(f);
}

static void trialCreateStep(MenusFlow *f, bool a, bool b, unsigned pressed)
{
	MenusTrials *t = &f->trials;
	if (b || (a && f->cursor == TRIAL_BACK)) { go(f, MENUS_INTERNET); return; }
	int step = (pressed & MENUS_BTN_LEFT) ? -1 : 1;
	bool turn = (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT)) != 0;
	if (pressed) f->message = NULL;
	if (f->cursor == TRIAL_CIRCUIT && a) {
		t->picking = true;
		openCity(f, MENUS_SRC_TIMEATTACK);
	} else if (f->cursor == TRIAL_WEATHER && (turn || a)) {
		t->weather = (t->weather + step + MR_WEATHER_MAX + 1) % (MR_WEATHER_MAX + 1);
	} else if (f->cursor == TRIAL_CAR && (turn || a)) {
		int slot = nextTrialCar(f, t->slot, step);
		if (slot >= 0 && slot != t->slot) t->slot = slot;
		else f->message = "This is your only garage car";
	} else if (f->cursor == TRIAL_NAME) {
		if (pressed & MENUS_BTN_L) t->letter = (t->letter + 2) % 3;
		if (pressed & MENUS_BTN_R) t->letter = (t->letter + 1) % 3;
		if (a) nextTrialName(t);
		if (turn) {
			const char keys[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
			const char *at = strchr(keys, t->name[t->letter]);
			if (at) t->name[t->letter] = keys[(at - keys + 36 + step) % 36];
		}
	} else if (f->cursor == TRIAL_SAVE && a) {
		const char *why = f->trialRequest(f, TRIAL_WRITE, NULL);
		if (why) { f->message = why; return; }
		trialPage(f, false);
		if (f->state == MENUS_TRIAL_SELECT) {
			for (int i = 0; i < t->count; i++) if (!strcmp(t->files[i], t->name)) menusFlowFocusItem(f, i);
			f->message = "Trial saved. Select to drive";
		}
	}
}

const char *menusFlowAdvanceTimedRun(MenusFlow *f)
{
	const MenusEvent *e = eventAt(f, f->launch.raceIndex);
	unsigned next = f->launch.circuitIndex + 1;
	if (!e || menusChapterRulesBlocker(e) || next >= (unsigned)e->circuitCount ||
	    !e->circuitLaps[next] || e->circuitLaps[next] > EVENT_MAX_LAPS)
		return "Next circuit of the series is invalid";
	const MenusCircuit *c = menusFindCircuit(f->pack, e->circuits[next]);
	const char *dir = NULL;
	if (!c) return "Next circuit is not in the route catalog";
	const char *why = menusPackStatusBlocker(menusCircuitPackStatus(c, f->probe, f->probeUser, &dir));
	if (why) return why;

	f->launch.circuitIndex = next;
	f->launch.circuit = c->circuit;
	f->launch.packDir = dir;
	f->launch.laps = e->circuitLaps[next];
	return NULL;
}

MenusState menusDemoReturn(const MenusLaunch *launch)
{
	if (launch->demoMode) return MENUS_TITLE;
	return launch->exhibition ? MENUS_GARAGE : launch->demoIndex >= 0 ? MENUS_OPTIONS : MENUS_PRERACE;
}

void menusFlowLoadFailed(MenusFlow *f, const char *message)
{
	if (f->state != MENUS_RACE) return;
	/* A demo launched from Options has no Chapter event to show on the pre-race page. */
	MenusState selection = MENUS_PRERACE;
	if (f->launch.trialKind) selection = trialReturn(&f->launch);
	else if (f->launch.watchDemo) selection = menusDemoReturn(&f->launch);
	else if (f->launch.freeDrive && f->prev == MENUS_PRACTICE_STAGES) selection = MENUS_PRACTICE_STAGES;
	go(f, selection);
	f->message = message;
}

void menusFlowPause(MenusFlow *f)
{
	if (f->state != MENUS_RACE) return;
	go(f, MENUS_PAUSE);
	f->cursor = MENUS_PAUSE_RESUME;
}

static int raceFlagCount(const MenusProfile *pr, const MenusPack *pack)
{
	int n = 0;
	for (int i = 0; pack && i < pack->eventCount; i++) n += (pr->raceFlags[i] & FLAG_AVAILABLE) != 0;
	return n;
}

void menusFlowRaceFinished(MenusFlow *f, const MenusRaceResult *r)
{
	if (f->state != MENUS_RACE && f->state != MENUS_PAUSE && f->state != MENUS_CONFIRM) return;
	f->result = *r;
	int circuit = f->selectedCircuit;
	if (f->launch.source == MENUS_SRC_TIMEATTACK && f->launch.trialKind != MENUS_TRIAL_SPEED && f->pack && circuit >= 0 &&
	    circuit < f->pack->circuitCount && r->finished && !r->abandoned && !r->timedOut &&
	    r->bestLapMs > 0 && r->bestLapMs < MENUS_NO_TIME) {
		int32_t *best = &f->timeAttackBestMs[circuit];
		if (*best == 0 || r->bestLapMs < *best) *best = r->bestLapMs;
	}
	f->resultTargetMet = f->resultNewRace = f->resultChapterDone = f->resultFinalChapter = false;
	f->resultUnlockedCar = NULL;
	f->resultBonus = f->resultBonusReward = NULL;
	f->resultUnlocked = 0;
	int race = f->launch.raceIndex;
	const MenusEvent *e = eventAt(f, race);
	if (e && r->finished && !r->abandoned && !r->stageComplete) {
		uint8_t *flags = &f->profile.raceFlags[race];
		*flags |= FLAG_COMPLETED;
		if (r->objectiveKnown && r->objectiveMet) { *flags |= FLAG_TARGET; f->resultTargetMet = true; }
		if (r->bestLapMs > 0 && r->bestLapMs < f->profile.bestMs[race]) f->profile.bestMs[race] = r->bestLapMs;
		if (r->kudos > f->profile.raceKudos[race]) f->profile.raceKudos[race] = r->kudos;
		int before = raceFlagCount(&f->profile, f->pack), hi = f->profile.highestChapter;
		recomputeKudos(&f->profile, f->pack);
		menusApplyUnlocks(&f->profile, f->pack);
		f->resultUnlocked = raceFlagCount(&f->profile, f->pack) - before;
		f->resultNewRace = f->resultUnlocked > 0;
		f->resultChapterDone = f->profile.highestChapter > hi;
		/* fsessCommitResult decides Endgame from the verified chapter change. */
	}
	go(f, MENUS_RESULTS);
	f->cursor = MENUS_RESULT_CONTINUE;
}

static void homeSelect(MenusFlow *f)
{
	const char *reason = homeBlocker(f, (MenusHomeItem)f->cursor);
	if (reason) {
		f->message = reason;
		return;
	}
	switch (f->cursor) {
	case MENUS_HOME_GARAGE:
		go(f, MENUS_GARAGE);
		f->cursor = f->vehicleChoice;
		if (f->profile.ownedCount > 0 && menusGarageOwnedSlot(f, f->cursor) < 0) {
			int count = 1 + (f->pack ? f->pack->vehicleCount : 0);
			for (int i = 0; i < count; i++) {
				if (menusGarageOwnedSlot(f, i) >= 0) { f->cursor = i; break; }
			}
		}
		break;
	case MENUS_HOME_STREET:
		f->source = MENUS_SRC_CHAPTER;
		go(f, MENUS_WELCOME);
		f->cursor = MENUS_WELCOME_CONTINUE;
		break;
	case MENUS_HOME_TIMEATTACK: openCity(f, MENUS_SRC_TIMEATTACK); break;
	case MENUS_HOME_QUICK: openCity(f, MENUS_SRC_QUICK); break;
	case MENUS_HOME_INTERNET: go(f, MENUS_INTERNET); break;
	case MENUS_HOME_OPTIONS: go(f, MENUS_OPTIONS); break;
	case MENUS_HOME_QUIT: confirm(f, MENUS_CONFIRM_QUIT_GAME, MENUS_TITLE, MENUS_HOME); break;
	default: break;
	}
}

static MenusAction preraceSelect(MenusFlow *f, bool freeDrive, int practiceStage)
{
	int race = f->source == MENUS_SRC_CHAPTER ? f->selectedEvent : -1;
	const char *packDir = NULL;
	const char *why = freeDrive && race >= 0
		? practicePack(f, practiceStage, f->probe, f->probeUser, &packDir)
		: eventBlocker(f, race, f->probe, f->probeUser, &packDir, NULL);
	if (why) { f->message = why; return MENUS_ACT_NONE; }
	startRace(f, race, packDir, freeDrive);
	if (freeDrive && race >= 0) {
		f->launch.circuit = f->pack->events[race].circuits[practiceStage];
		f->launch.circuitCount = 1;
		f->launch.timedRunLimitMs = 0;
	}
	return MENUS_ACT_START_RACE;
}

static MenusState listPage(const MenusFlow *f)
{
	if (evcSelected(f, f->selectedEvent) || (f->source == MENUS_SRC_CHAPTER && f->launch.mode == EVENT_CAR_CHALLENGE &&
	    f->launch.raceIndex == f->selectedEvent)) return MENUS_GARAGE;
	return f->source == MENUS_SRC_CHAPTER ? MENUS_EVENTS : MENUS_CIRCUITS;
}

static MenusAction benchmarkBlocked(MenusFlow *flow, const char *reason)
{
	flow->message = reason;
	return MENUS_ACT_EXIT_APP;
}

static unsigned benchmarkSelect(int cursor, int target)
{
	if (cursor == target) return MENUS_BTN_A;
	return cursor < target ? MENUS_BTN_DOWN : MENUS_BTN_UP;
}

MenusAction menusFlowChapterBenchmarkStep(MenusFlow *f, int race)
{
	const MenusEvent *event = eventAt(f, race);
	if (!event || event->chapter < 0 || event->chapter >= f->pack->chapterCount)
		return benchmarkBlocked(f, "benchmark event has no valid chapter");
	const MenusChapter *chapter = &f->pack->chapters[event->chapter];
	int slot = race - chapter->firstRace;
	if (slot < 0 || slot >= chapter->raceCount)
		return benchmarkBlocked(f, "benchmark event is outside its chapter list");

	unsigned pressed;
	switch (f->state) {
	case MENUS_BOOT: {
		if (!menusHomeEnabled(f, MENUS_HOME_STREET))
			return benchmarkBlocked(f, "benchmark needs a saved garage selection");
		if (!menusChapterEnabled(f, event->chapter))
			return benchmarkBlocked(f, "benchmark chapter is locked");
		const char *reason = menusEventBlocker(f, race);
		if (reason) return benchmarkBlocked(f, reason);
		pressed = 0;
		break;
	}
	case MENUS_SPLASH: case MENUS_WELCOME: pressed = MENUS_BTN_A; break;
	case MENUS_TITLE: pressed = MENUS_BTN_START; break;
	case MENUS_MODE: pressed = benchmarkSelect(f->cursor, 0); break;
	case MENUS_HOME: pressed = benchmarkSelect(f->cursor, MENUS_HOME_STREET); break;
	case MENUS_CHAPTERS: pressed = benchmarkSelect(f->cursor, event->chapter); break;
	case MENUS_EVENTS:
		if (f->chapter != event->chapter || slot >= f->eventCount || f->eventList[slot] != race)
			return benchmarkBlocked(f, "benchmark event is absent from the selected chapter");
		pressed = benchmarkSelect(f->cursor, slot);
		break;
	case MENUS_PRERACE:
		if (f->source != MENUS_SRC_CHAPTER || f->selectedEvent != race)
			return benchmarkBlocked(f, "benchmark pre-race selection disagrees with request");
		pressed = benchmarkSelect(f->cursor, MENUS_PRERACE_START);
		break;
	default:
		return benchmarkBlocked(f, "unexpected page during benchmark selection");
	}
	MenusState state = f->state;
	int cursor = f->cursor, splash = f->splashIndex;
	MenusAction action = menusFlowStep(f, pressed);
	/* Benchmark captures compare against the nominal packet target. */
	if (action == MENUS_ACT_START_RACE) f->launch.hotlapTargetMs = 0;
	if (action == MENUS_ACT_NONE && state == f->state && cursor == f->cursor && splash == f->splashIndex)
		return benchmarkBlocked(f, f->message ? f->message : "menu rejected benchmark input");
	return action;
}

static uint8_t adjustVolume(uint8_t level, unsigned pressed)
{
	if (pressed & MENUS_BTN_LEFT) return level > 0 ? level - 1 : 0;
	if (pressed & MENUS_BTN_RIGHT) return level < 10 ? level + 1 : 10;
	return level == 10 ? 0 : level + 1;
}

MenusAction menusFlowStep(MenusFlow *f, unsigned pressed)
{
	f->frames++;
	f->idleFrames = pressed ? 0 : f->idleFrames + 1;
	const int cursorBefore = f->cursor;
	if (f->state == MENUS_SAVE_SELECT) moveSaveSelect(f, pressed);
	else if (f->state == MENUS_NAME_ENTRY) moveKeyboard(f, pressed);
	else {
		if (pressed & MENUS_BTN_UP) moveCursor(f, -1);
		if (pressed & MENUS_BTN_DOWN) moveCursor(f, 1);
	}
	/* The cursor actually moved on the Chapter list (a locked chapter or the list end moves nothing: no cue). */
	if (f->state == MENUS_CHAPTERS && f->cursor != cursorBefore) raiseCue(f, MENUS_CUE_NAVIGATE);
	bool a = (pressed & MENUS_BTN_A) != 0, b = (pressed & MENUS_BTN_B) != 0;

	switch (f->state) {
	case MENUS_BOOT:
		go(f, (pressed & MENUS_BTN_START) || menusVarInt(f->pack, "SkipIntroScreens", 0) ? MENUS_TITLE : MENUS_SPLASH);
		f->splashIndex = 0;
		break;
	case MENUS_SPLASH:
		if (pressed & MENUS_BTN_START) go(f, MENUS_TITLE);
		else if (a || f->frames >= MENUS_SPLASH_FRAMES) {
			f->frames = 0;
			if (++f->splashIndex >= MENUS_SPLASH_PAGES) go(f, MENUS_TITLE);
		}
		break;
	case MENUS_TITLE:
		if (pressed & MENUS_BTN_SELECT) return MENUS_ACT_EXIT_APP;   /* port-only exit */
		if (a || (pressed & MENUS_BTN_START)) { go(f, MENUS_MODE); f->cursor = 0; break; }
		if (f->pack && f->pack->demoCount &&
		    f->idleFrames >= (unsigned)menusVarInt(f->pack, "RunDemo", 1800)) {
			const int idx = nextPublicDemo(f->pack, f->demoIndex, 0);
			if (idx < 0) { f->idleFrames = 0; break; }
			f->demoIndex = idx;
			f->attractReturn = MENUS_TITLE;
			go(f, MENUS_ATTRACT);
		}
		break;
	case MENUS_ATTRACT: {
		if (!f->pack || !f->pack->demoCount || nextPublicDemo(f->pack, f->demoIndex, 0) < 0) {
			go(f, f->attractReturn);
			break;
		}
		if (f->attractReturn == MENUS_OPTIONS) {
			if (b || (a && f->cursor == 1)) { go(f, MENUS_OPTIONS); break; }
			if (pressed & MENUS_BTN_LEFT) f->demoIndex = nextPublicDemo(f->pack, f->demoIndex, -1);
			else if (pressed & MENUS_BTN_RIGHT) f->demoIndex = nextPublicDemo(f->pack, f->demoIndex, 1);
			else if (a && f->cursor == 0) {
				const int idx = nextPublicDemo(f->pack, f->demoIndex, 0);
				f->demoIndex = idx;
				const MenusDemo *d = &f->pack->demos[idx];
				const MenusCircuit *k = menusFindCircuit(f->pack, d->circuit);
				const char *dir = NULL;
				const char *why = k ? menusPackStatusBlocker(menusCircuitPackStatus(k, f->probe, f->probeUser, &dir))
				                    : "Demo circuit not in catalog";
				if (why) { f->message = why; break; }
				launchPackDemo(f, idx, dir, false);
				go(f, MENUS_RACE);
				return MENUS_ACT_START_RACE;
			}
			break;
		}
		/* V15: idle Title attract — if a DEMOS.INI circuit is installed on SD, launch it live through raceSession (0x8c01c9c0). */
		if (f->frames == 1 && !pressed) {
			for (int k = 0; k < f->pack->demoCount; k++) {
				int idx = (f->demoIndex + k) % f->pack->demoCount;
				const MenusDemo *d = &f->pack->demos[idx];
				if (d->timeoutSec <= 0 || demoIsTesting(d->name)) continue;
				const char *dir = menusCircuitPackDir(f, d->circuit);
				if (!dir) continue;
				launchPackDemo(f, idx, dir, true);
				f->demoIndex = nextPublicDemo(f->pack, idx, 1);
				return MENUS_ACT_START_DEMO;
			}
		}
		int timeout = f->pack->demos[f->demoIndex % f->pack->demoCount].timeoutSec * 60;
		if (pressed || f->frames >= (unsigned)timeout) {
			f->demoIndex = nextPublicDemo(f->pack, f->demoIndex, 1);
			go(f, f->attractReturn);
		}
		break;
	}
	case MENUS_ENDGAME:
		/* 0x8c0c4e44 -> 0x8c0c4de8: A or START enters Credits (0x8c0e21d6). */
		if (a || (pressed & MENUS_BTN_START)) {
			f->creditsLineCount = 0;
			go(f, MENUS_CREDITS);
		}
		break;
	case MENUS_CREDITS:
		/* 0x8c0e21d6: unskippable in retail; menus_3ds.c steps menusCreditsStep and returns to MENUS_CHAPTERS. */
		break;
	case MENUS_MODE:
		if (b) go(f, MENUS_TITLE);
		else if (a && f->cursor == 0) {
			if (f->profilePages) openSaveSelect(f);
			else go(f, MENUS_HOME);
		}
		else if (a) f->message = "multiplayer is not ported";
		break;
	case MENUS_HOME:
		if (b) {
			confirm(f, MENUS_CONFIRM_QUIT_GAME, MENUS_TITLE, MENUS_HOME);
			break;
		}
		if (a && f->cursor == MENUS_HOME_SAVE && menusHomeEnabled(f, MENUS_HOME_SAVE)) {
			if (!f->profilePages) return MENUS_ACT_SAVE_GAME;
			openFileSave(f, false);   /* 0x8c05f440 */
			break;
		}
		if (a) homeSelect(f);
		break;
	case MENUS_SAVE_SELECT:
		if (b) {   /* from a cell back to LOAD GAME, from a button back to Game Mode Select */
			if (f->cursor < MENUS_SAVE_PREV) f->cursor = MENUS_SAVE_LOAD;
			else go(f, MENUS_MODE);
		} else if (!a) break;
		else if (f->cursor == MENUS_SAVE_CELL && f->profileFile) f->request = MENUS_PROF_LOAD;
		else if (f->cursor == MENUS_SAVE_LOAD && f->profileFile) f->cursor = MENUS_SAVE_CELL;
		else if (f->cursor == MENUS_SAVE_CREATE) f->request = MENUS_PROF_NEW;
		else if (f->cursor == MENUS_SAVE_BACK) go(f, MENUS_MODE);
		break;
	case MENUS_PLAYER_DETAILS:
		if (b) openSaveSelect(f);
		else if (a && f->cursor < MENUS_DETAILS_CONTINUE) {
			f->nameField = f->cursor;
			snprintf(f->nameEdit, sizeof f->nameEdit, "%s", f->names[f->nameField]);
			go(f, MENUS_NAME_ENTRY);
			f->cursor = MENUS_KEY_END;
		} else if (a && menusDetailsComplete(f)) {
			confirm(f, MENUS_CONFIRM_KNOWN_AS, MENUS_FILE_SAVE, MENUS_PLAYER_DETAILS);
		}
		break;
	case MENUS_NAME_ENTRY:   /* the original has no way back but END */
		if (a) pressKey(f);
		break;
	case MENUS_FILE_SAVE:
		if (b || (a && f->cursor == MENUS_FILE_BACK)) {
			if (f->fileSaveNew) openSaveSelect(f);
			else go(f, MENUS_HOME);
		} else if (a && f->cursor == MENUS_FILE_SAVE_GAME) {
			if (f->profileFile) confirm(f, MENUS_CONFIRM_OVERWRITE, MENUS_SAVING, MENUS_FILE_SAVE);
			else go(f, MENUS_SAVING);
		} else if (a && f->cursor == MENUS_FILE_PROCEED) {
			confirm(f, MENUS_CONFIRM_NO_SAVE, MENUS_HOME, MENUS_FILE_SAVE);
		} else if (a && f->cursor == MENUS_FILE_MANAGER) f->message = "the file manager is not ported";
		break;
	case MENUS_SAVING:   /* the page is shown, then the caller writes the card */
		if (f->frames >= 30 && f->request == MENUS_PROF_NONE) f->request = MENUS_PROF_SAVE;
		break;
	case MENUS_CAR_CHALLENGE:
		if (b) go(f, MENUS_GARAGE);
		else if (a) {
			int cars[CAR_LIST_MAX];
			if (f->cursor < evcCars(f, cars, CAR_LIST_MAX) && evcBegin(f, cars[f->cursor])) openCarOptions(f);
		}
		break;
	case MENUS_CAR_OPTIONS:
		if (f->tintRow) {
			if (a || b) {
				if (!b) caoRowApply(&f->carRec, &f->carDef, CAO_ROW_WINDOWS, f->cursor, NULL);
				f->cursor = f->tintRow - 1;
				f->tintRow = 0;
			}
		} else if (b) go(f, MENUS_CAR_CHALLENGE);
		else carOptionsStep(f, a, pressed);
		break;
	case MENUS_GARAGE:
		evcCancel(f);
		f->carRecStaged = false;
		if ((pressed & MENUS_BTN_Y) && f->pack) {
			int cars[CAR_LIST_MAX];
			if (!evcCars(f, cars, CAR_LIST_MAX))
				f->message = f->pack->carCount ? "No car challenge is open" : "Car list needs a rebuilt frontend pack";
			else go(f, MENUS_CAR_CHALLENGE);
			break;
		}
		if ((pressed & MENUS_BTN_SELECT) && f->pack && f->pack->carCount) {
			/* EXHIBITION (handler 0x8c0c6c5a): two AI cars of the browsed car on a random demo circuit. */
			const char *circuit = NULL, *dir;
			float timeout = 0;
			int hour = 0;
			const int car = garageRowCarIndex(f, f->cursor);
			if (car < 0) f->message = "Select a car for the exhibition";
			else if (!f->exhibition || !f->exhibition(f, car, &circuit, &timeout, &hour)) f->message = "Cannot find demo TESTING";
			else if (!(dir = menusCircuitPackDir(f, circuit))) f->message = "Demo circuit not in catalog";
			else {
				memset(&f->launch, 0, sizeof f->launch);
				for (int i = 0; i < 5; i++) f->launch.quickOppCar[i] = -1;
				f->launch.source = MENUS_SRC_QUICK;
				f->launch.raceIndex = -1;
				f->launch.chapter = -1;
				f->launch.mode = EVENT_STREET_RACE;
				f->launch.circuitCount = 1;
				f->launch.targetMs = -1;
				f->launch.circuit = circuit;
				f->launch.packDir = dir;
				f->launch.watchDemo = true;
				f->launch.exhibition = true;
				f->source = MENUS_SRC_QUICK;           /* the demo, like a Quick Race watch demo, has no chapter event behind it */
				f->launch.demoIndex = -1;
				f->launch.demoTimeoutSec = timeout;
				f->launch.quickHour = hour;            /* 0x8c012378: forced demo hour 1..24 (citytime takes it % 24) */
				go(f, MENUS_RACE);
				return MENUS_ACT_START_RACE;
			}
			break;
		}
		if ((pressed & MENUS_BTN_X) && f->pack && f->pack->carCount) {
			int slot = menusGarageOwnedSlot(f, f->cursor);
			if (slot < 0) {
				f->message = f->profile.ownedCount > 0 ? "Select an owned car to discard" : "No owned car to discard";
			} else {
				f->discardSlot = slot;
				f->discardLoss = f->profile.garageDiscardLoss[slot];
				confirm(f, MENUS_CONFIRM_DISCARD_CAR, MENUS_GARAGE, MENUS_GARAGE);
			}
			break;
		}
		if (f->pack && f->pack->vehicleCount) {
			int page=(pressed & MENUS_BTN_R ? 1 : 0) - (pressed & MENUS_BTN_L ? 1 : 0);
			int target=f->cursor+page*8;
			if (target<0) target=0;
			if (target>f->pack->vehicleCount) target=f->pack->vehicleCount;
			if (page) menusFlowFocusItem(f,target);
		}
		if (a) {
			const bool enforce = (f->profile.ownedCount > 0 || f->profile.carsEarned > 0) &&
			                     f->pack && f->pack->carCount > 0;
			if (enforce) {
				int slot = menusGarageOwnedSlot(f, f->cursor);
				if (slot < 0) {
					f->message = "Earn this car in Car Challenge first";
					break;
				}
				f->profile.garageSlot = slot;
			} else if (f->profile.garageSlot == -1) {
				f->profile.garageSlot = 0;
			}
			f->vehicleChoice = f->cursor;
			f->vehicleChoiceConfirmed = true;
			f->vehicleSelectionMissing = false;
			go(f, MENUS_HOME);
		}
		else if (b) go(f, MENUS_HOME);
		break;
	case MENUS_WELCOME:
		if (a && f->cursor == MENUS_WELCOME_CONTINUE) { go(f, MENUS_CHAPTERS); f->cursor = f->profile.currentChapter; }
		else if (b || (a && f->cursor == MENUS_WELCOME_BACK)) go(f, MENUS_HOME);
		break;
	case MENUS_CHAPTERS:
		if (b) go(f, MENUS_HOME);
		else if (a && menusChapterEnabled(f, f->cursor)) {
			raiseCue(f, MENUS_CUE_SELECT);
			f->profile.currentChapter = f->cursor;           /* +0x3b0 */
			f->savedCursor[MENUS_CHAPTERS] = f->cursor;
			if (f->pack->chapters[f->cursor].raceCount) openEvents(f, f->cursor);
		}
		break;
	case MENUS_EVENTS:
		f->savedEventCursor[f->chapter] = f->cursor;
		if (b) { go(f, MENUS_CHAPTERS); f->cursor = f->chapter; }
		else if (a && f->eventCount && menusEventAvailable(f, f->eventList[f->cursor])) {
			f->selectedEvent = f->eventList[f->cursor];
			const MenusEvent *e = eventAt(f, f->selectedEvent);
			const MenusEventTimes times = menusEventTimes(f, f->selectedEvent);
			f->timedRunDefaultMs = times.timedRunDefaultMs;
			f->hotlapDefaultMs = times.hotlapDefaultMs;
			f->timedRunLimitMs = times.timedRunLimitMs;
			f->hotlapTargetMs = times.hotlapTargetMs;
			f->handicapSec = e && e->mode == EVENT_ONE_ON_ONE ? f->profile.savedHandicap[f->selectedEvent] : 0;
			EvpChoice request;
			f->requestValue = e && !menusChapterRulesBlocker(e) &&
			    evpChoice(e, !f->settings.metric, f->profile.raceFlags[f->selectedEvent],
			              f->profile.savedRequest[f->selectedEvent], &request) ? request.value : 0;
			go(f, MENUS_PRERACE);
		}
		break;
	case MENUS_INTERNET:
		if (b || (a && f->cursor == INTERNET_BACK)) go(f, MENUS_HOME);
		else if (a && f->cursor == INTERNET_SPEED) go(f, MENUS_SPEED_CAR);
		else if (a && f->cursor == INTERNET_BROWSER) f->message = "Online play unavailable";
		else if (a) trialPage(f, f->cursor == INTERNET_CREATE);
		else if (pressed) f->message = NULL;
		break;
	case MENUS_SPEED_CAR:
		if (b || (a && f->cursor == MENUS_SPEED_CARS)) go(f, MENUS_INTERNET);
		else if (a) {
			f->trials.speedCar = f->cursor;
			go(f, MENUS_SPEED_CITY);
		}
		break;
	case MENUS_SPEED_CITY:
		if (b || (a && f->cursor == MENUS_SPEED_EVENTS)) go(f, MENUS_SPEED_CAR);
		else if (a) return launchTrial(f, true);
		else if (pressed) f->message = NULL;
		break;
	case MENUS_TRIAL_SELECT:
		if (f->cursor != cursorBefore) refreshTrialPreview(f);
		if (b || (a && f->cursor == f->trials.count)) go(f, MENUS_INTERNET);
		else if (a) return launchTrial(f, false);
		else if (pressed) f->message = NULL;
		break;
	case MENUS_TRIAL_CREATE:
		trialCreateStep(f, a, b, pressed);
		break;
	case MENUS_CITY:
		f->savedCityCursor[circuitBrowserIndex(f->source)] = f->cursor;
		if (b) {
			go(f, f->trials.picking ? MENUS_TRIAL_CREATE : MENUS_HOME);
			f->trials.picking = false;
		} else if (a && f->areaCount) openCircuits(f, f->cursor);
		break;
	case MENUS_CIRCUITS:
		f->savedCircuitCursor[circuitBrowserIndex(f->source)][f->area] = f->cursor;
		if (b) {
			if (f->cursor >= 0 && f->cursor < f->circuitCount)
				f->areaPreview[f->area] = f->circuitList[f->cursor];
			go(f, MENUS_CITY);
			f->cursor = f->area;
		}
		else if (a && !f->circuitCount) {
			int area = menusNextOpenArea(f);
			if (area >= 0) {
				f->savedCityCursor[circuitBrowserIndex(f->source)] = area;
				openCircuits(f, area);
			}
		}
		else if (a) {
			if (f->trials.picking) {
				f->trials.circuit = f->circuitList[f->cursor];
				f->trials.picking = false;
				go(f, MENUS_TRIAL_CREATE);
				f->cursor = TRIAL_WEATHER;
			} else {
				f->selectedCircuit = f->circuitList[f->cursor];
				go(f, MENUS_PRERACE);
			}
		}
		break;
	case MENUS_PRERACE:
		if (b || (a && f->cursor == MENUS_PRERACE_BACK)) {
			confirm(f, MENUS_CONFIRM_ABANDON, listPage(f), MENUS_PRERACE);
			break;
		}
		menusQuickAdjust(f, f->cursor, pressed);
		if (f->source == MENUS_SRC_QUICK && a && f->cursor == MENUS_PRERACE_QUICK_DEMO) {
			if (menusQuickOppCount(f) < 1) {
				f->message = "Select at least 1 opponent for Watch Demo";
				break;
			}
			MenusAction act = preraceSelect(f, false, 0);
			if (act == MENUS_ACT_START_RACE) {
				f->launch.watchDemo = true;
				f->launch.demoIndex = -1;
				f->launch.mode = EVENT_STREET_RACE;
				f->launch.laps = 0;
				f->launch.rain = 0;
				f->launch.fog = 0;
				f->launch.quickHour = 0;
				f->launch.demoTimeoutSec = 90.0f;
			}
			return act;
		}
		if (f->source == MENUS_SRC_TIMEATTACK && (a || (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT)))) {
			if (f->cursor == MENUS_PRERACE_TA_GHOST) { f->ghostEnabled = !f->ghostEnabled; f->message = NULL; }
			else if (f->cursor == MENUS_PRERACE_TA_STYLE) { f->ghostSolid = !f->ghostSolid; f->message = NULL; }
		}
		if (f->source == MENUS_SRC_CHAPTER) {
			const bool decrease = (pressed & MENUS_BTN_LEFT) || (a && f->cursor == MENUS_PRERACE_LIMIT_DOWN);
			const bool increase = (pressed & MENUS_BTN_RIGHT) || (a && f->cursor == MENUS_PRERACE_LIMIT_UP);
			EvpChoice request;
			if (evcSelected(f, f->selectedEvent)) {
				if (decrease || increase)
					f->vehicleChoice = evcVehicle(f, f->carChallengeCar, f->vehicleChoice, decrease ? -1 : 1);
			} else if (f->requestValue > 0 && evpChoice(&f->pack->events[f->selectedEvent], !f->settings.metric,
			                                          0, 0, &request)) {
				if (decrease && f->requestValue - request.step >= request.low) f->requestValue -= request.step;
				else if (increase && f->requestValue + request.step <= request.high) f->requestValue += request.step;
			} else if (f->pack->events[f->selectedEvent].mode == EVENT_ONE_ON_ONE) {
				if (decrease && f->handicapSec > -60) f->handicapSec--;
				else if (increase && f->handicapSec < 60) f->handicapSec++;
			} else if (f->timedRunLimitMs > 0) {
				if (decrease && f->timedRunLimitMs > 1000)
					f->timedRunLimitMs -= 1000;
				else if (increase && f->timedRunLimitMs < f->timedRunDefaultMs)
					f->timedRunLimitMs += 1000;
			} else if (f->hotlapTargetMs > 0) {
				if (decrease && f->hotlapTargetMs > 1000)
					f->hotlapTargetMs -= 100;
				else if (increase && f->hotlapTargetMs < f->hotlapDefaultMs)
					f->hotlapTargetMs += 100;
			}
		}
		if (f->source == MENUS_SRC_CHAPTER && (pressed & MENUS_BTN_X)) {
			if (menusCanPlayJoker(f))
				confirm(f, MENUS_CONFIRM_JOKER, MENUS_PRERACE, MENUS_PRERACE);
			else if (f->jokerArmed)
				f->message = "Joker already armed for this race";
			else if (!evcSelected(f, f->selectedEvent) && f->profile.jokers <= 0)
				f->message = "No Jokers available";
			break;
		}
		if (a && f->cursor == MENUS_PRERACE_START) {
			if (f->source == MENUS_SRC_CHAPTER && evcSelected(f, f->selectedEvent) &&
			    menusCheatActive(f, "CHALL")) {
				if (f->carChallengeSlot < 0) {
					f->message = "Garage is full";
					break;
				}
				return MENUS_ACT_CHALL_SKIP;
			}
			return preraceSelect(f, false, 0);
		}
		if (f->source == MENUS_SRC_QUICK &&
		    ((pressed & MENUS_BTN_X) || (a && f->cursor == MENUS_PRERACE_FREE_DRIVE)))
			return preraceSelect(f, true, 0);
		if (a && f->source == MENUS_SRC_CHAPTER && f->cursor == menusPracticeItem(f)) {
			if (f->pack->events[f->selectedEvent].circuitCount <= 1) return preraceSelect(f, true, 0);
			go(f, MENUS_PRACTICE_STAGES);
			f->cursor = 0;
			break;
		}
		break;
	case MENUS_PRACTICE_STAGES:
		if (b || (a && f->cursor == f->pack->events[f->selectedEvent].circuitCount))
			go(f, MENUS_PRERACE);
		else if (a) return preraceSelect(f, true, f->cursor);
		break;
	case MENUS_RACE:
		break;   /* main.c owns input; START -> menusFlowPause() */
	case MENUS_PAUSE:
		if ((pressed & MENUS_BTN_START) || b || (a && f->cursor == MENUS_PAUSE_RESUME)) { go(f, MENUS_RACE); return MENUS_ACT_RESUME; }
		if (a && f->cursor == MENUS_PAUSE_RESTART) {
			/* Single player has no RESTART in a CAR CHALLENGE (0x8c080de8, E10). */
			if (f->launch.mode == EVENT_CAR_CHALLENGE && !f->launch.freeDrive) {
				f->message = "No restart in a Car Challenge";
				break;
			}
			go(f, MENUS_RACE);
			return MENUS_ACT_RESTART_RACE;
		}
		if (a && f->cursor == MENUS_PAUSE_CAMERA) return MENUS_ACT_TOGGLE_CAMERA;
		if (a && f->cursor == MENUS_PAUSE_QUIT) confirm(f, MENUS_CONFIRM_QUIT_RACE, MENUS_RESULTS, MENUS_PAUSE);
		if (f->launch.ghostAttack && a && f->cursor == menusPauseGhostItem(f)) return MENUS_ACT_RESET_GHOST;
		if (menusCheatActive(f, "ADJCAM") && f->cursor >= MENUS_PAUSE_CAM_DIST &&
		    f->cursor < MENUS_PAUSE_ADJCAM_COUNT &&
		    (a || (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT)))) {
			const int dir = (pressed & MENUS_BTN_LEFT) ? -1 : 1;
			if (f->cursor == MENUS_PAUSE_CAM_DIST) f->adjCamDist = stepTenths(f->adjCamDist, dir, 30, 80);
			else if (f->cursor == MENUS_PAUSE_CAM_HEIGHT) f->adjCamHeight = stepTenths(f->adjCamHeight, dir, 12, 40);
			else if (f->cursor == MENUS_PAUSE_CAM_RIGIDITY) f->adjCamRigidity = stepTenths(f->adjCamRigidity, dir, 5, 9);
			return MENUS_ACT_ADJCAM;
		}
		break;
	case MENUS_CONFIRM:
		if (b || (a && f->cursor == 1)) {
			if (f->confirm == MENUS_CONFIRM_DISCARD_CAR) f->discardSlot = -1;
			leaveConfirm(f, f->confirmNo);
		} else if (a) {
			if (f->confirm == MENUS_CONFIRM_ABANDON) f->jokerArmed = false;
			if (f->confirm == MENUS_CONFIRM_JOKER) {
				f->jokerArmed = true;
				leaveConfirm(f, MENUS_PRERACE);
				break;
			}
			if (f->confirm == MENUS_CONFIRM_DISCARD_CAR) {
				leaveConfirm(f, MENUS_GARAGE);
				return MENUS_ACT_DISCARD_CAR;
			}
			if (f->confirm == MENUS_CONFIRM_QUIT_RACE) {
				if (f->launch.freeDrive) {
					leaveConfirm(f, f->launch.source == MENUS_SRC_CHAPTER ? MENUS_PRERACE : listPage(f));
					return MENUS_ACT_QUIT_RACE;
				}
				if (f->launch.source == MENUS_SRC_TIMEATTACK) {
					leaveConfirm(f, MENUS_RACE);
					return MENUS_ACT_END_TIME_ATTACK;
				}
				MenusRaceResult r;
				memset(&r, 0, sizeof r);
				r.abandoned = true;
				f->state = MENUS_RACE;
				menusFlowRaceFinished(f, &r);
				return MENUS_ACT_QUIT_RACE;
			}
			if (f->confirm == MENUS_CONFIRM_KNOWN_AS) {
				leaveConfirm(f, MENUS_PLAYER_DETAILS);
				openFileSave(f, true);
				break;
			}
			if (f->confirm == MENUS_CONFIRM_NO_SAVE) {
				f->request = MENUS_PROF_PROCEED;
				leaveConfirm(f, MENUS_HOME);
				f->cursor = 0;
				break;
			}
			leaveConfirm(f, f->confirmYes);
		}
		break;
	case MENUS_RESULTS:
		if (f->launch.trialKind) {
			if (b || (a && f->cursor == MENUS_RESULT_CONTINUE)) go(f, trialReturn(&f->launch));
			else if ((pressed & MENUS_BTN_Y) || (a && f->cursor == MENUS_RESULT_RETRY)) {
				go(f, MENUS_RACE);
				return MENUS_ACT_START_RACE;
			}
			break;
		}
		if (b) { go(f, listPage(f)); break; }
		if (f->result.stageComplete) {
			if (a && f->cursor == MENUS_RESULT_CONTINUE) {
				go(f, MENUS_RACE);
				return MENUS_ACT_NEXT_STAGE;
			}
			if (a && f->cursor == MENUS_RESULT_RETRY) go(f, listPage(f));
			break;
		}
		/* A CAR CHALLENGE is retried from the Garage, with a fresh empty slot (E10). */
		{
			const bool carDone = f->launch.mode == EVENT_CAR_CHALLENGE && !f->launch.freeDrive;
			if (pressed & MENUS_BTN_Y) go(f, carDone ? MENUS_GARAGE : MENUS_PRERACE);
			else if (a && f->cursor == MENUS_RESULT_CONTINUE) {
				if (f->resultFinalChapter) { f->resultFinalChapter = false; go(f, MENUS_ENDGAME); }
				else go(f, listPage(f));
			}
			else if (a && f->cursor == MENUS_RESULT_RETRY) go(f, carDone ? MENUS_GARAGE : MENUS_PRERACE);
		}
		break;
	case MENUS_OPTIONS:
		if (b || (a && f->cursor == MENUS_OPT_BACK)) go(f, MENUS_HOME);
		else if (a && f->cursor == MENUS_OPT_RECORDS) openRecords(f);
		else if (a && f->cursor == MENUS_OPT_RADIO && f->stereoAvailable) return MENUS_ACT_STEREO;
		else if (pressed & MENUS_BTN_X) go(f, MENUS_CONTROLS);
		else if (a && f->cursor == MENUS_OPT_SETTINGS) {
			f->settingsDraft = f->settings;
			go(f, MENUS_SETTINGS);
		}
		else if (a && f->cursor == MENUS_OPT_DEMOS) {
			if (f->pack && f->pack->demoCount && nextPublicDemo(f->pack, f->demoIndex, 0) >= 0) {
				f->attractReturn = MENUS_OPTIONS;
				f->demoIndex = nextPublicDemo(f->pack, f->demoIndex, 0);
				go(f, MENUS_ATTRACT);
				f->cursor = 0;
			} else f->message = "No demos in this pack";
		} else if (a && f->cursor == MENUS_OPT_CHEATS) {
			int cheats[MENUS_MAX_CHEATS];
			if (menusCheatList(f, cheats)) { go(f, MENUS_CHEATS); f->cursor = 0; }
			else f->message = "No cheat modes earned yet";
		}
		break;
	case MENUS_CHEATS: {
		int cheats[MENUS_MAX_CHEATS];
		const int n = menusCheatList(f, cheats);
		if (b || (a && f->cursor >= n)) go(f, MENUS_OPTIONS);
		else if (a || (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT))) {
			if (f->cursor >= n) break;
			const int cid = cheats[f->cursor];
			if (!menusCheatSupported(f, cid)) {
				f->message = "This cheat is not ported yet";
				break;
			}
			const char *code = f->pack->cheats[cid];
			if (!strcmp(code, "TOD")) {
				f->cheatHour = (f->cheatHour + ((pressed & MENUS_BTN_LEFT) ? MR_TOD_MAX : 1)) % (MR_TOD_MAX + 1);
				f->cheatOn[cid] = f->cheatHour != 0;
			} else {
				f->cheatOn[cid] = !f->cheatOn[cid];
				if (!strcmp(code, "AUTO")) return MENUS_ACT_CHEAT_AUTO;
			}
			f->message = NULL;
		}
		break;
	}
	case MENUS_SETTINGS:
		if (b || (a && f->cursor == MENUS_SETTING_BACK)) go(f, MENUS_OPTIONS);
		else if (a && f->cursor == MENUS_SETTING_SAVE) return MENUS_ACT_SAVE_SETTINGS;
		else if (a || (pressed & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT))) {
			switch (f->cursor) {
			case MENUS_SETTING_UNITS: f->settingsDraft.metric = !f->settingsDraft.metric; break;
			case MENUS_SETTING_TRANSMISSION: f->settingsDraft.manual = !f->settingsDraft.manual; break;
			case MENUS_SETTING_ABS: f->settingsDraft.absDisabled = !f->settingsDraft.absDisabled; break;
			case MENUS_SETTING_SOUND_MODE: f->settingsDraft.soundMono = !f->settingsDraft.soundMono; break;
			case MENUS_SETTING_MENU_MUSIC: f->settingsDraft.menuMusicOff = !f->settingsDraft.menuMusicOff; break;
			case MENUS_SETTING_MAP: f->settingsDraft.mapHidden = !f->settingsDraft.mapHidden; break;
			case MENUS_SETTING_SCALE_MAP: f->settingsDraft.scaleMap = !f->settingsDraft.scaleMap; break;
			case MENUS_SETTING_CAMERA: {
				int cam = menusSettingsDefaultCamera(&f->settingsDraft);
				if (pressed & MENUS_BTN_LEFT) cam = cam <= -1 ? 4 : cam - 1;
				else cam = cam >= 4 ? -1 : cam + 1;
				f->settingsDraft.defaultCameraCode = menusSettingsCameraCode(cam);
				f->settingsDraft.highCamera = cam == 4;
				break;
			}
			case MENUS_SETTING_MIRROR: f->settingsDraft.mirror = !f->settingsDraft.mirror; break;
			case MENUS_SETTING_MIRROR_DETAIL:
				if (f->settingsDraft.mirror) f->settingsDraft.mirrorLowDetail = !f->settingsDraft.mirrorLowDetail;
				break;
			case MENUS_SETTING_FLYTHROUGH: f->settingsDraft.flythroughOff = !f->settingsDraft.flythroughOff; break;
			case MENUS_SETTING_TYRE_SMOKE: f->settingsDraft.tyreSmokeOff = !f->settingsDraft.tyreSmokeOff; break;
			case MENUS_SETTING_LAYOUT:
				if (pressed & MENUS_BTN_LEFT) {
					if (f->settingsDraft.controlLayout) f->settingsDraft.controlLayout--;
				} else if (f->settingsDraft.controlLayout < 6) f->settingsDraft.controlLayout++;
				else if (a && !(pressed & MENUS_BTN_RIGHT)) f->settingsDraft.controlLayout = 0;
				break;
			case MENUS_SETTING_MUSIC_VOLUME:
				f->settingsDraft.musicVolume = adjustVolume(f->settingsDraft.musicVolume, pressed);
				break;
			case MENUS_SETTING_SFX_VOLUME:
				f->settingsDraft.sfxVolume = adjustVolume(f->settingsDraft.sfxVolume, pressed);
				break;
			case MENUS_SETTING_ENGINE_VOLUME:
				f->settingsDraft.engineVolume = adjustVolume(f->settingsDraft.engineVolume, pressed);
				break;
			case MENUS_SETTING_SOUND: if (f->settingsSoundAvailable) f->settingsDraft.sound = !f->settingsDraft.sound; break;
			case MENUS_SETTING_TIMEZONE: {
				int tz = f->settingsDraft.homeTimeZone;
				if (pressed & MENUS_BTN_LEFT) tz = tz <= -11 ? 12 : tz - 1;
				else tz = tz >= 12 ? -11 : tz + 1;
				f->settingsDraft.homeTimeZone = (int8_t)tz;
				break;
			}
			default: break;
			}
			f->message = NULL;
		}
		break;
	case MENUS_RECORDS: {
		if (b || (a && f->cursor == MENUS_RECORD_BACK)) {
			go(f, MENUS_OPTIONS);
			break;
		}
		if (pressed & MENUS_BTN_X) {
			if (f->recordBonusPage) {
				f->savedBonusRecordPage = f->recordPage;
				f->recordBonusPage = false;
				f->recordPage = f->savedRecordPage[f->recordTimeAttack];
			} else {
				f->savedRecordPage[f->recordTimeAttack] = f->recordPage;
				f->recordBonusPage = true;
				f->recordPage = f->savedBonusRecordPage;
			}
			refreshRecords(f);
			f->cursor = f->recordCount ? MENUS_RECORD_FIRST_EVENT : MENUS_RECORD_BACK;
			break;
		}
		if (a && f->cursor == MENUS_RECORD_SWITCH) {
			if (f->recordBonusPage) {
				f->savedBonusRecordPage = f->recordPage;
				f->recordBonusPage = false;
				f->recordPage = f->savedRecordPage[f->recordTimeAttack];
			} else {
				f->savedRecordPage[f->recordTimeAttack] = f->recordPage;
				f->recordTimeAttack = !f->recordTimeAttack;
				f->recordPage = f->savedRecordPage[f->recordTimeAttack];
			}
			refreshRecords(f);
			break;
		}
		if (a && f->cursor >= MENUS_RECORD_FIRST_EVENT) {
			f->selectedRecord = f->recordList[f->recordPage * MENUS_RECORDS_PER_PAGE + f->cursor - MENUS_RECORD_FIRST_EVENT];
			go(f, MENUS_RECORD_DETAIL);
			break;
		}
		int page = f->recordPage;
		if ((pressed & MENUS_BTN_LEFT) || (a && f->cursor == MENUS_RECORD_PREV)) page--;
		else if ((pressed & MENUS_BTN_RIGHT) || (a && f->cursor == MENUS_RECORD_NEXT)) page++;
		if (page != f->recordPage && recordPageAvailable(f, page)) {
			f->recordPage = page;
			f->cursor = MENUS_RECORD_FIRST_EVENT;
		}
		break;
	}
	case MENUS_CONTROLS:
		if (a || b) go(f, MENUS_OPTIONS);
		break;
	case MENUS_RECORD_DETAIL:
		if (a || b) go(f, MENUS_RECORDS);
		break;
	default:
		break;
	}
	return MENUS_ACT_NONE;
}

const char *menusStateName(MenusState s)
{
	static const char *names[MENUS_STATE_COUNT] = {
		"BOOT", "SPLASH", "TITLE", "ATTRACT", "MODE", "HOME", "GARAGE", "WELCOME", "CHAPTERS", "EVENTS",
		"CITY", "CIRCUITS", "PRERACE", "RACE", "PAUSE", "RESULTS", "OPTIONS", "RECORDS", "SETTINGS", "CONFIRM",
		"RECORD_DETAIL", "PRACTICE_STAGES", "CONTROLS", "CAR_CHALLENGE", "CHEATS", "SAVE_SELECT", "PLAYER_DETAILS",
		"NAME_ENTRY", "FILE_SAVE", "SAVING", "ENDGAME", "CREDITS", "CAR_OPTIONS",
		"INTERNET", "SPEED_CAR", "SPEED_CITY", "TRIAL_CREATE", "TRIAL_SELECT"};
	return s < MENUS_STATE_COUNT ? names[s] : "?";
}
