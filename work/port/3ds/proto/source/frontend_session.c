/* Frontend <-> profile <-> race glue (see frontend_session.h and
 * qa/integration/FRONTEND-SAVES-WIRE.md). Pure C99. */
#include "frontend_session.h"
#include "event_carchallenge.h"
#include "event_bonus.h"
#include "modes_rules.h"
#include "eventresult.h"
#include "controls.h"
#include "settings_msr.h"
#include "eventrules.h"

#include <time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define FLAG_AVAILABLE 1u
#define FLAG_ATTEMPTED 2u
#define FLAG_COMPLETED 4u
#define FLAG_TARGET    8u
#define FLAG_JOKER     0x10u

static bool countedMode(int mode)   /* 0x8c05c286 */
{
	return mode == 0 || mode == 1 || mode == 3 || mode == 5 || mode == 6;
}

bool fsessStoreInit(FsessStore *s, const SavesFs *fs, const char *sdRoot)
{
	char dir[SAVES_PATH_MAX];
	memset(s, 0, sizeof *s);
	s->fs = *fs;
	s->firstCounted = -1;
	s->jokerMax = MENUS_DEFAULT_MAX_JOKERS;
	s->jokerEvery = MENUS_DEFAULT_JOKERS_EVERY;
	s->loadResult = s->saveResult = SAVES_NOT_FOUND;
	int n = snprintf(dir, sizeof dir, "%s%s", sdRoot, FSESS_SAVE_SUBDIR);
	if (n <= 0 || (size_t)n >= sizeof dir) return false;
	return savesPaths(&s->paths, dir, FSESS_SAVE_NAME);
}

bool fsessChaptersFromPack(SavesChapterTable *t, const MenusPack *pack)
{
	savesChaptersInit(t);
	if (!pack || !pack->chapterCount || pack->chapterCount > SAVES_CHAPTERS || pack->eventCount > SAVES_MAX_RACES)
		return false;
	t->chapterCount = pack->chapterCount;
	t->raceCount = pack->eventCount;
	for (int c = 0; c < pack->chapterCount; c++) {
		t->chapters[c].firstRace = pack->chapters[c].firstRace;
		t->chapters[c].raceCount = pack->chapters[c].raceCount;
		t->chapters[c].cumBase = pack->chapters[c].cumBase;
	}
	for (int i = 0; i < pack->eventCount; i++) {
		const MenusEvent *e = &pack->events[i];
		if (e->index != i) return false;
		t->raceMode[i] = (uint8_t)e->mode;
		t->raceChapter[i] = (int8_t)e->chapter;
		t->raceHasThreshold[i] = e->hasThreshold;
		t->raceThreshold[i] = e->threshold;
	}
	return true;
}

static void newProfile(FsessStore *s, const MenusPack *pack)
{
	savesProfileNew(&s->profile, menusVar(pack, "DefaultFirstName", "Kats"),
	                menusVar(pack, "DefaultSecondName", "Sato"), menusVar(pack, "DefaultNickname", "Okama"));
	savesSettingsDefault(&s->settings);
	/* 0x8c018eda (new-game init 0x8c018ce8): +0xe4 = InitialJokers (0x8c1ac314),
	 * +0xe8 = JokersEvery (0x8c1ac31c). Without it the first Joker comes at Kudos > 0. */
	savesSetI32(&s->profile, SAVES_OFF_JOKERS, menusVarInt(pack, "InitialJokers", MENUS_DEFAULT_INITIAL_JOKERS));
	savesSetF32(&s->profile, SAVES_OFF_NEXT_JOKER, s->jokerEvery);
	/* 0x8c018d44: +0x3e4 = 3 usable garage slots (GARAGE_SLOT bonuses raise it to 6, 0x8c0c3970) */
	savesSetI32(&s->profile, 0x3E4, 3);
}

static bool bonusReady(const FsessStore *s)
{
	return s->extrasReady && s->routeCount > 0 && s->groupCount > 0;
}

static bool verifiedCompletion(void *user, int race)
{
	const FsessStore *s = user;
	return race >= 0 && race < SAVES_RACES && s->settings.progress[race].scoreKnown;
}

static SavesUnlockContext unlockContext(FsessStore *s)
{
	return (SavesUnlockContext){.table = &s->chapters, .groupCount = s->groupCount, .groups = s->groups,
	    .carChallengeRace = s->carChallengeRace, .carCount = s->carCount,
	    .jokerMax = s->jokerMax, .jokerEvery = s->jokerEvery,
	    .open = s->extrasReady && s->routeCount > 0 ? &s->openContext : NULL,
	    .completionVerified = verifiedCompletion, .completionUser = s};
}

static bool unclaimedCarSlots(const FsessStore *s)
{
	for (int i = 0; i < SAVES_GARAGE_SLOTS; ++i) {
		SavesGarageSlot slot;
		if (savesGarageGet(&s->profile, i, &slot) && slot.used) return false;
	}
	if (savesGetI32(&s->profile, SAVES_OFF_HIRED_CAR) >= 0) return false;
	for (int i = 0; i < SAVES_GROUPS; ++i)
		if (savesGroupFlags(&s->profile, i)) return false;
	for (int i = 0; i < s->chapters.raceCount; ++i)
		if (s->chapters.raceMode[i] == EVENT_CAR_CHALLENGE &&
		    (savesRaceFlags(&s->profile, i) || s->settings.progress[i].bestLapMs ||
		     s->settings.progress[i].scoreKnown)) return false;
	return !savesGetI32(&s->profile, SAVES_OFF_CAR_EARNED) && !savesGetI32(&s->profile, SAVES_OFF_AWARD_CAR);
}

static void admitCarCatalog(FsessStore *s, const MenusPack *pack)
{
	uint64_t expected = menusPackCarCatalogId(pack);
	if (!expected && !pack->carGroupCount && !pack->carCount && s->legacyGroupCount > 0 && s->legacyGroupCount <= CAR_GROUP_MAX &&
	    s->legacyCarCount > 0 && s->legacyCarCount <= CAR_LIST_MAX && s->legacyGroups && s->legacyCarChallengeRace) {
		/* Pack from before the frontend car rows: keep the car_groups.txt feed working (no catalog binding). */
		s->groupCount = s->legacyGroupCount;
		s->carCount = s->legacyCarCount;
		for (int i = 0; i < s->groupCount; ++i) s->groups[i] = s->legacyGroups[i];
		for (int i = 0; i < s->carCount; ++i) s->carChallengeRace[i] = s->legacyCarChallengeRace[i];
		return;
	}
	if (!s->chaptersReady || !s->catalogId || !expected) return;
	uint64_t stored = savesCarCatalogId(&s->settings);
	if (stored) {
		if (stored != expected || s->settings.catalogId != s->catalogId) return;
	} else {
		if (!unclaimedCarSlots(s) || !savesBindCarCatalog(&s->settings, expected)) return;
		if (s->loadResult == SAVES_OK) s->dirty = true;
	}
	s->groupCount = pack->carGroupCount;
	s->carCount = pack->carCount;
	for (int i = 0; i < s->groupCount; ++i) {
		const MenusCarGroup *group = &pack->carGroups[i];
		s->groups[i] = (SavesCarGroup){.carCount = group->carCount, .firstCar = group->firstCar,
		                              .chapter = (int8_t)group->chapter};
	}
	for (int i = 0; i < s->carCount; ++i) s->carChallengeRace[i] = pack->cars[i].challengeRace;
	if (!stored) {
		SavesUnlockContext u = unlockContext(s);
		savesOpenFreeCarGroups(&s->profile, &u);
		/* Earlier Chapter-bound profiles may already have earned other groups. */
		if (s->settings.catalogId == s->catalogId) savesApplyChapterCarUnlocks(&s->profile, &u);
	}
}

static bool hasBoundRouteTime(const FsessStore *s, const MenusPack *pack, const MenusRoute *route)
{
	if (!s->settings.timeAttackCatalogId || s->settings.timeAttackCatalogId != s->timeAttackCatalogId)
		return false;
	const MenusCircuit *c = menusFindCircuit(pack, route->circuit);
	return c && c->timeAttackRecordEligible && c->timeAttackRace == route->race &&
	    savesTimeAttackBest(&s->profile, route->race) > 0;
}

static bool canBindRouteCatalog(const FsessStore *s, const MenusPack *pack)
{
	for (int i = 0; i < pack->routeCount; ++i) {
		const MenusRoute *route = &pack->routes[i];
		SavesRaceRecord record;
		savesRaceGet(&s->profile, route->race, &record);
		if (!record.flags && (record.value4 == SAVES_NO_TIME_MS || !record.value4)) continue;
		/* A v4 lap can establish identity for its own slot. It did not grant availability. */
		if (record.flags != 0x0e || !hasBoundRouteTime(s, pack, route)) return false;
	}
	return true;
}

static void admitRouteCatalog(FsessStore *s, const MenusPack *pack)
{
	if (!s->chaptersReady || !s->routeCatalogId) return;
	uint64_t stored = s->settings.routeCatalogId;
	if (stored && (stored != s->routeCatalogId || s->settings.catalogId != s->catalogId)) return;
	if (!stored && !canBindRouteCatalog(s, pack)) return;
	s->settings.routeCatalogId = s->routeCatalogId;
	s->routeCount = pack->routeCount;
	if (!stored && s->loadResult == SAVES_OK) s->dirty = true;
	for (int i = 0; i < s->routeCount; ++i) {
		const MenusRoute *route = &pack->routes[i];
		if (!route->starter) continue;
		if (savesOpenCircuit(&s->profile, route->race)) {
			s->dirty = true;
		} else if (!stored && hasBoundRouteTime(s, pack, route)) {
			SavesRaceRecord record;
			savesRaceGet(&s->profile, route->race, &record);
			record.flags |= FLAG_AVAILABLE;
			savesRaceSet(&s->profile, route->race, &record);
		}
	}
}

static void resetAttribution(FsessStore *s)
{
	memset(s->raceScore, 0, sizeof s->raceScore);
	memset(s->raceScoreKnown, 0, sizeof s->raceScoreKnown);
	s->firstCounted = -1;
	for (int i = 0; s->chaptersReady && i < s->chapters.raceCount; i++)
		if (countedMode(s->chapters.raceMode[i])) { s->firstCounted = i; break; }
	/* +0xa4 = sum - discarded, so the not yet attributed part of the sum is total + discarded. */
	s->carry = s->settings.progressPresent ? s->settings.carriedKudos :
	    savesKudos(&s->profile) + savesKudosDiscarded(&s->profile);
	if (s->settings.progressPresent) {
		for (int i = 0; i < SAVES_RACES; ++i) {
			const SavesRaceProgress *progress = &s->settings.progress[i];
			s->raceScoreKnown[i] = progress->scoreKnown;
			s->raceScore[i] = progress->score;
		}
	}
}

