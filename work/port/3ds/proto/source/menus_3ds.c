/* 3DS glue for the frontend flow (see menus_3ds.h). Compiled only for the 3DS build. */
#ifdef __3DS__
#include "menus_3ds.h"
#include "ai_opponents.h"
#include "kudos_inputs.h"
#include "kudos_setup.h"
#include "car_pack.h"
#include "event_exhibition.h"

#include <3ds.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <citro3d.h>
#include "audio_cd.h"
#include "dash_3ds.h"
#include "handheld_store.h"
#include "diag.h"
#include "frontend_audio.h"
#include "intro_movie.h"
#include "menus_credits.h"
#include "menus_fe.h"
#include "menus_profile.h"
#include "race_radio.h"
#include "render_frame.h"

static MenusCreditsPack g_creditsPack;
static MenusCreditsState g_creditsState;
static bool g_creditsActive;

static const char *g_root = "sdmc:/3ds/msr3ds/";
static MenusViewLines g_shown;
static bool g_console = true, g_touchUi, g_waitBackRelease;

/* Options borrows both music voices while its native player is open.
 * The feeder retains its root pointer, so keep the path for the whole session. */
static char g_playerRoot[192];
static RaceRadio g_player;
static AudioStereoUi g_stereo;

static bool openPlayer(void)
{
	if (!feAudioLeaveList()) return false;
	memset(&g_player, 0, sizeof g_player);
	AudioCdSettings cd;
	menusProfileReadStereo(&cd);
	raceRadioConfigureStereo(&g_player, &cd);
	if (!raceRadioStartPlayer(&g_player, g_root, g_playerRoot, (uint32_t)svcGetSystemTick())) {
		feAudioReturnToList();
		return false;
	}
	audioStereoOpen(&g_stereo);
	g_stereo.options = true;
	diagLog("OPTIONS STEREO open city=%d station=%d mode=%s disc=%u", g_player.city, g_player.station + 1,
	        g_player.cdMode ? "cd" : "radio", (unsigned)g_player.cd.cfg.cdIndex + 1);
	return true;
}

static void closePlayer(void)
{
	AudioCdSettings cd;
	raceRadioGetStereo(&g_player, &cd);
	bool changed = menusProfileSetStereo(&cd);
	diagLog("OPTIONS STEREO close changed=%u mode=%s disc=%u opens=%lu failed=%lu gave_up=%d", (unsigned)changed,
	        cd.radioOn ? "radio" : "cd", (unsigned)cd.cdIndex + 1, (unsigned long)g_player.audio.log_opens,
	        (unsigned long)g_player.audio.log_open_fail, g_player.audio.gave_up);
	audioStereoClose(&g_stereo);
	raceRadioStop(&g_player);
	feAudioReturnToList();
}

static void stepPlayer(unsigned down, const touchPosition *tap)
{
	const AudioStereoAction action = tap ? audioStereoTouch(&g_stereo, g_player.cdMode, tap->px, tap->py)
	                                     : audioStereoStep(&g_stereo, g_player.cdMode, menus3dsButtons(down));
	if (!g_stereo.open) { closePlayer(); return; }
	if (action == AUDIO_STEREO_ACT_NONE) return;
	raceRadioStereoAction(&g_player, action);
	AudioStereoStatus st;
	raceRadioGetStereoStatus(&g_player, &st);
	diagLog("OPTIONS STEREO source=%s action=%d mode=%s city=%d station=%d disc=%u track=%u state=%d",
	        tap ? "touch" : "pad", (int)action, st.cdMode ? "cd" : "radio", g_player.city, st.station + 1,
	        (unsigned)st.cdIndex + 1, (unsigned)st.trackIndex + 1, (int)st.playState);
}

static void drawPlayer(MenusViewLines v, bool title, unsigned frame)
{
	static const char *const city[] = {"San Francisco", "London", "Tokyo"};
	AudioStereoStatus st;
	raceRadioGetStereoStatus(&g_player, &st);
	audioStereoRender(&g_stereo, &st, v);
	if (!st.cdMode)
		snprintf(v[1], sizeof v[1], "%s   %s", city[g_player.city], radio_station_name(g_player.city, st.station));
	dash3dsDrawStereo(v, &g_stereo, &st);
	if (title) {
		dash3dsSetPageTitle(st.cdMode ? "CD Player" : "Radio");
		dash3dsDrawTitle(frame, v[1], NULL);
	}
}

typedef struct {
	const char *dir;
	u64 checkedAt;
	MenusPackStatus status;
} DisplayProbe;

typedef struct {
	MenusPackProbe read;
	void *user;
	u64 now;
	bool checked;
} DisplayCheck;

static DisplayProbe g_displayProbes[MENUS_MAX_CIRCUITS];
static unsigned g_displayProbeCount;
static const MenusVehicle *g_displayVehicle;
static u32 g_displayResume, g_displayResumeSeen;

void menus3dsSetConsole(bool on) { g_console = on; if (on) memset(g_shown, 0, sizeof g_shown); }
void menus3dsSetTouchUi(bool on) { g_touchUi = on; }
void menus3dsAwaitBackRelease(void) { g_waitBackRelease = true; }

static u32 menuKeysDown(void)
{
	u32 down = hidKeysDown();
	if (g_waitBackRelease && !(hidKeysHeld() & KEY_B)) g_waitBackRelease = false;
	return g_waitBackRelease ? down & ~KEY_B : down;
}

MenusAction menus3dsTouchItem(MenusFlow *flow, int item, int cursorItem)
{
	if (item == DASH_MENU_BACK) return menusFlowStep(flow, MENUS_BTN_B);
	if (cursorItem < 0) return MENUS_ACT_NONE;
	if (item == DASH_MENU_UP) return menusFlowStep(flow, MENUS_BTN_UP);
	if (item == DASH_MENU_DOWN) return menusFlowStep(flow, MENUS_BTN_DOWN);
	if (item < 0) return MENUS_ACT_NONE;
	if (item == cursorItem) return menusFlowStep(flow, flow->state == MENUS_SPLASH ? MENUS_BTN_START : MENUS_BTN_A);
	int target = flow->cursor + item - cursorItem;
	/* Empty Records renders Back and Switch with no pagination rows. */
	if (flow->state == MENUS_RECORDS && flow->recordCount == 0)
		target = item == 0 ? MENUS_RECORD_BACK : MENUS_RECORD_SWITCH;
	menusFlowFocusItem(flow, target);
	return MENUS_ACT_NONE;
}

static void loadCircuitMaps(MenusPack *pack, const char *root)
{
	char path[256];
	const int n = snprintf(path, sizeof path, "%scircuit_maps.bin", root);
	if (n < 0 || (size_t)n >= sizeof path) return;
	FILE *in = fopen(path, "rb");
	if (!in) {
		if (errno != ENOENT) diagLog("COURSE MAPS read failed");
		return;
	}
	struct stat st;
	size_t size = !fstat(fileno(in), &st) && S_ISREG(st.st_mode) &&
	              st.st_size > 0 && st.st_size <= (off_t)MENUS_MAP_BYTES ?
	              (size_t)st.st_size : 0;
	uint8_t *data = size ? malloc(size) : NULL;
	bool ok = data && fread(data, 1, size, in) == size && fgetc(in) == EOF && !ferror(in);
	if (fclose(in) || !ok) {
		free(data);
		ok = false;
	} else ok = menusPackMapsOwned(pack, data, size);
	if (ok) diagLog("COURSE MAPS loaded circuits=%d bytes=%u", pack->circuitCount, (unsigned)size);
	else diagLog("COURSE MAPS unavailable, using text preview");
}

