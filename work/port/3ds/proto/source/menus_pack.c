#include "menus_pack.h"
#include "eventrules.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void reset(MenusPack *p)
{
	free(p->buf);
	memset(p, 0, sizeof *p);
}

void menusPackFree(MenusPack *pack) { reset(pack); }

/* Split `line` at TABs in place. Returns the field count (at most `max`). */
static int splitTabs(char *line, char **field, int max)
{
	int n = 0;
	field[n++] = line;
	for (char *c = line; *c; c++) {
		if (*c == '\t') {
			*c = '\0';
			if (n == max) return -1;
			field[n++] = c + 1;
		}
	}
	return n;
}

static bool toInt(const char *s, long lo, long hi, int *out)
{
	char *end;
	if (!*s) return false;
	long v = strtol(s, &end, 10);
	if (*end || v < lo || v > hi) return false;
	*out = (int)v;
	return true;
}

static bool toFloat(const char *s, float *out)
{
	char *end;
	if (!*s) return false;
	float v = strtof(s, &end);
	if (*end || !isfinite(v)) return false;
	*out = v;
	return true;
}

static bool parseRow(MenusPack *p, char **f, int n)
{
	const char *t = f[0];
	if (!strcmp(t, "V") && n == 3) {
		if (p->varCount == MENUS_MAX_VARS) return false;
		p->vars[p->varCount++] = (MenusVar){f[1], f[2]};
	} else if (!strcmp(t, "G") && (n == 6 || (n == 7 && !strcmp(f[6], "shared")))) {
		if (p->vehicleCount == MENUS_MAX_PACK_VEHICLES || !f[1][0] || strlen(f[1]) > 31 ||
		    f[1][strspn(f[1], "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")] ||
		    !f[2][0] || !f[3][0] || !f[4][0] || !f[5][0]) return false;
		for (int i=0;i<p->vehicleCount;i++)
			if (!strcmp(p->vehicles[i].slug, f[1])) return false;
		p->vehicles[p->vehicleCount++] = (MenusVehicle){f[1], f[2], f[3], f[4], f[5], n == 7};
	} else if (!strcmp(t, "U") && n == 6) {
		int index;
		MenusCarGroup group = {.name = f[2]};
		if (!toInt(f[1], 0, CAR_GROUP_MAX - 1, &index) || index != p->carGroupCount ||
		    !*f[2] || strlen(f[2]) >= CAR_STR || strchr(f[2], '\r') ||
		    !toInt(f[3], -2, MENUS_MAX_CHAPTERS - 1, &group.chapter) ||
		    !toInt(f[4], 0, CAR_LIST_MAX - 1, &group.firstCar) ||
		    !toInt(f[5], 1, CAR_LIST_MAX - group.firstCar, &group.carCount)) return false;
		for (int i = 0; i < index; ++i)
			if (!strcmp(p->carGroups[i].name, group.name)) return false;
		p->carGroups[p->carGroupCount++] = group;
	} else if (!strcmp(t, "J") && n >= 4 && n <= 6) {
		int index;
		MenusCar car = {.ident = f[2], .style = n >= 5 ? f[4] : NULL};
		if (n == 6 && (!toFloat(f[5], &car.scale) || car.scale < 0.1f || car.scale > 16.0f)) return false;
		if (car.style && (!*car.style || strlen(car.style) >= CAR_STR)) return false;
		if (!toInt(f[1], 0, CAR_LIST_MAX - 1, &index) || index != p->carCount ||
		    !*f[2] || strlen(f[2]) >= CAR_STR || strchr(f[2], '\r') ||
		    !toInt(f[3], -1, MENUS_MAX_EVENTS - 1, &car.challengeRace)) return false;
		for (int i = 0; i < index; ++i)
			if (!strcmp(p->cars[i].ident, car.ident)) return false;
		p->cars[p->carCount++] = car;
	} else if (!strcmp(t, "L") && n == 3) {
		if (p->labelCount == MENUS_MAX_LABELS) return false;
		p->labels[p->labelCount++] = (MenusLabel){f[1], f[2]};
	} else if (!strcmp(t, "M") && n == 3) {
		int mode;
		if (!toInt(f[1], 0, MENUS_MAX_MODES - 1, &mode)) return false;
		p->modeNames[mode] = f[2];
	} else if (!strcmp(t, "T") && n == 3) {
		char *end;
		unsigned long a = strtoul(f[1], &end, 16);
		if (*end || !*f[1] || p->textCount == MENUS_MAX_TEXTS) return false;
		p->texts[p->textCount++] = (MenusText){(uint32_t)a, f[2]};
	} else if (!strcmp(t, "C") && n == 6) {
		int idx;
		MenusChapter c;
		if (!toInt(f[1], 0, MENUS_MAX_CHAPTERS - 1, &idx) || idx != p->chapterCount ||
		    !toFloat(f[2], &c.cumBase) || !toInt(f[3], 0, MENUS_MAX_EVENTS - 1, &c.firstRace) ||
		    !toInt(f[4], 0, MENUS_MAX_EVENTS, &c.raceCount) || c.firstRace + c.raceCount > MENUS_MAX_EVENTS)
			return false;
		c.name = f[5];
		p->chapters[p->chapterCount++] = c;
	} else if (!strcmp(t, "E") && (n == 8 || n == 9)) {
		MenusEvent e;
		memset(&e, 0, sizeof e);
		int tms;
		if (!toInt(f[1], 0, MENUS_MAX_EVENTS - 1, &e.index) || e.index != p->eventCount ||
		    !toInt(f[2], -1, MENUS_MAX_CHAPTERS - 1, &e.chapter) || !toInt(f[3], 0, MENUS_MAX_MODES - 1, &e.mode) ||
		    !toInt(f[5], 0, 99, &e.laps) || !toInt(f[6], -1, 0x7fffffff, &tms))
			return false;
		e.timeMs = tms;
		e.catalogLaps = e.laps;
		if (strcmp(f[4], "-")) {
			if (!toFloat(f[4], &e.threshold)) return false;
			e.hasThreshold = true;
		}
		char *c = f[7];
		while (*c) {
			if (e.circuitCount == MENUS_MAX_EVENT_CIRCUITS) return false;
			e.circuits[e.circuitCount++] = c;
			char *comma = strchr(c, ',');
			if (!comma) break;
			*comma = '\0';
			c = comma + 1;
		}
		if (n == 9) {
			char *laps = f[8];
			if (!e.circuitCount) return false;
			for (int i = 0; i < e.circuitCount; i++) {
				char *comma = strchr(laps, ',');
				if ((comma != NULL) != (i + 1 < e.circuitCount)) return false;
				if (comma) *comma = 0;
				int count;
				if (!toInt(laps, 0, 99, &count)) return false;
				e.circuitLaps[i] = (uint8_t)count;
				if (comma) laps = comma + 1;
			}
			if (e.circuitCount == 1) e.laps = e.circuitLaps[0];   /* a repeated Laps= replaced field 5 */
		} else if (e.circuitCount == 1) {
			e.circuitLaps[0] = (uint8_t)e.laps;
		}
		p->events[p->eventCount++] = e;
	} else if (!strcmp(t, "R") && (n == 6 || n == 7)) {   /* after the E rows; event_prerace.h */
		int race, subtype, opponents, points, maxOvertake = 0;
		float speed;
		if (!toInt(f[1], 0, p->eventCount - 1, &race) || p->events[race].hasRules ||
		    !toInt(f[2], 0, 10, &subtype) || !toInt(f[3], 0, 32, &opponents) ||
		    !toInt(f[4], 0, 100000, &points) || !toFloat(f[5], &speed) || speed < 0 || speed > 100000 ||
		    (n == 7 && !toInt(f[6], 1, 255, &maxOvertake)))
			return false;
		MenusEvent *e = &p->events[race];
		e->maxOvertake = (uint8_t)maxOvertake;
		e->hasRules = true;
		e->subtype = (uint8_t)subtype;
		e->opponents = (uint8_t)opponents;
		e->points = points;
		e->speed = speed;
	} else if (!strcmp(t, "S") && n == 3) {   /* after the E and J rows */
		int race;
		if (!toInt(f[1], 0, p->eventCount - 1, &race) || p->events[race].rivalCount) return false;
		MenusEvent *e = &p->events[race];
		for (char *c = f[2]; c; ) {
			char *comma = strchr(c, ',');
			if (comma) *comma = '\0';
			int car;
			if (e->rivalCount == MENUS_MAX_RIVALS || !toInt(c, 0, p->carCount - 1, &car)) return false;
			e->rivalCar[e->rivalCount++] = (uint8_t)car;
			c = comma ? comma + 1 : NULL;
		}
	} else if (!strcmp(t, "B") && n == 10) {
		int index;
		MenusBonus b = {.reward = f[8], .name = f[9]};
		if (p->bonusCount == MENUS_MAX_BONUSES || !toInt(f[1], 0, MENUS_MAX_BONUSES - 1, &index) ||
		    index != p->bonusCount || !toInt(f[2], -128, 127, &b.chapter1) || !toInt(f[3], 0, 255, &b.race1) ||
		    !toFloat(f[4], &b.kudos) || !toInt(f[5], -1, CAR_LIST_MAX - 1, &b.car) ||
		    !toInt(f[6], 0, 255, &b.timeStart10) || !toInt(f[7], 0, 255, &b.timeEnd10) ||
		    strlen(b.reward) >= MENUS_BONUS_TEXT || strlen(b.name) >= MENUS_BONUS_TEXT) return false;
		p->bonuses[p->bonusCount++] = b;
	} else if ((!strcmp(t, "O") || !strcmp(t, "H")) && n == 3) {
		bool open = t[0] == 'O';
		int *count = open ? &p->openCount : &p->cheatCount;
		int limit = open ? MENUS_MAX_OPEN : MENUS_MAX_CHEATS, index;
		if (*count == limit || !toInt(f[1], 0, limit - 1, &index) || index != *count ||
		    !*f[2] || strlen(f[2]) >= MENUS_BONUS_TEXT) return false;
		(open ? p->openCircuits : p->cheats)[(*count)++] = f[2];
	} else if (!strcmp(t, "A") && (n == 4 || n == 5)) {
		int race, starter, gmt = 0;
		if (n == 5 && !toInt(f[4], -12, 14, &gmt)) return false;
		if (p->routeCount == MENUS_MAX_CIRCUITS || !*f[2] || strchr(f[2], '\r') ||
		    !toInt(f[1], 0, MENUS_MAX_EVENTS - 1, &race) || !toInt(f[3], 0, 1, &starter)) return false;
		for (int i = 0; i < p->routeCount; ++i)
			if (!strcmp(p->routes[i].circuit, f[2])) return false;
		p->routes[p->routeCount++] = (MenusRoute){f[2], race, starter != 0, n == 5, gmt};
	} else if (!strcmp(t, "K") && (n == 6 || n == 8 || n == 9)) {
		int flags, race = -1, split = -1, eligible = 0;
		if (p->circuitCount == MENUS_MAX_CIRCUITS || !f[1][0] || menusFindCircuit(p, f[1]) ||
		    !toInt(f[4], 0, 15, &flags) ||
		    (strcmp(f[3], "verified") && strcmp(f[3], "verified-caveat")) ||
		    strstr(f[5], "..") || strchr(f[5], ':') || f[5][0] == '/')
			return false;
		if (n >= 8 && (!toInt(f[6], 0, MENUS_MAX_EVENTS - 1, &race) ||
		               !toInt(f[7], 0, MENUS_MAX_CIRCUITS - 1, &split))) return false;
		if (n == 9 && !toInt(f[8], 0, 1, &eligible)) return false;
		p->circuits[p->circuitCount++] = (MenusCircuit){f[1], f[2], f[5], f[3][8] == '-', (unsigned)flags,
		                                               eligible != 0, race, split};
	} else if (!strcmp(t, "D") && n == 4) {
		int timeout;
		if (p->demoCount == MENUS_MAX_DEMOS || !toInt(f[3], 1, 3600, &timeout)) return false;
		p->demos[p->demoCount++] = (MenusDemo){f[1], f[2], timeout};
	} else {
		return false;
	}
	return true;
}