/* D28: one home zone, the profile's. It is the profile's own word, or the home city's default from the frontend pack
 * (a new profile), and the race reads it through evbHomeGmtOverride; the pack manifest's value is the fallback for
 * boots with no profile only. */
void fsessSyncHomeZone(const FsessStore *s)
{
	int gmt = s->defaultHomeGmt;
	msrSettingsHomeGmt(&s->profile, &gmt);
	evbSetHomeGmt(gmt);
}

SavesResult fsessStoreLoad(FsessStore *s, const MenusPack *pack)
{
	s->chaptersReady = fsessChaptersFromPack(&s->chapters, pack);
	s->catalogId = menusPackCatalogId(pack);
	s->timeAttackCatalogId = menusPackTimeAttackCatalogId(pack);
	s->routeCatalogId = menusPackRouteCatalogId(pack);
	s->jokerMax = menusVarInt(pack, "MaxJokers", MENUS_DEFAULT_MAX_JOKERS);
	s->jokerEvery = (float)menusVarInt(pack, "JokersEvery", MENUS_DEFAULT_JOKERS_EVERY);
	s->extrasReady = savesExtrasFromPack(&s->extras, pack) &&
	    savesPackContexts(&s->packTables, pack, &s->extras, &s->openContext, &s->rewardContext);
	{
		int gmt = 0;
		savesPackHomeGmt(pack, &gmt);
		s->defaultHomeGmt = (int8_t)gmt;
	}
	const SavesGuardState guard = s->guard;
	SavesResult moved = SAVES_OK;
	SavesResult r = SAVES_NOT_FOUND;
	if (s->startingNew) s->asideSet = 0;
	else {
		moved = savesSetAsideForeign(&s->fs, &s->paths, s->catalogId, &s->asideSet);
		r = savesLoadForCatalog(&s->fs, &s->paths, s->catalogId, &s->profile, &s->settings);
	}
	s->held = false;
	s->asideBack = 0;
	s->asideNotice[0] = '\0';
	if (r == SAVES_NOT_FOUND && moved == SAVES_OK && !s->startingNew) {
		/* Same catalog id = same event table, so a set-aside save of this pack is safe to reuse. */
		s->asideBack = savesLoadAside(&s->fs, &s->paths, s->catalogId, &s->profile, &s->settings);
		if (s->asideBack) r = SAVES_OK;
	}
	if (s->asideBack)
		snprintf(s->asideNotice, sizeof s->asideNotice, "Loaded the save kept for this pack");
	else if (s->asideSet && r == SAVES_NOT_FOUND)   /* 38 characters, then the second console row */
		snprintf(s->asideNotice, sizeof s->asideNotice,
		         "New profile: save is from another pack Old one kept as " FSESS_SAVE_NAME ".old%d", s->asideSet);
	s->loadResult = r;
	s->guard = s->startingNew ? guard : savesGuardFromLoad(r);   /* a new game has not looked at the card */
	s->saveResult = SAVES_NOT_FOUND;
	s->saveAttempted = s->saveBlocked = false;
	s->dirty = false;
	s->carCount = s->groupCount = s->routeCount = 0;
	s->notice = NULL;
	if (s->asideBack) s->dirty = true;   /* nothing live on the card yet */
	if (r == SAVES_CATALOG_MISMATCH) {
		/* A reused session can still hold a different catalog's admitted profile. */
		newProfile(s, pack);
		resetAttribution(s);
		s->saveBlocked = true;
		s->notice = savesLoadMessage(r);
		return r;
	}
	switch (r) {
	case SAVES_OK: break;
	case SAVES_RECOVERED_TMP: case SAVES_RECOVERED_BAK:
		s->notice = savesLoadMessage(r);
		s->dirty = true;           /* rewrite main at the next autosave */
		break;
	case SAVES_NOT_FOUND:
		newProfile(s, pack);
		s->dirty = true;
		break;
	case SAVES_CORRUPT:
		newProfile(s, pack);
		s->notice = savesLoadMessage(r);
		s->dirty = true;
		break;
	case SAVES_NO_MEDIA:
		newProfile(s, pack);
		s->notice = savesLoadMessage(r);
		break;
	default:
		newProfile(s, pack);
		s->notice = savesLoadMessage(r);
		break;
	}
	if (r == SAVES_OK && s->catalogId && !s->settings.catalogId)
		s->notice = "Legacy save has no catalog binding";
	admitCarCatalog(s, pack);
	admitRouteCatalog(s, pack);
	if (r != SAVES_OK && r != SAVES_RECOVERED_TMP && r != SAVES_RECOVERED_BAK && s->chaptersReady) {
		/* New profile: open what 0 Kudos opens (threshold-0 races, chapter 0). The original
		 * new-game initialiser 0x8c018ce8 flags the FREE_ groups, then calls the unlock pass 0x8c0194ac
		 * (decompiled 5 Dec 2026, ghidra-sh4 MSR); the rest of it is not ported (lane 4.5 README). */
		SavesUnlockContext u = unlockContext(s);
		/* 0x8c018ce8 flags the FREE_ car groups just before its 0x8c0194ac call (idempotent: a bound catalog already did it). */
		savesOpenFreeGroups(&s->profile, &u);
		savesApplyUnlocks(&s->profile, &u, 0.0f);
	} else if (s->groupCount > 0 && (r == SAVES_OK || r == SAVES_RECOVERED_TMP || r == SAVES_RECOVERED_BAK)) {
		/* 0x8c019284 / 0x8c05993a (E21): clear 0x80-only AUTO cheat flags on profile load. */
		int rn = s->chaptersReady && s->chapters.raceCount < SAVES_RACES ? s->chapters.raceCount : SAVES_RACES;
		for (int i = 0; i < rn; i++) {
			uint8_t *fl = s->profile.data + SAVES_OFF_RACES + 16u * (size_t)i;
			if ((*fl & 0x80u) && !(*fl & 2u)) *fl = 0;
		}
		int gn = s->groupCount < SAVES_GROUPS ? s->groupCount : SAVES_GROUPS;
		for (int g = 0; g < gn; g++) {
			size_t o = SAVES_OFF_GROUP_FLAGS + 4u * (size_t)g;
			if (savesGetU32(&s->profile, o) & 0x80u) savesSetU32(&s->profile, o, 0);
		}
		/* A save written before FREE_ groups were flagged: add what the original's new game would have set. */
		SavesUnlockContext u = unlockContext(s);
		if (savesOpenFreeGroups(&s->profile, &u)) s->dirty = true;
	}
	resetAttribution(s);
	fsessSyncHomeZone(s);
	return r;
}

static uint8_t menuVolume(uint8_t level)
{
	return level <= 10 ? level : 10;
}

static uint8_t menuMusicVolume(uint8_t level)
{
	return level <= 10 ? level : 7;
}

MenusSettings fsessMenuSettings(const FsessStore *s)
{
	int homeGmt = s->defaultHomeGmt;
	if (!evbHomeGmtOverride(&homeGmt)) msrSettingsHomeGmt(&s->profile, &homeGmt);
	MsrSettings msr;
	msrSettingsRead(&s->profile, &msr);
	const int defCam = msrSettingsPresent(&s->profile) ? msr.defaultCamera : (s->settings.defaultCamera == 1 ? 4 : 2);
	return (MenusSettings){.metric = s->settings.units == 1, .manual = s->settings.transmission == 1,
	    .sound = ctlSoundFromByte(s->settings.reserved[CTL_SETTINGS_SOUND_BYTE]) != 0, .absDisabled = s->settings.abs == 0,
	    .mapHidden = s->settings.inGameMap == 0, .highCamera = defCam == 4,
	    .mirror = msr.mirror != 0, .mirrorLowDetail = msr.mirrorLowDetail != 0,
	    .flythroughOff = msr.flythroughOff != 0, .tyreSmokeOff = msr.tyreSmoke == 0,
	    .menuMusicOff = msr.frontendMusic == 0, .soundMono = msr.soundStereo == 0, .scaleMap = msr.scaleMap != 0,
	    .musicVolume = menuMusicVolume(s->settings.musicVolume), .sfxVolume = menuVolume(s->settings.sfxVolume),
	    .engineVolume = menuVolume(s->settings.engineVolume),
	    .controlLayout = ctlLayoutFromByte(s->settings.reserved[CTL_SETTINGS_LAYOUT_BYTE]),
	    .defaultCameraCode = menusSettingsCameraCode(defCam),
	    .homeTimeZone = (int8_t)homeGmt};
}

void fsessApplyMenuSettings(FsessStore *s, MenusSettings settings)
{
	MenusSettings old = fsessMenuSettings(s);
	MsrSettings msr;
	msrSettingsRead(&s->profile, &msr);
	bool msrChanged = false;
	if (settings.homeTimeZone != old.homeTimeZone) {
		msrSettingsSetHomeGmt(&s->profile, settings.homeTimeZone);
		evbSetHomeGmt(settings.homeTimeZone);
			s->dirty = true;
	}
	if (settings.metric != old.metric) s->settings.units = settings.metric;
	if (settings.manual != old.manual) s->settings.transmission = settings.manual;
	if (settings.absDisabled != old.absDisabled) s->settings.abs = settings.absDisabled ? 0 : 1;
	if (settings.mapHidden != old.mapHidden) s->settings.inGameMap = settings.mapHidden ? 0 : 1;
	const int newCam = menusSettingsDefaultCamera(&settings);
	const int oldCam = menusSettingsDefaultCamera(&old);
	if (newCam != oldCam) {
		s->settings.defaultCamera = newCam == 4 ? 1 : 0;
		msr.defaultCamera = newCam;
		msrChanged = true;
	}
	if (settings.mirror != old.mirror) { msr.mirror = settings.mirror ? 1 : 0; msrChanged = true; }
	if (settings.mirrorLowDetail != old.mirrorLowDetail) { msr.mirrorLowDetail = settings.mirrorLowDetail ? 1 : 0; msrChanged = true; }
	if (settings.flythroughOff != old.flythroughOff) { msr.flythroughOff = settings.flythroughOff ? 1 : 0; msrChanged = true; }
	if (settings.tyreSmokeOff != old.tyreSmokeOff) { msr.tyreSmoke = settings.tyreSmokeOff ? 0 : 1; msrChanged = true; }
	if (settings.menuMusicOff != old.menuMusicOff) { msr.frontendMusic = settings.menuMusicOff ? 0 : 1; msrChanged = true; }
	if (settings.soundMono != old.soundMono) { msr.soundStereo = settings.soundMono ? 0 : 1; msrChanged = true; }
	if (settings.scaleMap != old.scaleMap) { msr.scaleMap = settings.scaleMap ? 1 : 0; msrChanged = true; }
	if (settings.controlLayout != old.controlLayout) {
		s->settings.reserved[CTL_SETTINGS_LAYOUT_BYTE] = ctlLayoutToByte(settings.controlLayout);
		s->dirty = true;
	}
	if (settings.sound != old.sound) {
		uint8_t *sound = &s->settings.reserved[CTL_SETTINGS_SOUND_BYTE];
		*sound = ctlSoundToByte(*sound, settings.sound);
	}
	if (msrChanged || settings.metric != old.metric || settings.manual != old.manual || settings.sound != old.sound ||
	    settings.absDisabled != old.absDisabled || settings.mapHidden != old.mapHidden) s->dirty = true;
	if (settings.musicVolume != old.musicVolume || settings.sfxVolume != old.sfxVolume ||
	    settings.engineVolume != old.engineVolume) {
		s->settings.musicVolume = menuMusicVolume(settings.musicVolume);
		s->settings.sfxVolume = menuVolume(settings.sfxVolume);
		s->settings.engineVolume = menuVolume(settings.engineVolume);
		s->dirty = true;
	}
	/* F4: keep the original's own settings words in step with the port's. */
	if (s->dirty) {
		if (msrChanged) msrSettingsWrite(&s->profile, &msr);
		msrSettingsFromPort(&s->profile, &s->settings, s->settings.reserved[CTL_SETTINGS_LAYOUT_BYTE]);
	}
}