static void loadDemoGrids(MenusPack *pack, const char *root)
{
	char path[256];
	const int n = snprintf(path, sizeof path, "%sdemo_grid.txt", root);
	if (n < 0 || (size_t)n >= sizeof path) return;
	FILE *in = fopen(path, "rb");
	if (!in) {
		if (errno != ENOENT) diagLog("DEMO grid read failed");
		return;
	}
	char *data = malloc(MENUS_DEMO_BYTES + 1);
	const size_t size = data ? fread(data, 1, MENUS_DEMO_BYTES + 1, in) : 0;
	const bool readOk = !ferror(in) && feof(in);
	const bool loaded = fclose(in) == 0 && readOk && menusPackDemoGrids(pack, data, size);
	free(data);
	diagLog("DEMO grid %s", loaded ? "loaded" : "invalid, using legacy selection");
}

MenusCatalogLoad menus3dsLoadPack(MenusPack *pack, const char *root)
{
	char path[256];
	memset(pack, 0, sizeof *pack);
	int length = snprintf(path, sizeof path, "%sfrontend.msrfe", root);
	if (length < 0 || (size_t)length >= sizeof path)
		return (MenusCatalogLoad){MENUS_CATALOG_UNUSABLE, "Frontend catalog path is too long"};
	FILE *f = fopen(path, "rb");
	struct stat st;
	if (!f) {
		int openError = errno;
		if (openError == ENOENT) {
			/* Some filesystems refuse to open a directory as a file. Confirm absence. */
			if (stat(path, &st) == 0) {
				if (!S_ISREG(st.st_mode))
					return (MenusCatalogLoad){MENUS_CATALOG_UNUSABLE, "frontend.msrfe is not a regular file"};
			} else if (errno == ENOENT) {
				return (MenusCatalogLoad){MENUS_CATALOG_ABSENT, NULL};
			} else openError = errno;
		}
		diagLog("FRONTEND catalog open failed errno=%d", openError);
		return (MenusCatalogLoad){MENUS_CATALOG_UNUSABLE, "Could not open frontend.msrfe"};
	}
	char *data = NULL;
	size_t size = 0;
	const char *error = NULL;
	if (fstat(fileno(f), &st) != 0) error = "Could not read frontend.msrfe metadata";
	else if (!S_ISREG(st.st_mode)) error = "frontend.msrfe is not a regular file";
	else if (st.st_size < 8 || st.st_size > (off_t)MENUS_PACK_MAX_BYTES) error = "Invalid frontend.msrfe size";
	else {
		size = (size_t)st.st_size;
		data = malloc(size + 1);
		if (!data) error = "Out of memory loading frontend.msrfe";
		else if (fread(data, 1, size, f) != size || fgetc(f) != EOF || ferror(f))
			error = "Could not read complete frontend.msrfe";
	}
	if (fclose(f) != 0 && !error) error = "Could not close frontend.msrfe";
	if (error) {
		free(data);
		return (MenusCatalogLoad){MENUS_CATALOG_UNUSABLE, error};
	}
	if (!menusPackParseOwned(pack, data, size))
		return (MenusCatalogLoad){MENUS_CATALOG_UNUSABLE, "Invalid frontend.msrfe catalog"};
	loadDemoGrids(pack, root);
	loadCircuitMaps(pack, root);
	return (MenusCatalogLoad){MENUS_CATALOG_LOADED, NULL};
}

static MenusPackStatus probeSd(const char *dir, void *user)
{
	char path[256];
	struct stat st;
	if (!menusVehiclePath(user,g_root,dir,"manifest.txt",path,sizeof path)) return MENUS_PACK_UNREADABLE;
	size_t n=strlen(path);
	if (stat(path, &st) != 0) {
		if (errno != ENOENT) return MENUS_PACK_UNREADABLE;
		/* Only a missing manifest needs the extra directory probe. */
		path[n - (sizeof "manifest.txt" - 1)] = 0;
		if (stat(path, &st) != 0)
			return errno == ENOENT ? MENUS_PACK_MISSING : MENUS_PACK_UNREADABLE;
		return S_ISDIR(st.st_mode) ? MENUS_PACK_INCOMPLETE : MENUS_PACK_UNREADABLE;
	}
	if (!S_ISREG(st.st_mode) || st.st_size <= 0) return MENUS_PACK_UNREADABLE;
	const MenusFlow *flow=user;
	const MenusVehicle *vehicle=menusRaceVehicle(flow);
	if (vehicle && vehicle->sharedCircuit) {
		if (!menusPlayerVehicleRegionPath(vehicle,g_root,flow->pack,"vehicle_export.txt",path,sizeof path))
			return MENUS_PACK_VEHICLE_UNREADABLE;
		if (stat(path,&st)!=0 && errno==ENOENT) {
			/* D38: a pack without the player's region files still races: the circuit's own region, one log line a car. */
			const char *circuit=NULL;
			for (int i=0;i<flow->pack->circuitCount;i++) {
				const MenusCircuit *entry=&flow->pack->circuits[i];
				const char *candidate=(entry->flags & MENUS_PACK_ROOT) ? "" : entry->dir;
				if (candidate && !strcmp(candidate,dir)) { circuit=entry->circuit; break; }
			}
			char own[256];
			if (menusVehicleRegionPath(vehicle,g_root,circuit,"vehicle_export.txt",own,sizeof own) && stat(own,&st)==0) {
				static char logged[8][48];
				bool seen=false;
				for (int i=0;i<8 && logged[i][0];i++) if (!strcmp(logged[i],vehicle->slug)) seen=true;
				if (!seen) {
					for (int i=0;i<8;i++) if (!logged[i][0]) { snprintf(logged[i],sizeof logged[i],"%s",vehicle->slug); break; }
					diagLog("HOMECITY car %s has no %s files: circuit region used (%s)",vehicle->slug,menusHomeRegion(flow->pack,NULL),circuit?circuit:"?");
				}
				return MENUS_PACK_FOUND;
			}
			if (stat(path,&st)!=0) return MENUS_PACK_VEHICLE_MISSING;
		} else if (stat(path,&st)!=0)
			return MENUS_PACK_VEHICLE_UNREADABLE;
		if (!S_ISREG(st.st_mode) || st.st_size<=0) return MENUS_PACK_VEHICLE_UNREADABLE;
	}
	return MENUS_PACK_FOUND;
}

static DisplayProbe *findDisplayProbe(const char *dir)
{
	/* The catalog owns these immutable directory strings until the frontend shuts down. */
	for (unsigned i = 0; i < g_displayProbeCount; i++)
		if (g_displayProbes[i].dir == dir) return &g_displayProbes[i];
	return NULL;
}

static MenusPackStatus refreshPackStatus(const char *dir, MenusPackProbe read, void *user, u64 now, DisplayProbe *entry)
{
	MenusPackStatus status = read(dir, user);
	if (!entry && g_displayProbeCount < MENUS_MAX_CIRCUITS) entry = &g_displayProbes[g_displayProbeCount++];
	if (entry) *entry = (DisplayProbe){dir, now, status};
	return status;
}

static MenusPackStatus probeDisplay(const char *dir, void *user)
{
	DisplayCheck *check = user;
	DisplayProbe *entry = findDisplayProbe(dir);
	if (entry && (check->checked || check->now - entry->checkedAt < 3ull * SYSCLOCK_ARM11)) return entry->status;
	if (check->checked) return MENUS_PACK_CHECKING;
	check->checked = true;
	return refreshPackStatus(dir, check->read, check->user, check->now, entry);
}

void menus3dsInvalidateDisplayProbes(void)
{
	__atomic_add_fetch(&g_displayResume, 1, __ATOMIC_RELAXED);
}