static bool validCarCatalog(const MenusPack *pack)
{
	int next = 0;
	for (int i = 0; i < pack->carGroupCount; ++i) {
		const MenusCarGroup *group = &pack->carGroups[i];
		if (group->firstCar != next || group->chapter >= pack->chapterCount) return false;
		next += group->carCount;
	}
	if (next != pack->carCount) return false;
	bool raceUsed[MENUS_MAX_EVENTS] = {0};
	for (int i = 0; i < pack->carCount; ++i) {
		int race = pack->cars[i].challengeRace;
		if (race < 0) continue;
		if (race >= pack->eventCount || raceUsed[race] || pack->events[race].mode != EVENT_CAR_CHALLENGE ||
		    pack->events[race].chapter != -1) return false;
		raceUsed[race] = true;
	}
	return true;
}

bool menusPackParse(MenusPack *pack, const void *data, size_t size)
{
	char *copy = NULL;
	if (data && size >= 8 && size <= MENUS_PACK_MAX_BYTES) {
		copy = malloc(size + 1);
		if (copy) memcpy(copy, data, size);
	}
	return menusPackParseOwned(pack, copy, size);
}

bool menusPackParseOwned(MenusPack *pack, char *data, size_t size)
{
	memset(pack, 0, sizeof *pack);
	pack->buf = data;
	if (!data || size < 8 || size > MENUS_PACK_MAX_BYTES) goto bad;
	pack->buf[size] = '\0';
	pack->size = size;
	if (memchr(pack->buf, '\0', size)) goto bad;
	char *line = pack->buf;
	bool header = false, ended = false;
	int records = 0;
	while (*line) {
		char *nl = strchr(line, '\n');
		if (!nl) goto bad;                    /* every row is newline-terminated */
		*nl = '\0';
		if (nl > line && nl[-1] == '\r') nl[-1] = '\0';
		if (ended) goto bad;                  /* nothing after END */
		if (!header) {
			if (strcmp(line, "MSRFE1")) goto bad;
			header = true;
		} else if (line[0] == '#' || !line[0]) {
			/* comment */
		} else {
			char *f[10];
			int n = splitTabs(line, f, 10);
			if (n < 0) goto bad;
			if (!strcmp(f[0], "END")) {
				int count;
				if (n != 2 || !toInt(f[1], 0, 1 << 20, &count) || count != records) goto bad;
				ended = true;
			} else {
				if (!parseRow(pack, f, n)) goto bad;
				records++;
			}
		}
		line = nl + 1;
	}
	if (!ended || !validCarCatalog(pack)) goto bad;
	int starterCount = 0;
	for (int i = 0; i < pack->routeCount; ++i) {
		const MenusRoute *route = &pack->routes[i];
		if (route->race != pack->eventCount + i) goto bad;
		starterCount += route->starter;
	}
	if (starterCount > 4) goto bad;
	int splitBase = 0;
	for (int i = 0; i < pack->eventCount; i++)
		if (pack->events[i].mode == 2) splitBase++;
	bool raceUsed[MENUS_MAX_EVENTS] = {0};
	for (int i = 0; i < pack->circuitCount; i++) {
		const MenusCircuit *c = &pack->circuits[i];
		if (c->timeAttackRace < 0) continue;
		int route = c->timeAttackRace - pack->eventCount;
		if (route < 0 || raceUsed[c->timeAttackRace] || c->timeAttackSplit != splitBase + route) goto bad;
		if (pack->routeCount && (route >= pack->routeCount ||
		    strcmp(c->circuit, pack->routes[route].circuit))) goto bad;
		raceUsed[c->timeAttackRace] = true;
	}
	for (int i = 0; i < pack->chapterCount; i++) {
		const MenusChapter *chapter = &pack->chapters[i];
		int end = chapter->firstRace + chapter->raceCount;
		if (end > pack->eventCount) goto bad;
		for (int race = chapter->firstRace; race < end; race++)
			if (pack->events[race].chapter != i) goto bad;
	}
	for (int race = 0; race < pack->eventCount; race++) {
		int index = pack->events[race].chapter;
		if (index < 0) continue;
		if (index >= pack->chapterCount) goto bad;
		const MenusChapter *chapter = &pack->chapters[index];
		if (race < chapter->firstRace || race >= chapter->firstRace + chapter->raceCount) goto bad;
	}
	return true;
bad:
	reset(pack);
	return false;
}

