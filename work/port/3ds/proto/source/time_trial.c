/* Local Speed Challenge and the header-only MSRCHALL files. G11, D31.
 * 0x8c0b2128 stages a loan, 0x8c0b2c60 builds the 152-byte trial and
 * 0x8c0b2a38 loads it. A replay needs an entirely different payload. */
#include "time_trial.h"
#include "ghost_replay.h"
#include "modes_rules.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRIAL_PREFIX "MSRCHALL."
static bool validName(const char *name)
{
	return name && strlen(name) == 3 && strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == 3;
}

static const char *listFiles(const char *dir, MenusTrials *t)
{
	t->count = 0;
	t->truncated = false;
	DIR *d = opendir(dir);
	if (!d) return errno == ENOENT ? NULL : "Cannot open the save folder";
	for (;;) {
		errno = 0;
		const struct dirent *e = readdir(d);
		if (!e) break;
		if (strncmp(e->d_name, TRIAL_PREFIX, sizeof TRIAL_PREFIX - 1)) continue;
		const char *name = e->d_name + sizeof TRIAL_PREFIX - 1;
		if (!validName(name)) continue;
		/* Directory iteration order varies by card. Always show the first names alphabetically. */
		if (t->count >= MENUS_TRIAL_MAX) {
			t->truncated = true;
			if (strcmp(t->files[t->count - 1], name) <= 0) continue;
			t->count--;
		}
		int i = t->count++;
		while (i > 0 && strcmp(t->files[i - 1], name) > 0) {
			memcpy(t->files[i], t->files[i - 1], 4);
			i--;
		}
		memcpy(t->files[i], name, 4);
	}
	int err = errno;
	if (closedir(d) || err) {
		t->count = 0;
		return "Could not read the trial list";
	}
	return NULL;
}

static bool trialPath(char path[SAVES_PATH_MAX], const char *dir, const char *name)
{
	if (!validName(name)) return false;
	int n = snprintf(path, SAVES_PATH_MAX, "%s/" TRIAL_PREFIX "%s", dir, name);
	return n > 0 && n < SAVES_PATH_MAX;
}

static bool carDefinition(const MenusFlow *f, int car, CaoCar *def)
{
	return car >= 0 && car < f->pack->carCount && f->carInfo &&
	       f->carInfo(f, f->pack->cars[car].ident, def) &&
	       def->colourCount > 0 && def->colourCount <= CAO_COLOURS_MAX;
}

static bool validCar(const MenusFlow *f, const SavesGarageSlot *car)
{
	CaoCar def;
	if (car->used != 1 || !isfinite(car->odometerM) || car->odometerM < 0 ||
	    (unsigned)car->windowsTint > CAO_WINDOWS_MAX || (unsigned)car->roofDay > 2 ||
	    (unsigned)car->roofNight > 2 || (unsigned)car->roofRain > 2 ||
	    (unsigned)car->transmission > 1 || (unsigned)car->abs > 1 ||
	    !carDefinition(f, car->carIdent, &def) || (unsigned)car->colourIndex >= (unsigned)def.colourCount)
		return false;
	const CaoColour *paint = &def.colours[car->colourIndex];
	return paint->c0 == car->colour0 && paint->c1 == car->colour1;
}

static const MenusVehicle *trialVehicle(const MenusPack *p, const SavesGarageSlot *car)
{
	const char *id = p->cars[car->carIdent].ident;
	for (int i = 0; i <= p->vehicleCount; ++i) {
		const bool root = i == p->vehicleCount;
		const MenusVehicle *v = root ? &p->trialRoot : &p->vehicles[i];
		if ((!root && !v->sharedCircuit) || !v->carId || strcmp(v->carId, id) || !v->paintSlot ||
		    !*v->paintSlot || !v->renderModel || !*v->renderModel) continue;
		char *end;
		long slot = strtol(v->paintSlot, &end, 10);
		if (!*end && slot == car->colourIndex) return v; /* race roof is chosen after weather */
	}
	return NULL;
}