static void syncDisplayProbes(const MenusFlow *flow)
{
	u32 resume = __atomic_load_n(&g_displayResume, __ATOMIC_RELAXED);
	/* Pack status is keyed by catalog directory, independent of the current screen. */
	const MenusVehicle *vehicle=menusRaceVehicle(flow);
	if (g_displayResumeSeen != resume || g_displayVehicle != vehicle) {
		g_displayResumeSeen = resume;
		g_displayVehicle = vehicle;
		g_displayProbeCount = 0;
	}
}

static MenusPackStatus probeAdmission(const char *dir, void *flow)
{
	syncDisplayProbes(flow);
	/* Start always reads the card. Show that observation on the next draw, including for later stages. */
	return refreshPackStatus(dir, probeSd, flow, svcGetSystemTick(), findDisplayProbe(dir));
}

void menus3dsRender(const MenusFlow *flow, MenusViewLines out)
{
	syncDisplayProbes(flow);
	if (!flow->probe || (flow->state != MENUS_CIRCUITS && flow->state != MENUS_EVENTS && flow->state != MENUS_PRERACE &&
	                     flow->state != MENUS_PRACTICE_STAGES)) {
		menusViewRender(flow, out);
		return;
	}
	MenusPackProbe read = flow->probe == probeAdmission ? probeSd : flow->probe;
	DisplayCheck check = {read, flow->probeUser, svcGetSystemTick(), false};
	if (flow->state == MENUS_CIRCUITS && flow->cursor >= 0 && flow->cursor < flow->circuitCount) {
		const MenusCircuit *item = &flow->pack->circuits[flow->circuitList[flow->cursor]];
		menusCircuitPackStatus(item, probeDisplay, &check, NULL);
	} else if (flow->state == MENUS_EVENTS && flow->cursor >= 0 && flow->cursor < flow->eventCount) {
		menusEventBlockerWithProbe(flow, flow->eventList[flow->cursor], probeDisplay, &check);
	}
	menusViewRenderWithProbe(flow, out, probeDisplay, &check);
}

/* T3: a race that must not run without its opponents is offered only when the pack has them. */
static const char *opponentsCheck(const MenusEvent *event, int race, int stage, const char *dir)
{
	return aiEventNeedsOpponents(event) ? aiOpponentsMenuBlocker(g_root, dir, race, stage) : NULL;
}

/* F6: one stage's score file, asked once per race and stage. A per-race .kudos fits only the car the pack was built for
 * (main.c re-checks its hashes at load); hotlaps and challenges may also use selected_kudos.bin. */
static uint8_t g_scoreAnswer[MENUS_MAX_EVENTS][MENUS_MAX_EVENT_CIRCUITS];
static bool scoreFileThere(const MenusEvent *event, int race, int stage, const char *dir)
{
	uint8_t *answer = &g_scoreAnswer[race][stage];
	if (!*answer) {
		char scene[ASSET_ROOT_BYTES], path[ASSET_ROOT_BYTES + 48];
		assetPathFrom(g_root, scene, sizeof scene, dir);
		snprintf(path, sizeof path, "%sevents/R%03d_C%d.kudos", scene, race, stage);
		FILE *f = fopen(path, "rb");
		if (!f && event->mode != EVENT_TIMED_RUN) {
			snprintf(path, sizeof path, "%sselected_kudos.bin", scene);
			f = fopen(path, "rb");
		}
		*answer = f ? 1 : 2;
		if (f) fclose(f);
	}
	return *answer == 1;
}

static bool scoreCheck(const MenusFlow *flow, int race, const char *carId)
{
	const MenusEvent *e = race >= 0 && race < flow->pack->eventCount ? &flow->pack->events[race] : NULL;
	if (!e || race >= MENUS_MAX_EVENTS) return true;
	bool ok;
	if (e->mode == EVENT_ONE_ON_ONE || e->mode == EVENT_STREET_RACE) {
		KudosCars cars;
		ok = kudosInputsVersus(flow->pack, carId, race, &cars);
	} else {
		KudosContext solo;
		ok = kudosInputsSolo(flow->pack, carId, kudosChapterByte(e->chapter, KUDOS_CHAPTER_INDEX), e->timeMs > 0 ? e->timeMs : 60000, &solo);
	}
	if (ok) return true;
	if (strcmp(carId, menusVar(flow->pack, "PackedCarId", ""))) return false;   /* score files exist for the pack's own car only */
	if (!e->circuitCount) return false;
	for (int i = 0; i < e->circuitCount && i < MENUS_MAX_EVENT_CIRCUITS; i++) {
		const MenusCircuit *c = menusFindCircuit(flow->pack, e->circuits[i]);
		if (!c || !scoreFileThere(e, race, i, (c->flags & MENUS_PACK_ROOT) ? "" : c->dir)) return false;
	}
	return true;
}

/* The roof flags of the car for the options page, from the pack's car_groups.txt when it has one. The colour table and
 * the RegPlate come from the pack's car_groups.txt since E29; a pack without them gives no COLOUR row and the page keeps
 * the plate the challenge already uses. */
static bool carInfo(const MenusFlow *flow, const char *carId, CaoCar *out)
{
	static CarPack pack;
	static int tried;     /* 0 not tried, 1 loaded, 2 absent or unusable */
	if (!tried) tried = carPackLoad(&pack, flow->packRoot ? flow->packRoot : g_root) == CAR_PACK_OK ? 1 : 2;
	if (tried != 1) return false;
	for (int i = 0; i < pack.list.carCount; i++) {
		if (strcmp(pack.list.cars[i].ident, carId)) continue;
		out->topless = pack.list.cars[i].topless;
		out->hard = pack.list.cars[i].hard;
		out->soft = pack.list.cars[i].soft;
		/* E29: the pack's RegPlate and colour table, when it has them (candidate-1213 and older do not) */
		out->regPlate = pack.list.cars[i].regPlate[0] ? pack.list.cars[i].regPlate : NULL;
		out->colourCount = pack.list.cars[i].colourCount;
		for (int k = 0; k < out->colourCount && k < CAO_COLOURS_MAX; k++)
			out->colours[k] = (CaoColour){pack.list.cars[i].colours[k].name, pack.list.cars[i].colours[k].c0,
			                              pack.list.cars[i].colours[k].c1};
		return true;
	}
	return false;
}

/* EXHIBITION (E27, handler 0x8c0c6c5a): the plan is built when the garage button is pressed and kept here for the
 * race loader (menus3dsExhibitionPlan). */
static QrDemoPlan g_exhibitionPlan;

static bool exhibition(const MenusFlow *flow, int browsedCar, const char **circuit, float *timeoutSec, int *forcedHour)
{
	QrDemoPlan plan;
	ExhDemoClock clock;
	if (!exhBuildClock(flow->pack, browsedCar, &((MenusFlow *)flow)->randState, &plan, &clock)) return false;
	*forcedHour = clock.hour;
	g_exhibitionPlan = plan;
	diagLog("EXHIBITION plan circuit=%s cars=%d car=%d viewed=%d timeout=%.0fs hour=%d", plan.circuit, plan.carCount, browsedCar,
	        plan.viewedCar, (double)plan.timeoutSec, clock.hour);
	*circuit = plan.circuit;
	*timeoutSec = plan.timeoutSec;
	return true;
}

const QrDemoPlan *menus3dsExhibitionPlan(void) { return &g_exhibitionPlan; }