/* Reserved settings bytes 1 through 8 hold the selected variant key in little endian. */
enum { VEHICLE_CHOICE_KEY_OFFSET = 1, VEHICLE_CHOICE_KEY_BYTES = 8 };

static uint64_t vehicleChoiceKey(const MenusVehicle *vehicle)
{
	if (!vehicle) return 0;
	const char *identity[] = {vehicle->slug, vehicle->carId, vehicle->paintSlot, vehicle->renderModel};
	uint64_t hash = UINT64_C(14695981039346656037);
	for (size_t i = 0; i < sizeof identity / sizeof identity[0]; i++) {
		const unsigned char *p = (const unsigned char *)identity[i];
		do {
			hash = (hash ^ *p) * UINT64_C(1099511628211);
		} while (*p++);
	}
	return hash ? hash : 1;
}

/* The Full race pack replaces the shared menu mesh (*_FEC) with the matching race
 * mesh (*_RAC). Keep the original identity on disk so both builds can read the
 * selection. Never substitute a different car, roof, paint, model stem or slug. */
static uint64_t compatibleVehicleKey(const MenusVehicle *v)
{
	if (!v || !v->sharedCircuit || !v->renderModel) return 0;
	const size_t n = strlen(v->renderModel);
	char model[64];
	if (n <= 8 || n >= sizeof model || (strcmp(v->renderModel + n - 8, ".HRD_RAC") &&
	    strcmp(v->renderModel + n - 8, ".SFT_RAC") && strcmp(v->renderModel + n - 8, ".NRM_RAC"))) return 0;
	memcpy(model, v->renderModel, n - 3);
	memcpy(model + n - 3, "FEC", 4);
	MenusVehicle original = *v;
	original.renderModel = model;
	return vehicleChoiceKey(&original);
}

static uint64_t savedVehicleChoice(const SavesSettings *s)
{
	uint64_t key = 0;
	for (unsigned i = 0; i < VEHICLE_CHOICE_KEY_BYTES; i++)
		key |= (uint64_t)s->reserved[VEHICLE_CHOICE_KEY_OFFSET + i] << (8 * i);
	return key;
}

/* E29: the original has one car, the current garage slot's: 0x8c0c281a stores record byte +1 = slot | 0x80 and the scorer
 * 0x8c05b7aa reads Scale from garage word +4. The port keeps the car it loads and scores (vehicleChoice) in the settings
 * file and the slot in the profile; when the two name different cars, take the vehicle row of the garage car. A garage
 * car with no installed vehicle row leaves the choice alone. */
static void followGarageCar(MenusFlow *f)
{
	MenusProfile *m = &f->profile;
	if (!f->pack || m->ownedCount <= 0 || m->garageSlot < 0 || m->garageSlot >= m->garageUsable) return;
	const int car = m->garageCar[m->garageSlot];
	if (car < 0 || car >= f->pack->carCount) return;
	const char *ident = f->pack->cars[car].ident;
	const int row = f->vehicleChoice;
	const char *current = row > 0 && row <= f->pack->vehicleCount ? f->pack->vehicles[row - 1].carId
	                    : row == 0 ? menusVar(f->pack, "PackedCarId", NULL) : NULL;
	if (current && !strcmp(current, ident)) return;
	for (int i = 0; i < f->pack->vehicleCount; i++) {
		if (!strcmp(f->pack->vehicles[i].carId, ident)) {
			f->vehicleChoice = i + 1;
			f->vehicleSelectionMissing = false;
			return;
		}
	}
}