const char *menusLabel(const MenusPack *pack, const char *id, const char *fallback)
{
	if (pack)
		for (int i = 0; i < pack->labelCount; i++)
			if (!strcmp(pack->labels[i].id, id)) return pack->labels[i].text;
	return fallback;
}

const char *menusText(const MenusPack *pack, uint32_t addr)
{
	if (pack)
		for (int i = 0; i < pack->textCount; i++)
			if (pack->texts[i].addr == addr) return pack->texts[i].text;
	return NULL;
}

const char *menusVar(const MenusPack *pack, const char *key, const char *fallback)
{
	if (pack)
		for (int i = 0; i < pack->varCount; i++)
			if (!strcmp(pack->vars[i].key, key)) return pack->vars[i].value;
	return fallback;
}

int menusVarInt(const MenusPack *pack, const char *key, int fallback)
{
	const char *v = menusVar(pack, key, NULL);
	int out;
	return v && toInt(v, -0x7fffffffL, 0x7fffffffL, &out) ? out : fallback;
}

static uint64_t catalogBytes(uint64_t id, const void *data, size_t size)
{
	const uint8_t *bytes = data;
	for (size_t i = 0; i < size; ++i) id = (id ^ bytes[i]) * UINT64_C(1099511628211);
	return id;
}

static uint64_t catalogWord(uint64_t id, uint32_t word)
{
	uint8_t wire[4] = {word, word >> 8, word >> 16, word >> 24};
	return catalogBytes(id, wire, sizeof wire);
}