static const char *borrow(const MenusFlow *f, MenusTrialEntry *e)
{
	const MenusPack *p = f->pack;
	int which = f->trials.speedCar;
	if ((unsigned)which >= MENUS_SPEED_CARS || (unsigned)f->cursor >= MENUS_SPEED_EVENTS)
		return "Unknown Speed Challenge";
	int idx = p->speedCar[which].car;
	CaoCar def;
	if (!carDefinition(f, idx, &def)) return "Challenge car unavailable";
	int paint = 0;
	while (paint < def.colourCount && (!def.colours[paint].name ||
	       strcmp(def.colours[paint].name, p->speedCar[which].paint))) paint++;
	if (paint == def.colourCount) return "Challenge paint unavailable";
	const MenusEvent *race = &p->events[p->speedEvent[f->cursor].race];
	const MenusCircuit *c = menusFindCircuit(p, race->circuits[0]);
	if (!c) return "Challenge circuit unavailable";
	e->circuit = (int)(c - p->circuits);
	e->car = (SavesGarageSlot){.used = 1, .carIdent = idx, .roofDay = 0, .roofNight = 1, .roofRain = 2,
	    .windowsTint = 1, .transmission = 1, .abs = 1, .colourIndex = paint,
	    .colour0 = def.colours[paint].c0, .colour1 = def.colours[paint].c1};
	if (!caoSetRegistration(&e->car, p->speedCar[which].plate)) return "Challenge plate invalid";
	return NULL;
}

static const char *readTrial(const FsessStore *s, const MenusFlow *f, MenusTrialEntry *e)
{
	const MenusTrials *t = &f->trials;
	char path[SAVES_PATH_MAX];
	if (f->cursor < 0 || f->cursor >= t->count || !trialPath(path, s->paths.dir, t->files[f->cursor]))
		return "Choose a trial";
	uint8_t raw[GHOST_HEADER_SIZE];
	size_t n = 0;
	if (!s->fs.readAll || s->fs.readAll(s->fs.user, path, raw, sizeof raw, &n) != SAVES_FS_OK)
		return "Could not read this trial";
	GhostHeader h;
	if (n != sizeof raw || !ghostHeaderRead(raw, n, &h) || h.frameCount || h.payloadBytes || h.driverModelIdx ||
	    h.lapTimeMs != SAVES_NO_TIME_MS || h.split1Ms != SAVES_NO_TIME_MS || h.split2Ms != SAVES_NO_TIME_MS ||
	    h.nightFlag || h.fogLevel || (unsigned)h.rainLevel > MR_WEATHER_MAX || !validCar(f, &h.car))
		return "Invalid trial or incompatible car";
	for (int i = 0; i < f->pack->routeCount; i++) {
		if (f->pack->trialArea[i] != h.areaIdx || f->pack->trialRoute[i] != h.routeIdx) continue;
		const MenusCircuit *c = menusFindCircuit(f->pack, f->pack->routes[i].circuit);
		if (!c || !c->timeAttackRecordEligible || c->timeAttackRace != f->pack->routes[i].race) break;
		e->car = h.car;
		e->circuit = (int)(c - f->pack->circuits);
		e->weather = h.rainLevel;
		return NULL;
	}
	return "Trial circuit unavailable";
}

/* New names only. Stage, flush, compare every byte, then publish with an exclusive rename.
 * A short write or a collision cannot replace another trial, profile or replay. */