void fsessSyncFlow(const FsessStore *s, MenusFlow *f)
{
	f->settings = fsessMenuSettings(s);
	f->profileHeld = s->held;
	/* Preserve an explicitly chosen session car when Settings cannot save, and the
	 * fixed car of a CAR CHALLENGE. */
	const bool preserveSessionCar = f->carChallengeActive || (f->vehicleChoiceConfirmed &&
		(s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH));
	if (!preserveSessionCar) {
		const uint64_t savedChoice = savedVehicleChoice(&s->settings);
		f->vehicleChoice = 0;
		f->vehicleSelectionMissing = savedChoice != 0;
		for (int i = 0; f->vehicleSelectionMissing && f->pack && i < f->pack->vehicleCount; i++) {
			const MenusVehicle *v = &f->pack->vehicles[i];
			if (vehicleChoiceKey(v) == savedChoice || compatibleVehicleKey(v) == savedChoice) {
				f->vehicleChoice = i + 1;
				f->vehicleSelectionMissing = false;
			}
		}
	}
	/* A successful full-profile write also commits previously applied settings. */
	if (s->saveAttempted && s->saveResult == SAVES_OK) f->settingsSaveFailed = false;
	MenusProfile *m = &f->profile;
	m->kudos = savesKudos(&s->profile);
	m->highestChapter = savesHighestChapter(&s->profile);
	m->currentChapter = savesGetI32(&s->profile, SAVES_OFF_CURRENT_CHAPTER);
	m->jokers = savesJokers(&s->profile);
	m->jokersPlayed = savesGetI32(&s->profile, SAVES_OFF_JOKERS_PLAYED);
	m->carsEarned = savesGetI32(&s->profile, SAVES_OFF_CARS_EARNED);
	{
		int32_t usable = savesGetI32(&s->profile, SAVES_OFF_GARAGE_SLOTS);
		if (usable <= 0) usable = 3;
		if (usable > SAVES_GARAGE_SLOTS) usable = SAVES_GARAGE_SLOTS;
		m->garageUsable = usable;
		m->ownedCount = 0;
		for (int i = 0; i < SAVES_GARAGE_SLOTS; i++) {
			SavesGarageSlot gs;
			if (i < usable && savesGarageGet(&s->profile, i, &gs) && gs.used) {
				m->garageCar[i] = gs.carIdent;
				m->garageDiscardLoss[i] = fsessDiscardCarLoss(s, f->pack, i);
				m->ownedCount++;
			} else {
				m->garageCar[i] = -1;
				m->garageDiscardLoss[i] = 0.0f;
			}
		}
	}
	if (!preserveSessionCar) {
		m->garageSlot = savesGetI32(&s->profile, SAVES_OFF_CURRENT_SLOT);
		/* 0x8c058920: an empty current slot resets to -1 once ownership is active. */
		if ((m->ownedCount > 0 || m->carsEarned > 0) && m->garageSlot >= 0 &&
		    (m->garageSlot >= m->garageUsable || m->garageCar[m->garageSlot] < 0))
			m->garageSlot = -1;
	}
	if (!preserveSessionCar) followGarageCar(f);
	f->quickLaps = menusQuickLapCount(savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_LAPS));
	const int32_t quickTime = savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_TIME);
	const int32_t quickWeather = savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_WEATHER);
	f->quickTimeOfDay = quickTime >= 0 && quickTime <= MR_TOD_MAX ? quickTime : 0;
	f->quickWeather = quickWeather >= MR_WEATHER_RANDOM && quickWeather <= MR_WEATHER_MAX ? quickWeather : 0;
	for (int i = 0; i < 5; i++) {
		int32_t c = savesGetI32(&s->profile, SAVES_OFF_QUICK_OPP_CAR + 4u * (size_t)i);
		int32_t col = savesGetI32(&s->profile, SAVES_OFF_QUICK_OPP_COLOUR + 4u * (size_t)i);
		f->quickOppCar[i] = (c >= 0 && c < CAR_LIST_MAX) ? c : -1;
		f->quickOppColour[i] = col >= 0 ? col : 0;
	}
	m->bonusLive = bonusReady(s);
	for (int i = 0; i < MENUS_MAX_BONUSES; ++i) {
		uint32_t st = savesBonusState(&s->profile, i);
		m->bonusState[i] = (uint8_t)(st & 0xffu);
		m->bonusEarned[i] = (st & 8u) != 0;
	}
	m->overallKudosRecord = savesGetF32(&s->profile, SAVES_OFF_KUDOS_RECORD);
	memcpy(m->overallKudosDriver, s->profile.data + SAVES_OFF_KUDOS_RECORD + 4u, SAVES_NAME_BYTES);
	m->overallKudosDriver[SAVES_NAME_BYTES] = '\0';
	for (int c = 0; c < MENUS_MAX_CHAPTERS; ++c) {
		size_t off = SAVES_OFF_CHAPTER_RECORDS + 16u * (size_t)c;
		m->chapterRecordKudos[c] = savesGetF32(&s->profile, off);
		memcpy(m->chapterRecordDriver[c], s->profile.data + off + 4u, SAVES_NAME_BYTES);
		m->chapterRecordDriver[c][SAVES_NAME_BYTES] = '\0';
	}
	for (int i = 0; i < MENUS_MAX_CHEATS; ++i)
		m->cheatUnlocked[i] = bonusReady(s) && s->profile.data[SAVES_OFF_CHEATS_ON + i] != 0;
	if (m->currentChapter < 0 || m->currentChapter >= MENUS_MAX_CHAPTERS) m->currentChapter = 0;
	bool hideCarRecords = !s->groupCount && (savesCarCatalogId(&s->settings) || (f->pack && f->pack->carGroupCount));
	for (int i = 0; i < MENUS_MAX_EVENTS; i++) {
		bool hide = hideCarRecords && s->chaptersReady && i < s->chapters.raceCount &&
		    s->chapters.raceMode[i] == EVENT_CAR_CHALLENGE;
		SavesRaceRecord r;
		savesRaceGet(&s->profile, i, &r);
		m->raceFlags[i] = hide ? 0 : r.flags;
		bool timed = s->chaptersReady && i < s->chapters.raceCount && s->chapters.raceMode[i] == EVENT_TIMED_RUN;
		m->savedTimedRunTarget100[i] = timed && (r.flags & FLAG_ATTEMPTED) ? r.target100 : 0;
		/* 0x8c06581c: a ONE ON ONE handicap is proposed again only from a won record. */
		bool asked = s->chaptersReady && i < s->chapters.raceCount &&
		    (s->chapters.raceMode[i] == EVENT_STREET_RACE || s->chapters.raceMode[i] == EVENT_CHALLENGE);
		m->savedRequest[i] = asked && (r.flags & FLAG_TARGET) ? r.target100 : 0;
		bool versus = s->chaptersReady && i < s->chapters.raceCount && s->chapters.raceMode[i] == EVENT_ONE_ON_ONE;
		m->savedHandicap[i] = versus && (r.flags & FLAG_TARGET) && r.target100 >= -60 && r.target100 <= 60
		    ? r.target100 : 0;
		uint32_t best = s->settings.progress[i].bestLapMs;
		m->bestMs[i] = !hide && best && best < MENUS_NO_TIME ? (int32_t)best : MENUS_NO_TIME;
		/* The retail result field depends on the mode. Even a Hotlap can store an average. */
		bool hotlap = s->chaptersReady && i < s->chapters.raceCount && s->chapters.raceMode[i] == EVENT_HOTLAP;
		m->savedHotlapTarget100[i] = hotlap && (r.flags & FLAG_ATTEMPTED) ? r.target100 : 0;
		m->savedHotlapMs[i] = hotlap && (r.flags & FLAG_COMPLETED) &&
		    r.value4 > 0 && r.value4 < MENUS_NO_TIME ? r.value4 : 0;
		m->raceKudos[i] = !hide && s->raceScoreKnown[i] ? s->raceScore[i] : 0.0f;
		m->recordScoreKnown[i] = !hide && s->settings.progress[i].scoreKnown;
		if (!hide) {
			const size_t top = SAVES_OFF_BEST_RECORDS + 16u * (size_t)i;
			m->recordBestFlags[i] = s->profile.data[top];
			m->recordBestMs[i] = savesGetI32(&s->profile, top + 4u);
			savesDriverNameGet(&s->profile, i, m->recordDriver[i]);
		} else {
			m->recordBestFlags[i] = 0;
			m->recordBestMs[i] = 0;
			m->recordDriver[i][0] = '\0';
		}
	}
	for (int g = 0; g < CAR_GROUP_MAX; ++g)
		m->carGroupOpen[g] = g < s->groupCount && (savesGroupFlags(&s->profile, g) & 1u) != 0;
	m->carChallengeSlot = fsessCarChallengeSlot(s);
	memset(m->routeAvailable, 0, sizeof m->routeAvailable);
	for (int i = 0; i < s->routeCount; ++i)
		m->routeAvailable[i] = (savesRaceFlags(&s->profile, s->chapters.raceCount + i) & FLAG_AVAILABLE) != 0;
	memset(f->trials.speed, 0, sizeof f->trials.speed);
	if (f->pack && f->pack->trialAreaCount && s->catalogId && s->settings.catalogId == s->catalogId &&
	    s->timeAttackCatalogId && s->settings.timeAttackCatalogId == s->timeAttackCatalogId &&
	    (!s->saveAttempted || s->saveResult == SAVES_OK)) {
		for (int i = 0; i < MENUS_SPEED_EVENTS; i++) {
			int race = f->pack->speedEvent[i].race;
			MenusSpeedRecord *row = &f->trials.speed[i];
			row->best = savesTimeAttackBest(&s->profile, race);
			char name[SAVES_NAME_BYTES + 1];
			savesTimeAttackDetails(&s->profile, race, f->pack->speedEvent[i].split, name, row->splits);
			size_t top = SAVES_OFF_BEST_RECORDS + (size_t)race * 16;
			int32_t time = savesGetI32(&s->profile, top + 4);
			if ((s->profile.data[top] & 8u) && time > 0 && time < SAVES_NO_TIME_MS) {
				row->record = time;
				savesDriverNameGet(&s->profile, race, row->driver);
			}
		}
	}
	f->timeAttackSaveMismatch = s->settings.timeAttackCatalogId &&
	                            s->settings.timeAttackCatalogId != s->timeAttackCatalogId;
	for (int i = 0; f->pack && i < f->pack->circuitCount; i++) {
		const MenusCircuit *c = &f->pack->circuits[i];
		if (!c->timeAttackRecordEligible || !s->settings.timeAttackCatalogId || f->timeAttackSaveMismatch) {
			f->timeAttackSavedMs[i] = 0;
			f->timeAttackSavedDriver[i][0] = 0;
			f->timeAttackRecordMs[i] = 0;
			continue;
		}
		if (s->saveAttempted && s->saveResult != SAVES_OK) continue;
		/* "Record" and "Driven by" come from P+0x5f74 (0x8c0723ac), "Your Best" from P+0x694. */
		const size_t top = SAVES_OFF_BEST_RECORDS + 16u * (size_t)c->timeAttackRace;
		const int32_t record = savesGetI32(&s->profile, top + 4);
		f->timeAttackRecordMs[i] = (s->profile.data[top] & 8u) && record > 0 && record < SAVES_NO_TIME_MS
		    ? record : 0;
		savesDriverNameGet(&s->profile, c->timeAttackRace, f->timeAttackRecordDriver[i]);
		int32_t best = savesTimeAttackBest(&s->profile, c->timeAttackRace);
		f->timeAttackSavedMs[i] = best;
		savesTimeAttackDetails(&s->profile, c->timeAttackRace, c->timeAttackSplit,
		                       f->timeAttackSavedDriver[i], f->timeAttackSavedSplits[i]);
		if (best > 0 && (!f->timeAttackBestMs[i] || best < f->timeAttackBestMs[i]))
			f->timeAttackBestMs[i] = best;
	}
	f->saveNotice = s->saveAttempted ? fsessSaveNoticeFor(s) : s->notice;
	f->message = f->saveNotice;
	if (!f->saveNotice && s->asideNotice[0]) f->saveNotice = s->asideNotice;
	f->saveCatalogMismatch = s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH;
	f->saveEnabled = s->paths.dir[0] && !s->saveBlocked &&
	                 (s->guard == SAVES_GUARD_CLEAR || s->loadResult != SAVES_NO_MEDIA);
}

void fsessPullFlow(FsessStore *s, const MenusFlow *f)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH) return;
	int32_t ch = f->profile.currentChapter, slot = f->profile.garageSlot;
	if (savesGetI32(&s->profile, SAVES_OFF_CURRENT_CHAPTER) != ch ||
	    savesGetI32(&s->profile, SAVES_OFF_CURRENT_SLOT) != slot) s->dirty = true;
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_CHAPTER, ch);
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_SLOT, slot);
	/* The challenge car is not the player's until it is earned. */
	if (!f->vehicleSelectionMissing && !f->carChallengeActive) {
		const MenusVehicle *v = menusSelectedVehicle(f);
		const uint64_t original = compatibleVehicleKey(v);
		const uint64_t key = original ? original : vehicleChoiceKey(v);
		if (key != savedVehicleChoice(&s->settings)) {
			for (unsigned i = 0; i < VEHICLE_CHOICE_KEY_BYTES; i++)
				s->settings.reserved[VEHICLE_CHOICE_KEY_OFFSET + i] = (uint8_t)(key >> (8 * i));
			s->dirty = true;
		}
	}
	int laps=menusQuickLapCount(f->quickLaps);
	if (menusQuickLapCount(savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_LAPS)) != laps) {
		savesSetI32(&s->profile, SAVES_OFF_QUICK_RACE_LAPS, laps);
		s->dirty=true;
	}
	if (savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_TIME) != f->quickTimeOfDay ||
	    savesGetI32(&s->profile, SAVES_OFF_QUICK_RACE_WEATHER) != f->quickWeather) {
		savesSetI32(&s->profile, SAVES_OFF_QUICK_RACE_TIME, f->quickTimeOfDay);
		savesSetI32(&s->profile, SAVES_OFF_QUICK_RACE_WEATHER, f->quickWeather);
		s->dirty = true;
	}
	for (int i = 0; i < 5; i++) {
		if (savesGetI32(&s->profile, SAVES_OFF_QUICK_OPP_CAR + 4u * (size_t)i) != f->quickOppCar[i] ||
		    savesGetI32(&s->profile, SAVES_OFF_QUICK_OPP_COLOUR + 4u * (size_t)i) != f->quickOppColour[i]) {
			savesSetI32(&s->profile, SAVES_OFF_QUICK_OPP_CAR + 4u * (size_t)i, f->quickOppCar[i]);
			savesSetI32(&s->profile, SAVES_OFF_QUICK_OPP_COLOUR + 4u * (size_t)i, f->quickOppColour[i]);
			s->dirty = true;
		}
	}
}

static bool attribute(FsessStore *s, int race, const SavesRaceRecord *r, FsessScoreFn score, void *user)
{
	if (s->raceScoreKnown[race]) return true;
	float before = 0.0f;
	if (r->flags & FLAG_ATTEMPTED) {
		if (score) {
			if (!score(user, race, r, &before) || !isfinite(before)) return false;
		} else if (!s->chaptersReady || race >= s->chapters.raceCount) {
			return false;
		} else if (countedMode(s->chapters.raceMode[race])) {
			/* Legacy carry can identify one remaining contributor, regardless of its old record flags. */
			for (int i = 0; i < SAVES_RACES; ++i) {
				if (i != race && !s->raceScoreKnown[i] &&
				    (savesRaceFlags(&s->profile, i) & FLAG_ATTEMPTED)) return false;
			}
			if (!isfinite(s->carry)) return false;
			before = s->carry;
		}
		if (s->chaptersReady && race < s->chapters.raceCount && countedMode(s->chapters.raceMode[race])) {
			s->carry -= before;
		}
	}
	s->raceScore[race] = before;
	s->raceScoreKnown[race] = true;
	return true;
}

void fsessBeginAttempt(FsessStore *s, int race, FsessScoreFn score, void *user)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH) return;
	SavesRaceRecord r;
	if (race < 0 || !savesRaceGet(&s->profile, race, &r)) return;
	attribute(s, race, &r, score, user);
	r.flags = (uint8_t)((r.flags & ~(FLAG_COMPLETED | FLAG_TARGET | FLAG_JOKER)) | 3u);   /* 0x8c01b68e */
	savesRaceSet(&s->profile, race, &r);
	s->dirty = true;
}

bool fsessRecord(const FsessStore *s, int race, SavesRaceRecord *out)
{
	return s->loadResult != SAVES_CATALOG_MISMATCH && race >= 0 && savesRaceGet(&s->profile, race, out);
}