uint64_t menusPackRouteCatalogId(const MenusPack *pack)
{
	if (!pack || !pack->buf || !pack->routeCount) return 0;
	static const char domain[] = "MSR circuit availability slots v1";
	uint64_t id = catalogBytes(UINT64_C(14695981039346656037), domain, sizeof domain);
	id = catalogWord(id, (uint32_t)pack->eventCount);
	id = catalogWord(id, (uint32_t)pack->routeCount);
	for (int i = 0; i < pack->routeCount; ++i) {
		const char *name = pack->routes[i].circuit;
		id = catalogBytes(id, name, strlen(name) + 1);
	}
	return id ? id : 1;
}

uint64_t menusPackCarCatalogId(const MenusPack *pack)
{
	if (!pack || !pack->buf || !pack->carGroupCount || !pack->carCount) return 0;
	static const char domain[] = "MSR car progression slots v1";
	uint64_t id = catalogBytes(UINT64_C(14695981039346656037), domain, sizeof domain);
	id = catalogWord(id, (uint32_t)pack->carGroupCount);
	for (int i = 0; i < pack->carGroupCount; ++i) {
		const MenusCarGroup *group = &pack->carGroups[i];
		id = catalogBytes(id, group->name, strlen(group->name) + 1);
		id = catalogWord(id, (uint32_t)group->chapter);
		id = catalogWord(id, (uint32_t)group->firstCar);
		id = catalogWord(id, (uint32_t)group->carCount);
	}
	id = catalogWord(id, (uint32_t)pack->carCount);
	for (int i = 0; i < pack->carCount; ++i) {
		const MenusCar *car = &pack->cars[i];
		id = catalogBytes(id, car->ident, strlen(car->ident) + 1);
		id = catalogWord(id, (uint32_t)car->challengeRace);
	}
	return id ? id : 1;
}