static const char *writeTrial(const FsessStore *s, const MenusFlow *f)
{
	const MenusTrials *t = &f->trials;
	const SavesFs *fs = &s->fs;
	const char *dir = s->paths.dir;
	char path[SAVES_PATH_MAX], tmp[SAVES_PATH_MAX];
	if (!f->saveEnabled || s->saveBlocked || !fs->makeDir || !fs->readAll || !fs->writeNew || !fs->renameFile)
		return "Trial storage unavailable";
	if (t->count >= MENUS_TRIAL_MAX) return "Trial list full";
	if (!trialPath(path, dir, t->name)) return "Use three letters or digits";
	int len = snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (len < 0 || (size_t)len >= sizeof tmp) return "Trial path too long";
	if (t->circuit < 0 || t->circuit >= f->pack->circuitCount || (unsigned)t->weather > MR_WEATHER_MAX)
		return "Choose a circuit and weather";
	const MenusCircuit *c = &f->pack->circuits[t->circuit];
	int route = c->timeAttackRace - f->pack->eventCount;
	if (!c->timeAttackRecordEligible || route < 0 || route >= f->pack->routeCount ||
	    !menusTimeAttackCircuitAvailable(f, c)) return "Choose an open circuit";
	GhostHeader h = {0};
	if (!savesGarageGet(&s->profile, t->slot, &h.car) || !validCar(f, &h.car) ||
	    !trialVehicle(f->pack, &h.car)) return "Choose a car from your garage";
	h.lapTimeMs = h.split1Ms = h.split2Ms = SAVES_NO_TIME_MS;
	h.areaIdx = f->pack->trialArea[route];
	h.routeIdx = f->pack->trialRoute[route];
	h.rainLevel = t->weather; /* this field carries the whole weather selector, including fog */
	uint8_t raw[GHOST_HEADER_SIZE], check[GHOST_HEADER_SIZE];
	if (!ghostHeaderWrite(&h, raw)) return "Could not encode the trial";
	/* Preserve all 64 bytes of the original slot, including the unmodelled word at +0x3c. */
	memcpy(raw + 0x28, s->profile.data + SAVES_OFF_GARAGE + (size_t)t->slot * 0x40, 0x40);
	SavesFsStatus status = fs->makeDir(fs->user, dir);
	if (status != SAVES_FS_OK && status != SAVES_FS_EXISTS) return "Cannot open the save folder";
	size_t n = 0;
	if (fs->readAll(fs->user, path, check, sizeof check, &n) != SAVES_FS_NOENT) return "Name in use. Pick another";
	savesStepDone(fs, "trial-name");
	status = fs->writeNew(fs->user, tmp, raw, sizeof raw);
	savesStepDone(fs, "trial-write");
	if (status == SAVES_FS_EXISTS) return "Unfinished trial. Pick a new name";
	if (status != SAVES_FS_OK) return status == SAVES_FS_FULL ? "SD card full" : "Could not write trial";
	if (fs->readAll(fs->user, tmp, check, sizeof check, &n) != SAVES_FS_OK || n != sizeof raw ||
	    memcmp(check, raw, sizeof raw)) return "Could not verify trial";
	savesStepDone(fs, "trial-check");
	if (fs->renameFile(fs->user, tmp, path) != SAVES_FS_OK) return "Trial not saved. Pick a new name";
	savesStepDone(fs, "trial-install");
	return NULL;
}

const char *timeTrialRequest(FsessStore *s, MenusFlow *f, MenusTrialRequest op, MenusTrialEntry *out)
{
	if (!s || !f || !f->pack || !f->pack->trialAreaCount) return "Rebuild the circuit catalog";
	if (op != TRIAL_BORROW && !s->paths.dir[0]) return "Trial storage unavailable";
	if (op == TRIAL_LIST) return listFiles(s->paths.dir, &f->trials);
	if (op == TRIAL_WRITE) return writeTrial(s, f);
	if (!out || (op != TRIAL_READ && op != TRIAL_BORROW)) return "Choose a trial";
	MenusTrialEntry e = {0};
	const char *error = op == TRIAL_READ ? readTrial(s, f, &e) : borrow(f, &e);
	if (error) return error;
	e.vehicle = trialVehicle(f->pack, &e.car);
	if (!e.vehicle) return "Trial car or paint unavailable";
	*out = e;
	return NULL;
}