static float scoreCb(void *user, int race, const uint8_t record[16])
{
	(void)record;
	const FsessStore *s = user;
	float v = s->raceScoreKnown[race] ? s->raceScore[race] : 0.0f;
	return race == s->firstCounted ? v + s->carry : v;
}

static SavesWriteContext writeContext(FsessStore *s, int raceCount)
{
	SavesWriteContext w;
	memset(&w, 0, sizeof w);
	w.raceCount = raceCount;
	w.raceMode = s->chapters.raceMode;
	w.score = scoreCb;
	w.user = s;
	w.summaryRaceFirst = raceCount;
	w.summaryRaceCount = s->routeCount;
	w.stamp = NULL;                /* RTC stamp: keep the stored bytes (open item) */
	return w;
}

void fsessNewGame(FsessStore *s, const MenusPack *pack)
{
	const uint8_t language = s->settings.language;
	s->startingNew = true;
	fsessStoreLoad(s, pack);
	s->startingNew = false;
	s->settings.language = language;
	s->held = true;
}

/* 0x8c06f046, single player: dirty, idle, bound. See V9-profile-screens-check
 * sections 6-7. The SD binding also has catalog and unread-file guards. */
SavesResult fsessSaveIfDirty(FsessStore *s)
{
	return s->dirty ? fsessSaveNow(s) : SAVES_OK;
}

SavesResult fsessSaveNow(FsessStore *s)
{
	/* Leave the outer transaction's result, backup and notices alone. */
	if (s->writing) return SAVES_IO;
	if (s->held) {
		s->dirty = true;
		s->saveAttempted = true;
		return s->saveResult = SAVES_NOT_FOUND;
	}
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH)
		return SAVES_CATALOG_MISMATCH;
	s->writing = true;
	/* 0x8c06f142 copies the console clock (hour, minute, second, day, month, year) into +0x5b4. */
	const time_t now = time(NULL);
	struct tm date;
	if (now != (time_t)-1 && gmtime_r(&now, &date)) {
		const int value[6] = {date.tm_hour, date.tm_min, date.tm_sec, date.tm_mday, date.tm_mon + 1, date.tm_year + 1900};
		for (int i = 0; i < 6; i++) savesSetI32(&s->profile, SAVES_OFF_STAMP + 4 * (size_t)i, value[i]);
	}
	if (s->chaptersReady) {
		SavesWriteContext w = writeContext(s, s->chapters.raceCount);
		savesPrepareWrite(&s->profile, &w);
	} else {
		/* No race table: keep +0xa4 as stored (no recomputation possible). */
		float k = savesKudos(&s->profile);
		savesPrepareWrite(&s->profile, NULL);
		savesSetF32(&s->profile, SAVES_OFF_KUDOS, k);
		savesSetF32(&s->profile, SAVES_OFF_SUMMARY_KUDOS, k);
	}
	if (s->catalogId) s->settings.catalogId = s->catalogId;
	if (s->settings.progressPresent || s->settings.catalogId) {
		float carry = s->carry;
		for (int i = 0; s->chaptersReady && i < s->chapters.raceCount; ++i) {
			if (countedMode(s->chapters.raceMode[i]) && s->raceScoreKnown[i] && !s->settings.progress[i].scoreKnown)
				carry += s->raceScore[i];
		}
		s->settings.carriedKudos = carry;
	}
	savesStepDone(&s->fs, "prepare");
	const SavesFs *saveFs = &s->fs;
#ifdef __3DS__
	SavesSdmcScope scope;
	SavesFs scoped = savesFsWithSdmcScope(saveFs, &scope);
	saveFs = &scoped;
#endif
	SavesResult r = savesSaveGuarded(saveFs, &s->paths, &s->guard, &s->profile, &s->settings, &s->saveBlocked);
#ifdef __3DS__
	savesFsCloseSdmcScope(&scope);
#endif
	savesStepDone(&s->fs, "close-archive");
	s->writing = false;
	s->saveAttempted = true;
	s->saveResult = r;
	if (r == SAVES_CATALOG_MISMATCH) s->saveBlocked = true;
	if (r == SAVES_OK) {
		s->dirty = false;
		s->notice = NULL;
	}
	return r;
}

const char *fsessSaveNotice(SavesResult r)
{
	return savesSaveMessage(r, false);
}

const char *fsessSaveNoticeFor(const FsessStore *s)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH) return savesLoadMessage(s->loadResult);
	if (s->held) return "Not saved: playing without a save file";   /* 38 characters */
	return savesSaveMessage(s->saveResult, s->saveBlocked);
}

static int availableCount(const FsessStore *s)
{
	int c = 0;
	for (int i = 0; s->chaptersReady && i < s->chapters.raceCount; ++i)
		if (s->chapters.raceChapter[i] >= 0 && (savesRaceFlags(&s->profile, i) & FLAG_AVAILABLE)) ++c;
	return c;
}

static int availableCarGroups(const FsessStore *s)
{
	int count = 0;
	for (int i = 0; i < s->groupCount; ++i)
		if (savesGroupFlags(&s->profile, i) & 1u) ++count;
	return count;
}

static bool rememberBest(SavesSettings *settings, int race, int32_t time)
{
	if (time <= 0 || time >= SAVES_NO_TIME_MS) return false;
	SavesRaceProgress *progress = &settings->progress[race];
	if (!progress->bestLapMs || (uint32_t)time < progress->bestLapMs) {
		progress->bestLapMs = (uint32_t)time;
		settings->progressPresent = true;
		return true;
	}
	return false;
}

static float verifiedUnlockTotal(const FsessStore *s)
{
	if (!isfinite(s->carry)) return NAN;
	/* Keep imported credit in the displayed total. Only verified credit opens new events. */
	volatile float total = fminf(0.0f, s->carry);
	for (int race = 0; race < s->chapters.raceCount; ++race) {
		const SavesRaceProgress *progress = &s->settings.progress[race];
		if (countedMode(s->chapters.raceMode[race]) && progress->scoreKnown) total = total + progress->score;
	}
	return total - savesKudosDiscarded(&s->profile);
}

static uint8_t resultDriver(const SavesProfile *profile)
{
	/* 0x8c0c281a: hired car index or a garage slot with bit 7 set. */
	int32_t hired = savesGetI32(profile, SAVES_OFF_HIRED_CAR);
	if (hired >= 0 && hired < 128) return (uint8_t)hired;
	int32_t slot = savesGetI32(profile, SAVES_OFF_CURRENT_SLOT);
	return (uint8_t)(0x80 | (slot >= 0 && slot < SAVES_GARAGE_SLOTS ? slot : 0));
}

void fsessRaceStart(FsessStore *s, const MenusFlow *f)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH) return;
	const MenusLaunch *l = &f->launch;
	if (l->freeDrive || l->trialKind) return;
	if (l->source != MENUS_SRC_CHAPTER) {
		savesSetI32(&s->profile, SAVES_OFF_CURRENT_MODE, l->source == MENUS_SRC_QUICK ? 0xb : 5);
		return;
	}
	const int chapter = l->chapter;
	if (!s->chaptersReady || chapter < 0 || chapter >= s->chapters.chapterCount || l->raceIndex < 0) return;
	const int slot = l->raceIndex - s->chapters.chapters[chapter].firstRace;
	if (slot < 0 || slot >= s->chapters.chapters[chapter].raceCount) return;
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_RACE, l->raceIndex);
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_CIRCUIT, (int32_t)l->circuitIndex);
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_CHAPTER, chapter);
	savesSetI32(&s->profile, SAVES_OFF_CHAPTER_CURSOR + 8u * (size_t)chapter, slot);
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_MODE, 8);   /* 0x8c06840a: a career race */
	if (bonusReady(s)) savesBonusRaceStart(&s->profile, &s->extras);
}

void fsessRaceStartEx(FsessStore *s, MenusFlow *f, bool isRestart)
{
	fsessRaceStart(s, f);
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH) return;
	MenusLaunch *l = &f->launch;
	if (l->freeDrive || l->source != MENUS_SRC_CHAPTER || l->raceIndex < 0 || l->chapter < 0) {
		l->jokerArmed = l->jokerActive = false;
		return;
	}
	if (l->circuitIndex == 0) {
		if (!isRestart) {
			const bool want = l->jokerArmed;
			const bool active = savesJokerConsume(&s->profile, l->raceIndex, 0, want, false);
			l->jokerActive = active;
			l->jokerArmed = false;
			if (active && want) s->dirty = true;
			f->profile.jokers = savesJokers(&s->profile);
			f->profile.jokersPlayed = savesGetI32(&s->profile, SAVES_OFF_JOKERS_PLAYED);
		} else {
			savesJokerConsume(&s->profile, l->raceIndex, 0, l->jokerActive, true);
		}
	}
}

SavesResult fsessCommitStage(FsessStore *s, const MenusFlow *f, const int32_t *times)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH)
		return SAVES_CATALOG_MISMATCH;
	fsessCircuitAttempt(s, f, times);
	return fsessSaveIfDirty(s);
}

static float discardScoreCb(void *user, int race, const uint8_t record[16])
{
	(void)record;
	const FsessStore *s = user;
	return race >= 0 && race < SAVES_RACES && s->raceScoreKnown[race] ? s->raceScore[race] : 0.0f;
}

static float carScaleFor(const MenusPack *pack, int32_t carIdent)
{
	if (pack && carIdent >= 0 && carIdent < pack->carCount && pack->cars[carIdent].scale > 0.0f)
		return pack->cars[carIdent].scale;
	return 1.0f;
}

/* E30: the Scale 0x8c0c35dc's scorer reads is the one of the car named by byte 1 of the STAGED copy 0x8c186264, a copy of
 * the race's record made by 0x8c01c272 before the results function stores this attempt's byte (0x8c0c281a). That is the
 * profile record's driver byte as it stands before this attempt's write (an earlier attempt's car; 0 for a record never
 * written). Bit 7 clear: car table row; set: the car now in garage slot (byte & 0x7f). An empty slot is not decoded. */
bool fsessStagedScale(const FsessStore *s, const MenusPack *pack, int race, float *scale)
{
	SavesRaceRecord r;
	SavesGarageSlot g;
	if (!s || !pack || !scale || !savesRaceGet(&s->profile, race, &r)) return false;
	int32_t car = r.driver;
	if (r.driver & 0x80u) {
		if (!savesGarageGet(&s->profile, r.driver & 0x7f, &g) || !g.used) return false;
		car = g.carIdent;
	}
	if (car < 0 || car >= pack->carCount || !(pack->cars[car].scale > 0.0f)) return false;
	*scale = pack->cars[car].scale;
	return true;
}