void menus3dsInit(MenusFlow *flow, const MenusPack *pack, const char *root)
{
	g_root = root;
	menus3dsInvalidateDisplayProbes();
	menusFlowInit(flow, pack && pack->buf ? pack : NULL, probeAdmission, flow);
	flow->packRoot = root;
	{   /* D38: one line for the player's car region */
		bool fromPack;
		const char *region = menusHomeRegion(flow->pack, &fromPack);
		diagLog("HOMECITY player car region %s (%s)", region, fromPack ? "pack HomeCity" : "pack has no HomeCity: default sf");
	}
	flow->opponentsCheck = opponentsCheck;
	flow->scoreCheck = scoreCheck;
	flow->carInfo = carInfo;
	flow->exhibition = exhibition;
	memset(g_scoreAnswer, 0, sizeof g_scoreAnswer);
	aiOpponentsMenuForget();
	memset(g_shown, 0, sizeof g_shown);
}

const char *menus3dsInputHint(MenusState state)
{
	switch (state) {
	case MENUS_SPLASH: return "A Next   START Skip";
	case MENUS_TITLE: return "A / START   Begin";
	case MENUS_ATTRACT: return "Any button   Back";
	case MENUS_PAUSE: return "A Select   B Resume";
	case MENUS_CONFIRM: return "A Select   B Cancel";
	case MENUS_PRERACE: return "A Select   B Leave";
	case MENUS_RESULTS: return "A Select   B List";
	case MENUS_SETTINGS: return "A Select   B Discard";
	case MENUS_TRIAL_CREATE: return "Left/Right Change   A Select";
	case MENUS_GARAGE: return "L/R Page   A Select   B Back";
	case MENUS_MODE: case MENUS_CHAPTERS: case MENUS_EVENTS:
	case MENUS_CITY: case MENUS_CIRCUITS: case MENUS_OPTIONS:
	case MENUS_WELCOME: case MENUS_RECORDS: case MENUS_RECORD_DETAIL:
		return "A Select   B Back";
	default: return "A Select   B Back";
	}
}

const char *menus3dsBackLabel(MenusState state)
{
	switch (state) {
	case MENUS_HOME: return "Quit";
	case MENUS_PAUSE: return "Resume";
	case MENUS_CONFIRM: return "Cancel";
	case MENUS_INTERNET: case MENUS_TRIAL_CREATE: case MENUS_TRIAL_SELECT: case MENUS_SPEED_CAR: case MENUS_SPEED_CITY:
	case MENUS_MODE: case MENUS_GARAGE: case MENUS_CAR_CHALLENGE: case MENUS_CAR_OPTIONS: case MENUS_CHAPTERS: case MENUS_EVENTS:
	case MENUS_CITY: case MENUS_CIRCUITS: case MENUS_OPTIONS: case MENUS_SETTINGS:
	case MENUS_WELCOME: case MENUS_RECORDS: case MENUS_RECORD_DETAIL:
	case MENUS_PRERACE: case MENUS_RESULTS: case MENUS_PRACTICE_STAGES: case MENUS_CONTROLS: case MENUS_CHEATS:
		return "Back";
	default: return NULL;
	}
}

unsigned menus3dsButtons(uint32_t k)
{
	unsigned b = 0;
	if (k & KEY_A) b |= MENUS_BTN_A;
	if (k & KEY_B) b |= MENUS_BTN_B;
	if (k & KEY_X) b |= MENUS_BTN_X;
	if (k & KEY_Y) b |= MENUS_BTN_Y;
	if (k & KEY_START) b |= MENUS_BTN_START;
	if (k & KEY_SELECT) b |= MENUS_BTN_SELECT;
	if (k & (KEY_DUP | KEY_CPAD_UP)) b |= MENUS_BTN_UP;
	if (k & (KEY_DDOWN | KEY_CPAD_DOWN)) b |= MENUS_BTN_DOWN;
	if (k & (KEY_DLEFT | KEY_CPAD_LEFT)) b |= MENUS_BTN_LEFT;
	if (k & (KEY_DRIGHT | KEY_CPAD_RIGHT)) b |= MENUS_BTN_RIGHT;
	if (k & KEY_L) b |= MENUS_BTN_L;
	if (k & KEY_R) b |= MENUS_BTN_R;
	return b;
}

static void renderMenuAction(const MenusFlow *flow, MenusAction action, MenusViewLines out)
{
	if (action != MENUS_ACT_START_RACE) {
		menus3dsRender(flow, out);
		return;
	}
	memset(out, 0, sizeof(MenusViewLines));
	snprintf(out[0], sizeof out[0], "Loading %s", flow->launch.circuit ? flow->launch.circuit : "race");
	if (flow->launch.circuitCount > 1)
		snprintf(out[1], sizeof out[1], "Circuit %u of %u",
		         (unsigned)flow->launch.circuitIndex + 1, (unsigned)flow->launch.circuitCount);
}

typedef enum { CONSOLE_FORCE, CONSOLE_FULL_ON_CHANGE, CONSOLE_CHANGED_ROWS } ConsoleRedraw;

static void drawConsoleAction(const MenusFlow *flow, MenusAction action, ConsoleRedraw redraw)
{
	if (!g_console) return;
	MenusViewLines v;
	renderMenuAction(flow, action, v);
	if (action == MENUS_ACT_NONE && !v[MENUS_VIEW_ROWS - 1][0]) {
		const char *hint = NULL;
		switch (flow->state) {
		case MENUS_PRERACE: hint = "A Select   B Leave"; break;
		case MENUS_PAUSE: hint = "A select   B resume"; break;
		case MENUS_CONFIRM: hint = "A select   B cancel"; break;
		case MENUS_SETTINGS: hint = "A select   B discard edits"; break;
		case MENUS_HOME: hint = "D-pad move   A select"; break;
		default: break;
		}
		if (hint) snprintf(v[MENUS_VIEW_ROWS - 1], sizeof v[0], "%s", hint);
	}
	if (redraw != CONSOLE_FORCE && !memcmp(v, g_shown, sizeof v)) return;
	/* Absolute cursor moves; rows are padded so a shorter row clears the old text. */
	for (int r = 0; r < MENUS_VIEW_ROWS; r++) {
		if (redraw == CONSOLE_CHANGED_ROWS && !strncmp(v[r], g_shown[r], MENUS_CONSOLE_COLS)) continue;
		printf("\x1b[%d;1H%-*.*s", r + 1, MENUS_CONSOLE_COLS, MENUS_CONSOLE_COLS, v[r]);
	}
	memcpy(g_shown, v, sizeof v);
	fflush(stdout);
}

void menus3dsDraw(const MenusFlow *flow, bool force)
{
	drawConsoleAction(flow, MENUS_ACT_NONE, force ? CONSOLE_FORCE : CONSOLE_FULL_ON_CHANGE);
}

static MenusAction stepMenu(MenusFlow *flow, u32 down, int benchmarkRace, unsigned *budget)
{
	if (benchmarkRace < 0) {
		MenusAction action = menusFlowStep(flow, menusFeButtons(flow, menus3dsButtons(down)));
		if (action == MENUS_ACT_EXIT_APP && flow->state == MENUS_TITLE && (down & KEY_SELECT))
			diagLog("FRONTEND exit title-select");
		return action;
	}
	if (!*budget) {
		flow->message = "benchmark menu input budget exhausted";
		return MENUS_ACT_EXIT_APP;
	}
	--*budget;
	return menusFlowChapterBenchmarkStep(flow, benchmarkRace);
}

/* citro2d touch list: Citro3D is up only while the frontend runs (raceSession owns its own init). */
static void clearMenuTopScreen(void)
{
	for (int i = 0; i < 2; i++) {
		u16 w, h;
		u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
		if (fb) memset(fb, 0, (size_t)w * h * gspGetBytesPerPixel(gfxGetScreenFormat(GFX_TOP)));
		gfxFlushBuffers();
		gfxScreenSwapBuffers(GFX_TOP, false);
	}
}