static uint64_t catalogFloat(uint64_t id, float value)
{
	uint32_t word = 0;
	if (value != 0.0f) memcpy(&word, &value, sizeof word);
	return catalogWord(id, word);
}

uint64_t menusPackCatalogId(const MenusPack *pack)
{
	if (!pack || !pack->buf) return 0;
	static const char domain[] = "MSR catalog slots v1";
	uint64_t id = catalogBytes(UINT64_C(14695981039346656037), domain, sizeof domain);
	id = catalogWord(id, (uint32_t)menusVarInt(pack, "InitialJokers", MENUS_DEFAULT_INITIAL_JOKERS));
	id = catalogWord(id, (uint32_t)menusVarInt(pack, "MaxJokers", MENUS_DEFAULT_MAX_JOKERS));
	id = catalogWord(id, (uint32_t)menusVarInt(pack, "JokersEvery", MENUS_DEFAULT_JOKERS_EVERY));
	id = catalogWord(id, (uint32_t)pack->chapterCount);
	for (int i = 0; i < pack->chapterCount; ++i) {
		const MenusChapter *chapter = &pack->chapters[i];
		id = catalogWord(id, (uint32_t)chapter->firstRace);
		id = catalogWord(id, (uint32_t)chapter->raceCount);
		id = catalogFloat(id, chapter->cumBase);
	}
	id = catalogWord(id, (uint32_t)pack->eventCount);
	for (int i = 0; i < pack->eventCount; ++i) {
		const MenusEvent *event = &pack->events[i];
		id = catalogWord(id, (uint32_t)event->index);
		id = catalogWord(id, (uint32_t)event->chapter);
		id = catalogWord(id, (uint32_t)event->mode);
		id = catalogWord(id, event->hasThreshold);
		if (event->hasThreshold) id = catalogFloat(id, event->threshold);
		id = catalogWord(id, (uint32_t)event->catalogLaps);
		id = catalogWord(id, (uint32_t)event->timeMs);
		id = catalogWord(id, (uint32_t)event->circuitCount);
		for (int circuit = 0; circuit < event->circuitCount; ++circuit) {
			const char *name = event->circuits[circuit];
			size_t length = strlen(name);
			id = catalogWord(id, (uint32_t)length);
			id = catalogBytes(id, name, length);
		}
	}
	return id ? id : 1;
}