float fsessDiscardCarLoss(const FsessStore *s, const MenusPack *pack, int slot)
{
	SavesGarageSlot g;
	if (!s || !savesGarageGet(&s->profile, slot, &g) || !g.used) return 0.0f;
	int n = s->chaptersReady ? s->chapters.raceCount : 0;
	return savesGarageDiscardLoss(&s->profile, slot, carScaleFor(pack, g.carIdent), n,
	                              s->chapters.raceMode, discardScoreCb, (void *)s);
}

SavesResult fsessDiscardCar(FsessStore *s, MenusFlow *f, int slot, float *lossOut)
{
	if (lossOut) *lossOut = 0.0f;
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH)
		return SAVES_CATALOG_MISMATCH;
	SavesGarageSlot g;
	if (!savesGarageGet(&s->profile, slot, &g) || !g.used) {
		if (f) f->discardSlot = -1;
		return SAVES_OK;
	}
	int n = s->chaptersReady ? s->chapters.raceCount : 0;
	float loss = 0.0f;
	if (!savesGarageDiscard(&s->profile, slot, carScaleFor(f ? f->pack : NULL, g.carIdent), n,
	                        s->chapters.raceMode, discardScoreCb, s, &loss))
		return SAVES_OK;
	if (lossOut) *lossOut = loss;
	if (s->chaptersReady) {
		SavesWriteContext w = writeContext(s, s->chapters.raceCount);
		savesKudosTotal(&s->profile, &w);
	} else {
		savesSetF32(&s->profile, SAVES_OFF_KUDOS, savesKudos(&s->profile) - loss);
	}
	s->dirty = true;
	SavesResult res = fsessSaveNow(s);
	if (f) {
		f->discardSlot = -1;
		f->discardLoss = 0.0f;
		fsessSyncFlow(s, f);
	}
	return res;
}

/* 0x8c0c7b30 sends kinds 9 and 10 straight to the lap writer via 0x8c0c3314.
 * In particular, the street racing result and circuit-opening pass never runs.
 * Keep the borrowed car in the launch, outside the bytes an autosave can capture. */
static bool trialAttempt(FsessStore *s, const MenusFlow *f, const int32_t *times)
{
	const MenusLaunch *l = &f->launch;
	const MenusPack *p = f->pack;
	const MenusCircuit *c = menusFindCircuit(p, l->circuit);
	const int car = l->trialCar.carIdent;
	if (!times || !c || !c->timeAttackRecordEligible || !p->trialAreaCount || !f->trialVehicle ||
	    l->source != MENUS_SRC_TIMEATTACK || l->mode != EVENT_TIME_ATTACK || l->raceIndex != -1 ||
	    !s->catalogId || (s->settings.catalogId != s->catalogId &&
	    (s->settings.catalogId || s->loadResult != SAVES_NOT_FOUND)) || !s->timeAttackCatalogId ||
	    (s->settings.timeAttackCatalogId ? s->settings.timeAttackCatalogId != s->timeAttackCatalogId :
	                                     s->settings.routeCatalogId != s->routeCatalogId) ||
	    car < 0 || car >= s->carCount || car >= p->carCount ||
	    strcmp(p->cars[car].ident, f->trialVehicle->carId)) return false;
	int race = c->timeAttackRace, split = c->timeAttackSplit;
	if (l->trialKind == MENUS_TRIAL_SPEED) {
		if ((unsigned)l->speedCity >= MENUS_SPEED_EVENTS) return false;
		race = p->speedEvent[l->speedCity].race;
		split = p->speedEvent[l->speedCity].split;
		if (race < 0 || race >= p->eventCount || p->events[race].mode != EVENT_TIME_ATTACK ||
		    strcmp(p->events[race].circuits[0], c->circuit)) return false;
	} else if (l->trialKind != MENUS_TRIAL_FILE) return false;
	if (!savesTimeAttackImprove(&s->profile, race, split, times, (uint8_t)car)) return false;
	s->settings.timeAttackCatalogId = s->timeAttackCatalogId;
	s->dirty = true;
	return true;
}

static bool circuitAttemptInner(FsessStore *s, const MenusFlow *f, const int32_t *times)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH || !f->pack)
		return false;
	const MenusLaunch *l = &f->launch;
	if (l->freeDrive || !l->circuit) return false;
	if (l->trialKind) return trialAttempt(s, f, times);
	if (s->extrasReady && s->routeCount > 0) {
		const char *const *circuits = &l->circuit;
		int count = 1;
		if (l->raceIndex >= 0 && l->raceIndex < f->pack->eventCount) {
			circuits = f->pack->events[l->raceIndex].circuits;
			count = f->pack->events[l->raceIndex].circuitCount;
		}
		uint8_t before[MENUS_MAX_CIRCUITS];
		for (int i = 0; i < s->routeCount; ++i) before[i] = savesRaceFlags(&s->profile, s->chapters.raceCount + i);
		savesOpenTimeAttack(&s->profile, s->packTables.raceMode, s->packTables.raceCircuit,
		                    SAVES_RACES, circuits, count);
		for (int i = 0; i < s->routeCount; ++i)
			if (before[i] != savesRaceFlags(&s->profile, s->chapters.raceCount + i)) s->dirty = true;
	}
	const MenusCircuit *c = menusFindCircuit(f->pack, l->circuit);
	const bool canWriteLap = s->settings.timeAttackCatalogId ?
	    s->settings.timeAttackCatalogId == s->timeAttackCatalogId :
	    s->settings.routeCatalogId == s->routeCatalogId;
	if (!times || !c || !c->timeAttackRecordEligible || !s->timeAttackCatalogId || !canWriteLap ||
	    (savesGetI32(&s->profile, SAVES_OFF_HIRED_CAR) >= 0 && l->source != MENUS_SRC_TIMEATTACK) ||
	    /* Without the pack's extras no circuit was opened above: a locked one takes no time. */
	    (!(s->extrasReady && s->routeCount > 0) && !menusTimeAttackCircuitAvailable(f, c))) return false;
	const uint8_t driver = f->carChallengeActive ? (uint8_t)(0x80 | f->carChallengeSlot) : resultDriver(&s->profile);
	if (!savesTimeAttackImprove(&s->profile, c->timeAttackRace, c->timeAttackSplit, times, driver)) return false;
	s->settings.timeAttackCatalogId = s->timeAttackCatalogId;
	s->dirty = true;
	return true;
}

/* E27: a Time Attack lap in a hired car is recorded (0x8c0c35dc hired branch calls 0x8c0c2d48 when completed) and
 * the results then hand the car back (G+0xbc = -1). Quick Race and Chapter keep refusing a hired car. */
bool fsessCircuitAttempt(FsessStore *s, const MenusFlow *f, const int32_t *times)
{
	const bool ta = f->launch.source == MENUS_SRC_TIMEATTACK;
	const bool hired = savesGetI32(&s->profile, SAVES_OFF_HIRED_CAR) >= 0;
	const bool improved = circuitAttemptInner(s, f, times);
	if (hired && ta && !f->launch.freeDrive) {
		savesSetI32(&s->profile, SAVES_OFF_HIRED_CAR, -1);
		s->dirty = true;
	}
	return improved;
}

void fsessProgressLine(const FsessStore *s, const MenusFlow *f, char *out, size_t size)
{
	const MenusCircuit *c = f->launch.circuit ? menusFindCircuit(f->pack, f->launch.circuit) : NULL;
	const int race = f->launch.raceIndex;
	const int attack = c && c->timeAttackRecordEligible ? c->timeAttackRace : -1;
	const size_t top = SAVES_OFF_BEST_RECORDS + 16u * (size_t)(race >= 0 && race < SAVES_RACES ? race : 0);
	const bool known = race >= 0 && race < SAVES_RACES && s->settings.recordScoreKnown[race];
	snprintf(out, size, "PROGRESS race=%d bonus=%s reward=%s garage_slots=%ld jokers=%ld record_flags=0x%02x"
	         " record_kudos=%.1f ta_race=%d ta_flags=0x%02x ta_best=%ld",
	         race, f->resultBonus ? f->resultBonus : "none", f->resultBonusReward ? f->resultBonusReward : "none",
	         (long)savesGetI32(&s->profile, 0x3E4), (long)savesJokers(&s->profile),
	         known ? (unsigned)s->profile.data[top] : 0u, known ? s->settings.recordScore[race] : 0.0,
	         attack, attack >= 0 ? (unsigned)savesRaceFlags(&s->profile, attack) : 0u,
	         attack >= 0 ? (long)savesTimeAttackBest(&s->profile, attack) : 0L);
}

/* 0x8c0c37d8..0x8c0c3862, after the mode's record writer. */
static void evaluateBonus(FsessStore *s, MenusFlow *f, float raceScore)
{
	const MenusLaunch *l = &f->launch;
	float hour = 0.0f;
	if (!bonusReady(s) || !f->pack || l->raceIndex >= f->pack->eventCount ||
	    !evbLocalHour(f->pack, f->pack->events[l->raceIndex].circuits[0], &hour)) return;
	/* The original reads the driven car from the current garage slot; when the player has not
	 * earned a car yet, lend the car chosen in the Garage to the slot for this test. */
	const int32_t slot = savesGetI32(&s->profile, SAVES_OFF_CURRENT_SLOT);
	const size_t at = SAVES_OFF_GARAGE + 0x40u * (size_t)(slot >= 0 && slot < SAVES_GARAGE_SLOTS ? slot : 0) + 4;
	SavesGarageSlot gs;
	const bool slotOwned = slot >= 0 && slot < SAVES_GARAGE_SLOTS && savesGarageGet(&s->profile, slot, &gs) && gs.used;
	const int32_t held = savesGetI32(&s->profile, at);
	const int32_t earned = savesGetI32(&s->profile, SAVES_OFF_BONUSES_EARNED);
	if (slot >= 0 && slot < SAVES_GARAGE_SLOTS && !slotOwned) savesSetI32(&s->profile, at, evbDrivenCar(f));
	SavesRewardKind kind;
	const int i = savesBonusEvaluate(&s->profile, &s->extras, &s->rewardContext, raceScore, hour, &kind);
	if (slot >= 0 && slot < SAVES_GARAGE_SLOTS && !slotOwned) savesSetI32(&s->profile, at, held);
	if (i < 0) return;
	s->dirty = true;
	if (savesGetI32(&s->profile, SAVES_OFF_BONUSES_EARNED) != earned && i < f->pack->bonusCount) {
		f->resultBonus = f->pack->bonuses[i].name;
		f->resultBonusReward = f->pack->bonuses[i].reward;
	}
}

static float recordTableScore(void *user, int race, const uint8_t record[16])
{
	const FsessStore *s = user;
	if (record == s->profile.data + SAVES_OFF_BEST_RECORDS + 16u * (size_t)race)
		return s->settings.recordScoreKnown[race] ? s->settings.recordScore[race] : 0.0f;
	return s->raceScore[race];
}