/* Original disc background per frontend state (names match work/files/ASYNC/PIC_*.IMG; the mapping is by the
 * screen's name and checked by eye against the Flycast captures, not yet traced in MSR.BIN). */
static const char *backgroundFor(MenusState s)
{
	switch (s) {
	case MENUS_SPLASH: return "PIC_SEGA";
	case MENUS_TITLE: case MENUS_ATTRACT: case MENUS_BOOT: return "PIC_MSR_LOGO";
	case MENUS_MODE: return "PIC_DETAILS";
	case MENUS_HOME: case MENUS_WELCOME: return "PIC_HOME";
	case MENUS_GARAGE: case MENUS_CAR_CHALLENGE: case MENUS_CAR_OPTIONS: return "PIC_GARAGE";
	case MENUS_CHAPTERS: case MENUS_EVENTS: return "PIC_CHAPTER";
	case MENUS_CITY: case MENUS_CIRCUITS: return "PIC_CITIES";
	case MENUS_SPEED_CAR: return "PIC_GARAGE";
	case MENUS_SPEED_CITY: case MENUS_TRIAL_CREATE: case MENUS_TRIAL_SELECT:
	case MENUS_PRERACE: return "PIC_TIMEATTACK";
	case MENUS_PAUSE: case MENUS_CONFIRM: return "PIC_QUIT";
	case MENUS_RESULTS: return "PIC_RESULTS";
	case MENUS_OPTIONS: case MENUS_SETTINGS: case MENUS_CHEATS: return "PIC_OPTIONS";
	case MENUS_RECORDS: case MENUS_RECORD_DETAIL: return "PIC_RECORDS";
	case MENUS_ENDGAME: return "PIC_ENDGAME";
	default: return "PIC_HOME";
	}
}

/* QA only: <root>qa_menu_script.txt = button names (A B X Y START SELECT UP DOWN LEFT RIGHT L R) pressed one per
 * 4 s, so a hidden emulator run can tour the frontend and be screenshotted on a timer. Absent file = no effect. */
static u32 qaScriptKeys(void)
{
	static char tok[64][8];
	static int count = -1, next;
	static u64 last;
	if (count < 0) {
		count = 0;
		char path[160];
		snprintf(path, sizeof path, "%sqa_menu_script.txt", g_root);
		FILE *f = fopen(path, "r");
		if (f) {
			while (count < 64 && fscanf(f, "%7s", tok[count]) == 1) count++;
			fclose(f);
		}
		last = osGetTime();
	}
	if (next >= count || osGetTime() - last < 4000) return 0;
	last = osGetTime();
	const char *t = tok[next++];
	static const struct { const char *n; u32 k; } map[] = {
		{"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"START", KEY_START}, {"SELECT", KEY_SELECT},
		{"UP", KEY_DUP}, {"DOWN", KEY_DDOWN}, {"LEFT", KEY_DLEFT}, {"RIGHT", KEY_DRIGHT}, {"L", KEY_L}, {"R", KEY_R},
	};
	for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) if (!strcmp(t, map[i].n)) return map[i].k;
	return 0;
}

static const char *pageTitleFor(MenusState s)
{
	switch (s) {
	case MENUS_MODE: return "Game Mode Select";
	case MENUS_HOME: return "Home";
	case MENUS_INTERNET: return "Internet";
	case MENUS_SPEED_CAR: case MENUS_SPEED_CITY: return "Speed Challenge";
	case MENUS_TRIAL_CREATE: return "Create Time Trial";
	case MENUS_TRIAL_SELECT: return "Select Time Trial";
	case MENUS_GARAGE: return "Your Garage";
	case MENUS_WELCOME: return "Street Racing";
	case MENUS_CHAPTERS: return "Chapter Select";
	case MENUS_EVENTS: return "Event Select";
	case MENUS_CITY: return "City Select";
	case MENUS_CIRCUITS: return "Circuit Select";
	case MENUS_PRERACE: return "Race Setup";
	case MENUS_PAUSE: return "Paused";
	case MENUS_RESULTS: return "Results";
	case MENUS_OPTIONS: return "Options";
	case MENUS_CHEATS: return "Cheat Modes";
	case MENUS_RECORDS: case MENUS_RECORD_DETAIL: return "Records";
	case MENUS_SETTINGS: return "Settings";
	case MENUS_CONFIRM: return "Are you sure?";
	default: return "";
	}
}

void menus3dsApplyPageStyle(MenusState state)
{
	dash3dsSetBackground(g_root, backgroundFor(state));
	dash3dsSetPageTitle(pageTitleFor(state));
}

bool menus3dsPrefetchPauseBackground(void)
{
	/* Every page the race loop can open (main.c): pause and its confirmation, results, the next circuit's setup. */
	static const MenusState inRace[] = {MENUS_PAUSE, MENUS_RESULTS, MENUS_PRERACE};
	for (unsigned i = 0; i < sizeof inRace / sizeof inRace[0]; i++) dash3dsHoldBackground(g_root, backgroundFor(inRace[i]));
	return dash3dsPrefetchBackground(g_root, backgroundFor(MENUS_PAUSE));
}

static void logChapterReturn(const MenusFlow *flow, MenusAction action, unsigned *session, const char *submission)
{
	if (!*session) return;
	if (action != MENUS_ACT_NONE || flow->state != MENUS_EVENTS) {
		*session = 0;
	} else if (submission) {
		diagLog("FRONTEND returned race=%d session=%u page=chapter-events submission=%s",
		        flow->launch.raceIndex, *session, submission);
		*session = 0;
	}
}

/* Port messages shown over an original page (the original has no such lines). */
static const char *feNotice(const MenusFlow *flow)
{
	if (flow->message) return flow->message;
	if (flow->state == MENUS_SAVE_SELECT) return flow->saveNotice;   /* why there is no file to load, if so */
	return NULL;
}

/* The original Home page has no state lines under its buttons (T8, 13 Dec: the port printed "Pack data_rev ..."
 * and "Choose a car in Your Garage" there). What they said goes to the log, once per change. */
static void logHomeNotice(const MenusFlow *flow, const char *status)
{
	static char last[160];
	const char *line = !flow->pack ? "Circuit catalog missing" :
	                   flow->soundNotice ? flow->soundNotice : flow->saveNotice ? flow->saveNotice : flow->packNotice;
	char now[160];
	snprintf(now, sizeof now, "%s | %s", line ? line : "", status ? status : "");
	if (!strcmp(now, last)) return;
	snprintf(last, sizeof last, "%s", now);
	if (line || (status && *status)) diagLog("FRONTEND home notice: %s%s%s", line ? line : "", line && status && *status ? " | " : "", status ? status : "");
}

/* One log line per page change and per overlay open/close, so a walk on the emulator or the console can assert on what
 * the game did instead of on screenshot names (T6, 13 Dec). Page change only: nothing here runs per frame but two compares. */
static void logPageChange(const MenusFlow *flow)
{
	static int lastPage = -1;
	static bool lastMessage = false;
	if ((int)flow->state != lastPage) {
		diagLog("FRONTEND page=%s from=%s", menusStateName(flow->state), lastPage < 0 ? "none" : menusStateName((MenusState)lastPage));
		lastPage = (int)flow->state;
	}
	const bool message = flow->message != NULL;
	if (message != lastMessage) {
		diagLog("FRONTEND overlay=message %s page=%s%s%s", message ? "open" : "close", menusStateName(flow->state),
		        message ? " text=" : "", message ? flow->message : "");
		lastMessage = message;
	}
}