uint64_t menusPackTimeAttackCatalogId(const MenusPack *pack)
{
	if (!pack || !pack->buf) return 0;
	static const char domain[] = "MSR Time Attack slots v1";
	uint64_t id = catalogBytes(UINT64_C(14695981039346656037), domain, sizeof domain);
	const MenusCircuit *byRace[MENUS_MAX_EVENTS] = {0};
	for (int i = 0; i < pack->circuitCount; i++) {
		const MenusCircuit *c = &pack->circuits[i];
		if (c->timeAttackRecordEligible && c->timeAttackRace >= 0 &&
		    c->timeAttackRace < MENUS_MAX_EVENTS) byRace[c->timeAttackRace] = c;
	}
	bool found = false;
	for (int race = 0; race < MENUS_MAX_EVENTS; race++) {
		const MenusCircuit *c = byRace[race];
		if (!c) continue;
		found = true;
		id = catalogWord(id, (uint32_t)race);
		id = catalogWord(id, (uint32_t)c->timeAttackSplit);
		id = catalogBytes(id, c->circuit, strlen(c->circuit) + 1);
	}
	return found ? (id ? id : 1) : 0;
}

const char *menusModeName(const MenusPack *pack, int mode)
{
	return pack && mode >= 0 && mode < MENUS_MAX_MODES && pack->modeNames[mode] ? pack->modeNames[mode] : "Event";
}

const MenusCircuit *menusFindCircuit(const MenusPack *pack, const char *circuit)
{
	if (pack && circuit)
		for (int i = 0; i < pack->circuitCount; i++)
			if (!strcmp(pack->circuits[i].circuit, circuit)) return &pack->circuits[i];
	return NULL;
}