static float chapterScore(void *user, int chapter)   /* 0x8c05c31c */
{
	const FsessStore *s = user;
	float total = 0.0f;
	for (int i = 0; i < s->chapters.chapters[chapter].raceCount; ++i) {
		const int race = s->chapters.chapters[chapter].firstRace + i;
		if (race < SAVES_RACES && countedMode(s->chapters.raceMode[race]) && s->raceScoreKnown[race])
			total += s->raceScore[race];
	}
	return total;
}

/* 0x8c06c4e0 then 0x8c06c428 (0x8c0c3864..0x8c0c386c). */
static void keepRecords(FsessStore *s, int race)
{
	if (!s->chaptersReady || race >= s->chapters.raceCount) return;
	/* A record whose score the port does not know (an imported save) is never compared away. */
	const bool held = (s->profile.data[SAVES_OFF_BEST_RECORDS + 16u * (size_t)race] & FLAG_ATTEMPTED) != 0;
	if ((!held || s->settings.recordScoreKnown[race]) &&
	    savesRecordReplace(&s->profile, race, s->chapters.raceMode[race], recordTableScore, s)) {
		s->settings.recordScore[race] = s->raceScore[race];
		s->settings.recordScoreKnown[race] = true;
		s->dirty = true;
	}
	SavesWriteContext w = writeContext(s, s->chapters.raceCount);
	savesChapterRecords(&s->profile, s->chapters.chapterCount, chapterScore, s,
	                    savesKudosTotal(&s->profile, &w));
}

SavesResult fsessCommitResult(FsessStore *s, const FsessResult *r, MenusFlow *f, bool *recordStored)
{
	if (recordStored) *recordStored = false;
	f->resultFinalChapter = false;
	f->resultUnlockedCar = NULL;
	f->resultBonus = f->resultBonusReward = NULL;
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH)
		return SAVES_CATALOG_MISMATCH;
	fsessPullFlow(s, f);
	int raceCount = s->chaptersReady ? s->chapters.raceCount : 0;
	if (r->race < 0 || r->race >= SAVES_RACES) {
		bool improved = false;
		int32_t hired = savesGetI32(&s->profile, SAVES_OFF_HIRED_CAR);
		int32_t ownerSlot = f->profile.garageSlot;
		const bool quickOwner = r->race == -1 && f->state == MENUS_RESULTS &&
		    f->launch.raceIndex == -1 && f->launch.source == MENUS_SRC_QUICK &&
		    f->launch.mode == EVENT_STREET_RACE && !f->launch.freeDrive &&
		    r->abandoned == f->result.abandoned && (f->result.finished || f->result.abandoned) &&
		    hired < 0 && ownerSlot >= 0 && ownerSlot < SAVES_GARAGE_SLOTS;
		if (quickOwner || (!r->abandoned && f->launch.source == MENUS_SRC_TIMEATTACK))
			improved = fsessCircuitAttempt(s, f, r->timeAttackTimes);
		else if (hired >= 0 && f->launch.source == MENUS_SRC_TIMEATTACK)
			fsessCircuitAttempt(s, f, NULL);   /* quit in a hired car: nothing stored, the car goes back (E27) */
		SavesResult res = fsessSaveIfDirty(s);
		if (improved) {
			f->result.save = res == SAVES_OK ? MENUS_RESULT_SAVE_OK : MENUS_RESULT_SAVE_FAILED;
			f->result.bestLapSaved = res == SAVES_OK;
			if (recordStored) *recordStored = res == SAVES_OK;
		}
		fsessSyncFlow(s, f);
		f->message = res == SAVES_OK ? NULL : fsessSaveNoticeFor(s);
		return res;
	}
	const bool career = r->race < raceCount && f->launch.source == MENUS_SRC_CHAPTER &&
	    f->launch.raceIndex == r->race && !f->launch.freeDrive;
	if (career) fsessCircuitAttempt(s, f, r->timeAttackTimes);
	SavesRaceRecord old;
	savesRaceGet(&s->profile, r->race, &old);
	bool finished = r->haveRecord && !r->abandoned;
	if (finished && rememberBest(&s->settings, r->race, r->bestLapMs)) s->dirty = true;
	bool verified = finished && isfinite(r->scoreTotal) &&
	    (r->record.flags & (FLAG_ATTEMPTED | FLAG_COMPLETED)) == (FLAG_ATTEMPTED | FLAG_COMPLETED) &&
	    (r->scoreStatus == FSESS_SCORE_VERIFIED ||
	     (r->scoreStatus == FSESS_SCORE_PASSED && (r->record.flags & FLAG_TARGET)));
	/* Retail writers: the record replaces the old one whatever it says (a quit scores -50). */
	if (r->retail && r->haveRecord)
		verified = isfinite(r->scoreTotal) && (r->record.flags & FLAG_ATTEMPTED) &&
		    r->scoreStatus != FSESS_SCORE_UNVERIFIED;
	/* An unknown prior contribution must not be counted alongside its replacement. */
	if (verified) verified = attribute(s, r->race, &old, NULL, NULL);
	bool passed = verified && r->scoreStatus == FSESS_SCORE_PASSED;
	/* Preserve the inputs of a prior verified contribution during timing-only retries. */
	bool timingOnlyRecord = finished && r->timedRunRecord && r->record.target100 > 0 &&
	                        !s->raceScoreKnown[r->race] && !(old.flags & FLAG_TARGET);
	if (verified || timingOnlyRecord || (finished && !(old.flags & FLAG_ATTEMPTED))) {
		SavesRaceRecord rec = r->record;
		if (verified) {
			s->raceScore[r->race] = r->scoreTotal;
			s->raceScoreKnown[r->race] = true;
			s->settings.progress[r->race].score = r->scoreTotal;
			s->settings.progress[r->race].scoreKnown = true;
			s->settings.progressPresent = true;
		} else {
			/* Keep the old score-bearing fields intact across timing-only retries. */
			rec = old;
			rec.flags = (uint8_t)((rec.flags & ~FLAG_JOKER) | FLAG_AVAILABLE | FLAG_COMPLETED);
			rec.target100 = r->record.target100;
			if (timingOnlyRecord) {
				rec.flags |= FLAG_ATTEMPTED;
				rec.value4 = r->record.value4;
			}
			int32_t measured = r->record.value4;
			/* Timed Run stores clock remaining in the raw field. The lap is kept in progress. */
			bool timed = r->race < raceCount && s->chapters.raceMode[r->race] == EVENT_TIMED_RUN;
			if (!timed && measured > 0 && measured < SAVES_NO_TIME_MS &&
			    (rec.value4 <= 0 || rec.value4 > measured)) rec.value4 = measured;
		}
		if (!passed && !(r->retail && verified)) rec.flags &= (uint8_t)~FLAG_TARGET;
		if (verified || !timingOnlyRecord || rec.flags != old.flags ||
		    rec.target100 != old.target100 || rec.value4 != old.value4) {
			/* A timing-only retry can keep a previous driver's faster lap. */
			bool writeDriver = verified || timingOnlyRecord || !(old.flags & FLAG_COMPLETED) || rec.value4 != old.value4;
			if (writeDriver) rec.driver = resultDriver(&s->profile);
			savesRaceSet(&s->profile, r->race, &rec);
			if (writeDriver) {
				char nick[SAVES_NAME_BYTES + 1];
				if (!r->driverName) savesNameGet(&s->profile, 2, nick);
				savesDriverNameSet(&s->profile, r->race, r->driverName ? r->driverName : nick);
			}
			s->dirty = true;
			if (recordStored) *recordStored = true;
		}
	}
	bool targetMet = !r->abandoned && f->resultTargetMet;
	int availBefore = availableCount(s);
	int32_t chapterBefore = savesHighestChapter(&s->profile);
	if (verified && career) {
		evaluateBonus(s, f, r->scoreTotal);
		keepRecords(s, r->race);
	}
	if (s->chaptersReady && passed) {
		float unlockTotal = savesUnlockPassTotal(verifiedUnlockTotal(s), r->scoreEvent, r->scoreStyle,
		                                         r->scorePenalty);
		if (isfinite(unlockTotal)) {
			int groupsBefore = availableCarGroups(s);
			SavesUnlockContext u = unlockContext(s);
			savesApplyUnlocks(&s->profile, &u, unlockTotal);
			if (availableCarGroups(s) > groupsBefore && f->pack) {
				int car = savesGetI32(&s->profile, SAVES_OFF_AWARD_CAR);
				if (car >= 0 && car < f->pack->carCount) f->resultUnlockedCar = f->pack->cars[car].ident;
			}
		}
	}
	const bool needsSave = s->dirty;
	SavesResult res = fsessSaveIfDirty(s);
	if (!needsSave) f->result.save = MENUS_RESULT_SAVE_UNCHANGED;
	fsessSyncFlow(s, f);
	f->resultUnlocked = availableCount(s) - availBefore;
	f->resultNewRace = f->resultUnlocked > 0;
	f->resultChapterDone = savesHighestChapter(&s->profile) > chapterBefore;
	/* The Final Chapter flag belongs to the actual unlock pass (0x8c0194ac
	 * -> 0x8c0c4b70 -> 0x8c0c4e44). The preview can still include a prior
	 * result which the race just replaced, even on a missed target. */
	f->resultFinalChapter = career && passed && s->chapters.chapterCount >= 2 &&
	    chapterBefore == s->chapters.chapterCount - 2 &&
	    savesHighestChapter(&s->profile) == s->chapters.chapterCount - 1 &&
	    savesGetI32(&s->profile, SAVES_OFF_FINAL_CHAPTER) != 0;
	f->resultTargetMet = targetMet;
	f->message = fsessSaveNoticeFor(s);
	return res;
}

static bool raceGarageCar(const FsessStore *s, const MenusFlow *f, const char *carId, SavesGarageSlot *car)
{
	if (!carId || !f->pack || f->launch.watchDemo || f->launch.demoMode || f->launch.exhibition) return false;
	/* A borrowed or forced car must not inherit an unrelated garage setting. */
	const int slot = f->profile.garageSlot;
	if (f->launch.trialKind) *car = f->launch.trialCar;
	else if (f->carRecStaged && f->carChallengeActive) *car = f->carRec;
	else if (f->carChallengeActive || savesGetI32(&s->profile, SAVES_OFF_HIRED_CAR) >= 0 ||
	         slot < 0 || slot >= SAVES_GARAGE_SLOTS || !savesGarageGet(&s->profile, slot, car))
		return false;
	return car->used && car->carIdent >= 0 && car->carIdent < f->pack->carCount &&
	       f->pack->cars[car->carIdent].ident && !strcmp(carId, f->pack->cars[car->carIdent].ident);
}

int fsessRaceWindows(const FsessStore *s, const MenusFlow *f, const char *carId)
{
	if (f->launch.watchDemo || f->launch.demoMode || f->launch.exhibition) return 1;
	SavesGarageSlot car;
	return raceGarageCar(s, f, carId, &car) ? savesWindowsLevel(car.windowsTint) : SAVES_WINDOWS_DEFAULT;
}