/* PAGEHITCH (T6, 13 Dec): a frame that holds a page change (or the one after it) and takes over 33 ms logs where the time
 * went, in the style of SIMHITCH. Measuring only; nothing here changes what the menus do. The host may lower the limit
 * with MSR_PAGEHITCH_MS so a test can force the line (the console has no environment). */
/* On the host svcGetSystemTick is a virtual clock (the host shim), so the steps would all read 0: host_3ds.c supplies the
 * real clock as msrHostWallTick (weak here: absent on the console, where the system tick is real). */
extern u64 msrHostWallTick(void) __attribute__((weak));
static u64 phNow(void) { return msrHostWallTick ? msrHostWallTick() : svcGetSystemTick(); }
enum { PH_INPUT, PH_SCAN, PH_AUDIO, PH_VIEW, PH_BEGIN, PH_DRAW, PH_END, PH_COUNT };
static void pageHitch(const MenusFlow *flow, MenusState from, bool changed, const u64 *tick)
{
	static double limitMs = -1.0;
	static bool carry = false;   /* the frame after a page change is watched too: the new page's art loads while it draws */
	static MenusState carryFrom = MENUS_BOOT;
	float bgRead, bgFlush;
	dash3dsBackgroundTimes(&bgRead, &bgFlush);   /* taken every frame, so that a line holds only its own frame's */
	if (limitMs < 0.0) {
		const char *e = getenv("MSR_PAGEHITCH_MS");
		limitMs = e ? atof(e) : 33.0;
		if (limitMs < 0.0) limitMs = 33.0;
	}
	if (changed) { carry = true; carryFrom = from; }
	else if (carry) from = carryFrom;
	else return;
	double ms[PH_COUNT];
	for (int i = 0; i < PH_COUNT; i++) ms[i] = (double)(tick[i + 1] - tick[i]) * 1000.0 / SYSCLOCK_ARM11;
	const double total = (double)(tick[PH_COUNT] - tick[0]) * 1000.0 / SYSCLOCK_ARM11;
	if (total > limitMs)
		diagLog("PAGEHITCH from=%s to=%s ms=%.1f%s input=%.1f scan=%.1f audio=%.1f view=%.1f frame_begin=%.1f draw=%.1f frame_end=%.1f bg_read=%.1f bg_flush=%.1f "
		        "(input = key read and menu step; scan = card rescan and profile work; audio = feAudioFrame; view = text build; "
		        "frame_begin = wait for the previous frame; draw = page art and text, of which bg_read = backdrop card reads and "
		        "bg_flush = their texture flush)",
		        menusStateName(from), menusStateName(flow->state), total, changed ? "" : " (frame after)",
		        ms[PH_INPUT], ms[PH_SCAN], ms[PH_AUDIO], ms[PH_VIEW], ms[PH_BEGIN], ms[PH_DRAW], ms[PH_END], bgRead, bgFlush);
	if (!changed) carry = false;
}