int fsessRaceRoof(const FsessStore *s, const MenusFlow *f, const char *carId, bool wet, bool night)
{
	SavesGarageSlot car;
	if (!raceGarageCar(s, f, carId, &car)) return -1;
	const int style = wet ? car.roofRain : night ? car.roofNight : car.roofDay;
	return style >= 0 && style <= 2 ? style : 0;
}

int fsessCarChallengeSlot(const FsessStore *s)
{
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH) return -1;
	/* Only the usable slots P+0x3e4 are searched (0x8c052594: 3, bonuses raise it). */
	int32_t usable = savesGetI32(&s->profile, 0x3E4);
	if (usable <= 0) usable = 3;   /* the new-game value 0x8c018d44 */
	if (usable > SAVES_GARAGE_SLOTS) return -1;
	int32_t current = savesGetI32(&s->profile, SAVES_OFF_CURRENT_SLOT);
	int first = current >= 0 && current < usable ? current : 0;
	for (int i = 0; i < usable; ++i) {
		SavesGarageSlot slot;
		int n = (first + i) % usable;
		if (savesGarageGet(&s->profile, n, &slot) && !slot.used) return n;
	}
	return -1;
}

static SavesResult applyCarChallenge(FsessStore *s, const FsessCarChallenge *c, bool *earned, bool writeNow)
{
	/* Profile words of the mode-8 results path that have no SAVES_OFF name. */
	enum { OFF_CARS_EARNED = 0x57c, OFF_DISTANCE = 0x594, OFF_CAR_EARNED_PAGE = 0x1d0,
	       OFF_PASS = 0x1c8, OFF_ABORT = 0x1cc };
	if (earned) *earned = false;
	if (s->loadResult == SAVES_CATALOG_MISMATCH || s->saveResult == SAVES_CATALOG_MISMATCH)
		return SAVES_CATALOG_MISMATCH;
	SavesRaceRecord rec;
	SavesGarageSlot held;
	/* Only the reserved empty slot is ever written: an owned car is never replaced (E10). */
	if (!savesGarageGet(&s->profile, c->slot, &held) || held.used || !savesRaceGet(&s->profile, c->race, &rec))
		return SAVES_OK;
	EventResultState state = {0};
	state.stage.mode = EVENT_CAR_CHALLENGE;
	state.stage.circuits = 1;
	state.stage.time14 = c->targetMs;
	state.mode = EVENT_CAR_CHALLENGE;
	/* 0x8c01b68e race start flags; record +4 is never written for mode 8. */
	state.record.flags = (uint8_t)((rec.flags & ~(FLAG_COMPLETED | FLAG_TARGET | FLAG_JOKER)) | 3u);
	state.record.value4 = rec.value4;
	state.completed = c->completed;
	state.lapBest = c->bestLapMs;
	EvrCarChallenge car = {.hiredCar = -1, .garageSlot = c->slot,
	    .carsEarned = savesGetI32(&s->profile, OFF_CARS_EARNED),
	    .distanceTotal = savesGetF32(&s->profile, OFF_DISTANCE), .distance = c->distance};   /* D+0x230 */
	evrCarChallengeResults(&state, &car, c->car);
	rec.flags = state.record.flags;
	rec.driver = car.recordCar;
	savesRaceSet(&s->profile, c->race, &rec);
	savesSetI32(&s->profile, OFF_CARS_EARNED, car.carsEarned);
	savesSetF32(&s->profile, OFF_DISTANCE, car.distanceTotal);   /* G+0x594 (E10 writer, E26 value) */
	savesSetI32(&s->profile, SAVES_OFF_CURRENT_SLOT, car.garageSlot);
	savesSetI32(&s->profile, OFF_CAR_EARNED_PAGE, car.carEarned);
	savesSetI32(&s->profile, OFF_PASS, car.passFlag);
	savesSetI32(&s->profile, OFF_ABORT, car.abortFlag);
	if (state.record.flags & FLAG_TARGET) {
		/* E74: use the same defaults as a fresh editor record when no page was staged. */
		SavesGarageSlot slot = {.used = 1, .carIdent = c->car, .windowsTint = SAVES_WINDOWS_DEFAULT,
		                        .transmission = 1, .abs = 1};
		/* The car options page's record (E27): windows, transmission, ABS, colour and roofs the player chose. */
		if (c->staged && c->staged->used && c->staged->carIdent == c->car) slot = *c->staged;
		if (c->registration) strncpy(slot.registration, c->registration, sizeof slot.registration - 1);
		savesGarageSet(&s->profile, c->slot, &slot);
		savesSetI32(&s->profile, SAVES_OFF_CURRENT_SLOT, c->slot);
		if (s->chaptersReady) {
			float total = verifiedUnlockTotal(s);
			SavesUnlockContext u = unlockContext(s);
			if (isfinite(total)) savesApplyUnlocks(&s->profile, &u, total);
		}
		if (earned) *earned = true;
	}
	s->dirty = true;
	return writeNow ? fsessSaveNow(s) : SAVES_OK;
}

SavesResult fsessCommitCarChallenge(FsessStore *s, const FsessCarChallenge *c, bool *earned)
{
	return applyCarChallenge(s, c, earned, true);
}

/* The current car's selection key is part of the same award as the new
 * garage record. Write them together so a win rotates the backup once. */
static SavesResult saveChallengeFlow(FsessStore *s, MenusFlow *f, const FsessCarChallenge *c, bool *won)
{
	SavesResult res = applyCarChallenge(s, c, won, false);
	f->carRecStaged = false;
	/* Retail: a pass leaves the new car current, a failure leaves no car selected. */
	if (*won) f->carChallengeActive = false;
	else evcCancel(f);
	f->profile.garageSlot = savesGetI32(&s->profile, SAVES_OFF_CURRENT_SLOT);
	fsessPullFlow(s, f);
	return res == SAVES_OK ? fsessSaveIfDirty(s) : res;
}

SavesResult fsessFinishCarChallenge(FsessStore *s, MenusFlow *f, bool completed, int32_t bestLapMs,
                                    float distance, bool *earned)
{
	bool won = false;
	if (earned) *earned = false;
	FsessCarChallenge c = {.race = f->launch.raceIndex, .car = f->carChallengeCar, .slot = f->carChallengeSlot,
	    .targetMs = f->launch.targetMs, .completed = completed, .bestLapMs = bestLapMs, .distance = distance,
	    .staged = f->carRecStaged ? &f->carRec : NULL};
	if (!f->carChallengeActive) return SAVES_OK;
	SavesResult res = saveChallengeFlow(s, f, &c, &won);
	const MenusRaceResult result = f->result;
	fsessSyncFlow(s, f);
	f->result = result;
	f->result.save = res == SAVES_OK ? MENUS_RESULT_SAVE_OK : MENUS_RESULT_SAVE_FAILED;
	f->result.recordSaved = res == SAVES_OK;
	f->result.scoreKnown = true;          /* a CAR CHALLENGE scores 0 Kudos */
	f->result.attemptKudos = 0.0f;
	f->message = res != SAVES_OK ? fsessSaveNoticeFor(s) :
	    won ? "Well done! Car earned" : "You failed to earn the car";
	if (earned) *earned = won;
	return res;
}

SavesResult fsessApplyAutoCheat(FsessStore *s, MenusFlow *f, bool on)
{
	if (!s || !f) return SAVES_OK;
	if (!s->chaptersReady) {
		f->message = "Unlock All unavailable without chapter catalog";
		return SAVES_OK;
	}
	if (on) {
		SavesUnlockContext u = unlockContext(s);
		u.cheat = true;
		savesApplyUnlocks(&s->profile, &u, SAVES_CHEAT_KUDOS);
	} else {
		int rn = s->chapters.raceCount < SAVES_RACES ? s->chapters.raceCount : SAVES_RACES;
		for (int i = 0; i < rn; i++) {
			uint8_t *fl = s->profile.data + SAVES_OFF_RACES + 16u * (size_t)i;
			if ((*fl & 0x80u) && !(*fl & 2u)) *fl = 0;
		}
		int gn = s->groupCount < SAVES_GROUPS ? s->groupCount : SAVES_GROUPS;
		for (int g = 0; g < gn; g++) {
			size_t o = SAVES_OFF_GROUP_FLAGS + 4u * (size_t)g;
			if (savesGetU32(&s->profile, o) & 0x80u) savesSetU32(&s->profile, o, 0);
		}
		float realTotal = verifiedUnlockTotal(s);
		if (!isfinite(realTotal)) realTotal = savesKudos(&s->profile);
		int highest = 0;
		for (int c = 0; c < s->chapters.chapterCount; c++) {
			bool hasPassed = false;
			for (int j = 0; j < s->chapters.chapters[c].raceCount; j++) {
				if (savesRaceFlags(&s->profile, s->chapters.chapters[c].firstRace + j) & 2u) {
					hasPassed = true;
					break;
				}
			}
			bool earned = realTotal >= s->chapters.chapters[c].cumBase;
			if (c == s->chapters.chapterCount - 1 && c > 0) earned = hasPassed;
			if (earned || hasPassed) highest = c;
			else savesSetI32(&s->profile, SAVES_OFF_CHAPTER_FLAGS + 8u * (size_t)c, 0);
		}
		savesSetI32(&s->profile, SAVES_OFF_HIGHEST_CHAPTER, highest);
		SavesUnlockContext u = unlockContext(s);
		savesApplyUnlocks(&s->profile, &u, realTotal);
	}
	fsessSyncFlow(s, f);
	f->message = on ? "Unlock All enabled for this session" : "Unlock All disabled";
	return SAVES_OK;
}

SavesResult fsessGrantCarChallengeSkip(FsessStore *s, MenusFlow *f)
{
	if (!s || !f || !f->pack || !f->carChallengeActive ||
	    f->selectedEvent < 0 || f->selectedEvent >= f->pack->eventCount || f->carChallengeSlot < 0)
		return SAVES_OK;
	const MenusEvent *e = &f->pack->events[f->selectedEvent];
	const int32_t target = e->timeMs > 0 ? e->timeMs : 1000;
	bool won = false;
	FsessCarChallenge c = {.race = f->selectedEvent, .car = f->carChallengeCar, .slot = f->carChallengeSlot,
	    .targetMs = target, .completed = true, .bestLapMs = target,
	    .staged = f->carRecStaged ? &f->carRec : NULL};
	SavesResult res = saveChallengeFlow(s, f, &c, &won);
	fsessSyncFlow(s, f);
	f->state = MENUS_GARAGE;
	f->cursor = f->vehicleChoice;
	f->message = res != SAVES_OK ? fsessSaveNoticeFor(s) :
	    won ? "Car earned (Skip Car Challenge)" : "Could not earn car";
	return res;
}