static MenusAction runTouch(MenusFlow *flow, int benchmarkRace, unsigned *budget,
                           void (*onStart)(const MenusLaunch *, int), void (*onSave)(MenusAction),
                           unsigned returnedChapterSession)
{
	DashMenuLayout layout = {.cursorItem = -1};
	QuickPanel grid = {0};
	HandheldPanel setup = {0};
	u64 setupSavedUntil = 0;
	MenusAction a = MENUS_ACT_EXIT_APP;
	unsigned frame = 0;
	bool presented = false;   /* has any frame of this session drawn: the first one must (see below) */
	char status[MENUS_VIEW_COLS + 1];
	/* HOTFIX-3.1: the top screen shows a title card while menus run (it was black, or the last race frame). */
	diagBeginPhase("frontend-title-open");
	bool title = dash3dsTitleOpen();
	if (!title && !aptShouldClose()) clearMenuTopScreen();
	menus3dsSetConsole(false);
	diagProgress();
	for (;;) {
		u64 hitchTick[PH_COUNT + 1];
		hitchTick[0] = phNow();
		diagMark("frontend-touch-applet");
		if (!aptMainLoop()) break;
		diagMark("frontend-touch-input");
		hidScanInput();
		u32 down = menuKeysDown() | (benchmarkRace < 0 ? qaScriptKeys() : 0);
		MenusState startedPage = flow->state;
		int startedCursor = flow->cursor;
		int startedSplash = flow->splashIndex;
		int hit = DASH_MENU_NONE;
		const bool original = menusFeCovers(flow);   /* the original page was on screen: it owns the tap */
		bool tapped = false;
		touchPosition feTouch = {0};
		if ((original || g_stereo.open || grid.open || setup.open) && benchmarkRace < 0 && (down & KEY_TOUCH) && !menus3dsButtons(down)) {
			hidTouchRead(&feTouch);
			tapped = true;
		} else if (benchmarkRace < 0 && (down & KEY_TOUCH) && !menus3dsButtons(down)) {
			touchPosition tp;
			hidTouchRead(&tp);
			hit = dashMenuHit(&layout, tp.px, tp.py);
		}
		/* A confirming tap gets one input step on the page that supplied its hitbox. */
		if (g_stereo.open) {
			stepPlayer(down, tapped ? &feTouch : NULL);
			a = MENUS_ACT_NONE;
		} else if (setup.open) {
			const u32 pad = down & ~(KEY_CPAD_LEFT | KEY_CPAD_RIGHT | KEY_CPAD_UP | KEY_CPAD_DOWN);
			bool apply = handheldStep(&setup, menus3dsButtons(pad), tapped ? feTouch.px : -1, tapped ? feTouch.py : -1);
			if (setup.saveRequested) {
				SavesFs fs;
				savesFsPosix(&fs);
				apply = handheldSaveFinished(&setup, handheldSave(&fs, g_root, &setup.draft));
				if (apply) setupSavedUntil = osGetTime() + 2400;
				diagLog("3DS SETUP save=%s", apply ? "verified" : "unconfirmed");
			}
			if (!setup.open) {
				dashMenuInvalidate(&layout);
				if (apply) {
					const HandheldPrefs *prefs = handheldSession();
					ControlsConfig cfg;
					controlsDefaultConfig(&cfg);
					handheldControls(prefs, &cfg);
					diagLog("3DS SETUP apply screen=%u night=%u dead_zone=%d pedal_ticks=%d",
					        prefs->wide ? 800u : 400u, prefs->night, cfg.deadZone, cfg.rampFrames);
				} else diagLog("3DS SETUP cancel");
			}
			a = MENUS_ACT_NONE;
		} else if (!original && benchmarkRace < 0 && flow->state == MENUS_SETTINGS &&
		           (hit == DASH_MENU_HANDHELD || menus3dsButtons(down) == MENUS_BTN_Y)) {
			dash3dsStopReader();
			dashMenuInvalidate(&layout);
			setupSavedUntil = 0;
			handheldOpen(&setup, renderFrameWideSupported(), renderFrameWantsWide());
			diagLog("3DS SETUP open source=%s wide_available=%u", hit == DASH_MENU_HANDHELD ? "touch" : "pad",
			        (unsigned)setup.canWide);
			a = MENUS_ACT_NONE;
		} else if (grid.open) {
			quickPanelStep(&grid, flow, menus3dsButtons(down), tapped ? feTouch.px : -1, tapped ? feTouch.py : -1);
			if (!grid.open) {
				dashMenuInvalidate(&layout);
				diagLog("QUICK SETUP close laps=%d time=%d weather=%d rivals=%d",
				        flow->quickLaps, flow->quickTimeOfDay, flow->quickWeather, menusQuickOppCount(flow));
			}
			a = MENUS_ACT_NONE;
		} else if (!original && benchmarkRace < 0 && flow->state == MENUS_PRERACE && flow->source == MENUS_SRC_QUICK &&
		           (hit == DASH_MENU_QUICK || menus3dsButtons(down) == MENUS_BTN_Y)) {
			grid = (QuickPanel){.open = true};
			dashMenuInvalidate(&layout);
			diagLog("QUICK SETUP open source=%s", hit == DASH_MENU_QUICK ? "touch" : "pad");
			a = MENUS_ACT_NONE;
		} else if (tapped) {
			a = menusFeTouch(flow, feTouch.px, feTouch.py);
			if (a == MENUS_ACT_NONE) a = stepMenu(flow, 0, benchmarkRace, budget);
		} else if (hit != DASH_MENU_NONE && (hit == layout.cursorItem || hit == DASH_MENU_UP || hit == DASH_MENU_DOWN || hit == DASH_MENU_BACK)) {
			a = menus3dsTouchItem(flow, hit, layout.cursorItem);
		} else {
			a = stepMenu(flow, down, benchmarkRace, budget);
			if (hit >= 0 && a == MENUS_ACT_NONE && flow->state == startedPage && flow->cursor == startedCursor)
				menus3dsTouchItem(flow, hit, layout.cursorItem);
		}
		if (a == MENUS_ACT_STEREO) {
			dash3dsStopReader();
			dashMenuInvalidate(&layout);
			if (!openPlayer()) flow->message = "Radio files unavailable";
			a = MENUS_ACT_NONE;
		}
		if (!menusFeReady()) flow->profilePages = false;   /* the art broke: the port menus' short way again */
		/* a race's autosave or the lid may have written since: look again before the pages that ask */
		if (flow->profilePages && flow->state != startedPage &&
		    (flow->state == MENUS_MODE || flow->state == MENUS_FILE_SAVE)) {
			dash3dsStopReader();   /* the scan reads the card too */
			menusProfileScan(flow);
		}
		hitchTick[PH_INPUT + 1] = phNow();
		if (flow->request != MENUS_PROF_NONE) dash3dsStopReader();   /* no backdrop read runs against a save or a load (E125 rule 3); the page's read restarts next frame */
		menusProfileRun(flow);   /* the profile pages' card work, when the flow asks for it */
		hitchTick[PH_SCAN + 1] = phNow();
		logPageChange(flow);
		if (flow->state == MENUS_CREDITS) {
			if (!g_creditsActive) {
				char cpath[192], tpath[64];
				snprintf(cpath, sizeof cpath, "%sfe/credits.bin", g_root);
				menusCreditsLoadFile(&g_creditsPack, cpath);
				menusCreditsStart(&g_creditsState, g_creditsPack.buf ? &g_creditsPack : NULL);
				g_creditsActive = true;
				if (audioCdTrackPath(MENUS_CREDITS_MUSIC_TRACK, tpath, sizeof tpath) == 0)
					feAudioPlayTrack(tpath);
				diagLog("CREDITS start cards=%u scroll=%u track=%d",
				        (unsigned)g_creditsPack.cardCount, (unsigned)g_creditsPack.scrollCount,
				        MENUS_CREDITS_MUSIC_TRACK);
			}
			flow->creditsLineCount = menusCreditsFormatView(&g_creditsState, flow->creditsLines, 4);
			if (menusCreditsStep(&g_creditsState)) {
				menusCreditsFree(&g_creditsPack);
				g_creditsActive = false;
				feAudioStopTrack();
				flow->state = MENUS_CHAPTERS;
				flow->cursor = 0;
			}
		} else if (g_creditsActive) {
			menusCreditsFree(&g_creditsPack);
			g_creditsActive = false;
			feAudioStopTrack();
		}
		if (flow->state != startedPage || flow->cursor != startedCursor || flow->splashIndex != startedSplash)
			dashMenuInvalidate(&layout);
		if (g_stereo.open) {
			menusFlowTakeCue(flow);
			raceRadioUpdate(&g_player, false);
		} else feAudioFrame(flow);
		hitchTick[PH_AUDIO + 1] = phNow();
		if (onStart && a == MENUS_ACT_START_RACE) onStart(&flow->launch, benchmarkRace);
		MenusViewLines v;
		diagMark("frontend-touch-view");
		const bool saving = benchmarkRace < 0 && onSave &&
		                    (a == MENUS_ACT_SAVE_GAME || a == MENUS_ACT_SAVE_SETTINGS ||
		                     a == MENUS_ACT_DISCARD_CAR || a == MENUS_ACT_CHEAT_AUTO ||
		                     a == MENUS_ACT_CHALL_SKIP);
		if (saving) {
			memset(v, 0, sizeof v);
			snprintf(v[0], sizeof v[0], "%s", a == MENUS_ACT_SAVE_SETTINGS ? "Saving settings..." :
			         a == MENUS_ACT_DISCARD_CAR ? "Discarding car..." :
			         a == MENUS_ACT_CHEAT_AUTO ? "Updating unlocks..." :
			         a == MENUS_ACT_CHALL_SKIP ? "Awarding car..." : "Saving game...");
		} else renderMenuAction(flow, a, v);
		if (a == MENUS_ACT_START_RACE)
			snprintf(status, sizeof status, "LOADING %s ...", flow->launch.circuit ? flow->launch.circuit : "RACE");
		else if (a == MENUS_ACT_NONE && flow->state == MENUS_HOME) {
			const char *summary = !flow->pack ? "Circuit catalog missing" :
			                      flow->profile.garageSlot < 0 ? "Choose a car in Your Garage" : v[0];
			snprintf(status, sizeof status, "%s", summary);
			snprintf(v[0], sizeof v[0], "Main menu");
		} else if (a == MENUS_ACT_NONE && flow->state == MENUS_PRERACE) {
			const char *circuit = menusFlowSelectedCircuit(flow);
			const MenusCircuit *entry = circuit ? menusFindCircuit(flow->pack, circuit) : NULL;
			snprintf(status, sizeof status, "%s", entry ? entry->name : circuit ? circuit : "");
		} else status[0] = '\0';
		hitchTick[PH_VIEW + 1] = phNow();
		diagMark("frontend-touch-frame-begin");
		bool frameStarted = C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		bool drew = false;   /* a frame that draws nothing is not presented: the screens keep the last picture */
		const u64 menuDrawStart = svcGetSystemTick();
		hitchTick[PH_BEGIN + 1] = phNow();
		hitchTick[PH_DRAW + 1] = hitchTick[PH_BEGIN + 1];
		if (frameStarted) {
			diagMark("frontend-touch-draw");
			if (g_stereo.open) {
				drawPlayer(v, title, frame++);
				drew = true;
			} else if ((a == MENUS_ACT_NONE || saving) && menusFeCovers(flow)) {
				dashMenuInvalidate(&layout);
				dash3dsStopReader();   /* the port backdrop's read ends when an original page takes the screens (E125 Q4a) */
				drew = menusFeDraw(flow, dash3dsMenuTarget(true), dash3dsMenuTarget(false), saving ? v[0] : feNotice(flow),
				            flow->state == MENUS_HOME && !saving && flow->pack && flow->profile.garageSlot >= 0 ? status : NULL);
				if (flow->state == MENUS_HOME && !saving) logHomeNotice(flow, flow->profile.garageSlot < 0 || !flow->pack ? status : NULL);
			} else {
				const MenusSplashInfo *sp = flow->state == MENUS_SPLASH ? menusSplashInfo(flow->splashIndex) : NULL;
				/* A new page's backdrops (two 256 KB card reads, 175 ms in one frame) come in a slice a frame; until
				 * they are in nothing is drawn and the screens keep the last page (T8's PAGEHITCH numbers). */
				/* E125 Q4c. Reuse the last complete art for the one banner frame. A cancelled read has
				 * invalidated both textures, so the normal fallback draws instead. Applying a new page style
				 * here would synchronously read two files and fade the only status frame to black. */
				const bool banner = saving || a == MENUS_ACT_START_RACE;
				if (banner || dash3dsBackgroundReady(g_root, sp ? sp->backdrop : backgroundFor(flow->state), 8)) {
					drew = true;
					if (banner) {
						char heading[48];
						if (!saving) menusViewLoadingTitle(flow, heading, sizeof heading);
						dash3dsPrepareBanner(saving ? pageTitleFor(flow->state) : heading);
					} else if (sp) {
						/* Each splash page has its own backdrop. Setting the page style's first made both be read
						 * from the card again every frame (3 fps, and the fade never left black). */
						dash3dsSetPageTitle(pageTitleFor(MENUS_SPLASH));
						if (sp->caption && *sp->caption) snprintf(status, sizeof status, "%s", sp->caption);
					} else menus3dsApplyPageStyle(flow->state);
					if (setup.open) {
						circlePosition circle = {0};
						hidCircleRead(&circle);
						dash3dsDrawHandheld(&setup, circle.dx);
					} else if (!banner && a == MENUS_ACT_NONE && flow->state == MENUS_SETTINGS)
						dash3dsDrawSettings(v, &layout, menus3dsBackLabel(flow->state),
						                    setupSavedUntil && osGetTime() < setupSavedUntil);
					else if (grid.open) dash3dsDrawQuickPanel(flow, &grid);
					else if (!banner && a == MENUS_ACT_NONE && flow->state == MENUS_PRERACE && flow->source == MENUS_SRC_QUICK)
						dash3dsDrawQuickSetup(v, &layout, menus3dsBackLabel(flow->state));
					else dash3dsDrawMenu(v, &layout, menus3dsInputHint(flow->state), a == MENUS_ACT_NONE ? menus3dsBackLabel(flow->state) : NULL);
					if (title) {
						MenusEventPreview preview;
						const bool show = !banner && a == MENUS_ACT_NONE && menusViewEventPreview(flow, &preview);
						/* Quick Race already names the circuit in the route preview. */
						const char *line = show && flow->state == MENUS_PRERACE ? "" : status;
						dash3dsDrawTitle(frame++, line, show ? &preview : NULL);
					}
				}
			}
			/* The first frame of the session and the first after a race: nothing was drawn yet and the screens hold the
			 * intro's or the race's last frame (top) and a black console (bottom): one flat menu colour on both, once. */
			if (!drew && !presented) {
				dash3dsDrawHold();
				diagLog("FRONTEND first frame: both screens cleared to the menu colour while the first page is read");
				drew = true;
			}
			presented = presented || drew;
			diagMark("frontend-touch-submit");
			hitchTick[PH_DRAW + 1] = phNow();
			C3D_FrameEnd(0);
			diagMenuFrame((float)((svcGetSystemTick() - menuDrawStart) * 1000.0 / SYSCLOCK_ARM11),
			              C3D_GetDrawingTime(), C3D_GetProcessingTime());
			diagProgress();
			diagPollReports();
		}
		hitchTick[PH_END + 1] = phNow();
		pageHitch(flow, startedPage, flow->state != startedPage || flow->splashIndex != startedSplash, hitchTick);
		logChapterReturn(flow, a, &returnedChapterSession, frameStarted && drew ? "citro2d" : NULL);
		if (saving) {
			if (aptShouldClose()) { a = MENUS_ACT_EXIT_APP; break; }
			dash3dsStopReader();   /* nothing reads the card while the save commits (E125 rule 3) */
			onSave(a);
			diagPhase("frontend");
		} else if (a != MENUS_ACT_NONE) break;
		a = MENUS_ACT_EXIT_APP;
	}
	if (g_stereo.open) closePlayer();
	if (g_creditsActive) {
		menusCreditsFree(&g_creditsPack);
		g_creditsActive = false;
		feAudioStopTrack();
	}
	diagBeginPhase("frontend-title-close");
	dash3dsTitleClose();
	menus3dsSetConsole(true);
	return a;
}

MenusAction menus3dsRun(MenusFlow *flow, int benchmarkRace, void (*onStart)(const MenusLaunch *, int),
                        void (*onSave)(MenusAction), unsigned returnedChapterSession)
{
	if (aptShouldClose()) return MENUS_ACT_EXIT_APP;
	unsigned budget = MENUS_MAX_EVENTS + MENUS_MAX_CHAPTERS + MENUS_SPLASH_PAGES + 16;
	if (g_touchUi) {
		if (flow->state == MENUS_BOOT && benchmarkRace < 0) introMoviePlay3ds(g_root);
		diagBeginPhase("frontend-graphics-init");
		if (C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
			MenusAction a = MENUS_ACT_EXIT_APP;
			diagBeginPhase("frontend-dashboard-open");
			bool ok = dash3dsOpen();
			if (ok) menusFeOpen(g_root);
			/* The profile pages come with the original art; the port menus keep their short way. */
			flow->profilePages = menusFeReady() && menusProfileBound() && benchmarkRace < 0;
			if (flow->profilePages) {
				for (int i = 0; i < 3; i++)
					if (!flow->nameDefault[i][0])
						snprintf(flow->nameDefault[i], sizeof flow->nameDefault[i], "%s", menusFeNameDefault(i));
				menusProfileScan(flow);
			}
			if (ok) {
				int n = snprintf(g_playerRoot, sizeof g_playerRoot, "%sradio/", g_root);
				flow->stereoAvailable = benchmarkRace < 0 && feAudioIsOpen() && n > 0 &&
				                        (size_t)n < sizeof g_playerRoot && raceRadioPlayerAvailable(g_root, g_playerRoot);
				a = runTouch(flow, benchmarkRace, &budget, onStart, onSave, returnedChapterSession);
				flow->stereoAvailable = false;
			}
			diagBeginPhase("frontend-dashboard-close");
			menusFeClose();   /* all frontend art is freed before a race loads */
			dash3dsClose();
			diagBeginPhase("frontend-graphics-close");
			C3D_Fini();
			if (aptShouldClose()) return MENUS_ACT_EXIT_APP;
			diagBeginPhase("frontend-console-clear");
			consoleClear();
			if (ok) return a;
		}
	}
	if (aptShouldClose()) return MENUS_ACT_EXIT_APP;
	diagBeginPhase("frontend-console-init");
	consoleClear();
	clearMenuTopScreen();
	diagBeginPhase("frontend-console-view");
	menus3dsDraw(flow, true);
	for (;;) {
		diagMark("frontend-console-applet");
		if (!aptMainLoop()) break;
		diagMark("frontend-console-input");
		hidScanInput();
		MenusAction a = stepMenu(flow, menuKeysDown(), benchmarkRace, &budget);
		logPageChange(flow);
		feAudioFrame(flow);
		if (onStart && a == MENUS_ACT_START_RACE) onStart(&flow->launch, benchmarkRace);
		diagMark("frontend-console-view");
		drawConsoleAction(flow, a, a == MENUS_ACT_NONE ? CONSOLE_CHANGED_ROWS : CONSOLE_FORCE);
		if (a != MENUS_ACT_NONE) return a;
		diagMark("frontend-console-present");
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
		logChapterReturn(flow, a, &returnedChapterSession, "console");
		diagProgress();
		diagPollReports();
	}
	return MENUS_ACT_EXIT_APP;
}

MenusAction menus3dsPauseFrame(MenusFlow *flow, uint32_t keysDown)
{
	MenusAction a = menusFlowStep(flow, menus3dsButtons(keysDown));
	menus3dsDraw(flow, false);
	return a;
}
#endif
