/* Text view of the frontend flow (see menus_view.h). Retail labels come from the owner pack;
 * the fallbacks here are neutral port wording, not retail text. */
#include "menus_view.h"
#include "eventrules.h"
#include "event_carchallenge.h"
#include "event_prerace.h"
#include "event_bonus.h"
#include "modes_rules.h"
#ifdef __3DS__
#include "msr_lang_3ds.h"
#endif

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Help-text record addresses used by the home page FUN_8c058920 (FUN_8c0641f0(button, record)). */
#define HELP_GARAGE     0x8c115058u
#define HELP_STREET     0x8c11508cu
#define HELP_NEED_CAR   0x8c1151f8u
#define HELP_TIMEATTACK 0x8c1150c0u
#define HELP_QUICK      0x8c1150f4u
#define HELP_INTERNET_U 0x8c115128u
#define HELP_OPTIONS    0x8c115190u
#define HELP_QUIT       0x8c115024u
#define HELP_SAVE       0x8c116168u

typedef struct { MenusViewLines *out; int row; MenusPackProbe probe; void *probeUser; } Ctx;

static void put(Ctx *c, const char *fmt, ...)
{
	if (c->row >= MENUS_VIEW_ROWS) return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf((*c->out)[c->row], MENUS_VIEW_COLS + 1, fmt, ap);
	va_end(ap);
	c->row++;
}

static const char *L(const MenusFlow *f, const char *id, const char *fallback)
{
	const char *s = menusLabel(f->pack, id, fallback);
#ifdef __3DS__
	return msrTrLabel(s);
#else
	return s;
#endif
}

static const char *baseVehicleLabel(const MenusPack *pack, const char *fallback)
{
	return menusVar(pack, "PackedVehicleLabel", menusVar(pack, "PackedCar", fallback));
}

void menusViewPlainText(const char *src, char *out, int size)
{
	int n = 0;
	if (size <= 0) return;
	for (const char *s = src ? src : ""; *s && n < size - 1; s++) {
		const unsigned char u = (unsigned char)*s;
		if (u == '[') {
			const char *e = strchr(s, ']');
			if (e) {
				if (!strncmp(s, "[CR]", 4) && n && out[n - 1] != ' ') out[n++] = ' ';
				s = e;
				continue;
			}
		}
		if (u == '*') continue;
		if (u >= 0x80u && u <= 0x9fu) continue;        /* original colour escapes */
		if (u == '\r' || u == '\n') {
			if (n && out[n - 1] != ' ') out[n++] = ' ';
			continue;
		}
		/* Keep Latin-1 (0xa0..0xff) as single bytes: dash_3ds.c cacheMenuRow converts Latin-1 -> UTF-8. */
		out[n++] = (char)u;
	}
	out[n] = '\0';
}

static void putWrapped(Ctx *c, const char *prefix, const char *p, int rows)
{
	const int width = MENUS_CONSOLE_COLS - (int)strlen(prefix);
	while (*p && rows-- > 0) {
		int len = (int)strlen(p);
		int take = len <= width ? len : width;
		if (take < len) {
			int sp = take;
			while (sp > 0 && p[sp] != ' ') sp--;
			if (sp > 0) take = sp;
		}
		put(c, "%s%.*s", prefix, take, p);
		p += take;
		while (*p == ' ') p++;
	}
}

static void putHelp(Ctx *c, const char *text, int rows)
{
	char plain[512];
	menusViewPlainText(text, plain, sizeof plain);
	putWrapped(c, "", plain, rows);
}

static void putHelpRecord(Ctx *c, const MenusPack *p, uint32_t addr, int rows)
{
#ifdef __3DS__
	const char *tr = msrTr(addr);
	if (tr) {
		char expanded[512];
		msrTrExpand(tr, NULL, expanded, sizeof expanded);
		putHelp(c, expanded, rows);
		return;
	}
#endif
	putHelp(c, menusText(p, addr), rows);
}

static void item(Ctx *c, const MenusFlow *f, int i, bool enabled, const char *fmt, ...)
{
	char text[MENUS_VIEW_COLS + 1];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	put(c, "%c%c%s", i == f->cursor ? '>' : ' ', enabled ? ' ' : '-', text);
}

static void putPackPath(Ctx *c, const char *path)
{
	if (!strncmp(path, "sdmc:", 5)) path += 5;
	const size_t width = MENUS_CONSOLE_COLS - 2;
	for (int rows = MENUS_PACK_PATH_ROWS; *path && rows; rows--) {
		size_t len = strlen(path);
		size_t take = len;
		if (len > width) {
			take = width;
			/* Prefer directory boundaries while leaving room for the complete path. */
			for (size_t i = width; i > 0; i--) {
				if (path[i-1] == '/' && len-i <= (rows-1)*width) { take = i; break; }
			}
		}
		put(c, "! %.*s", (int)take, path);
		path += take;
	}
}

static void showBlockedCircuit(Ctx *c, const MenusFlow *f, const char *circuit, const char *reason)
{
	const char *root = f->packRoot ? f->packRoot : "";
	char path[256];
	bool missingCar = reason == menusPackStatusBlocker(MENUS_PACK_VEHICLE_MISSING);
	if (missingCar || reason == menusPackStatusBlocker(MENUS_PACK_VEHICLE_UNREADABLE)) {
		put(c, "! %s: %s car data", circuit, missingCar ? "missing" : "unreadable");
		put(c, "! %s", missingCar ? "Choose another car in Garage" : "Check the vehicle pack");
		if (menusPlayerVehicleRegionPath(menusSelectedVehicle(f), root, f->pack, "vehicle_export.txt", path, sizeof path))
			putPackPath(c, path);
		return;
	}
	if (reason == menusPackStatusBlocker(MENUS_PACK_UNREADABLE))
		put(c, "! %s: cannot read manifest", circuit);
	else if (reason == menusPackStatusBlocker(MENUS_PACK_INCOMPLETE))
		put(c, "! Reinstall circuit pack %s", circuit);
	else
		put(c, "! Install circuit pack %s", circuit);
	const MenusCircuit *entry = menusFindCircuit(f->pack, circuit);
	if (entry) {
		const char *dir = (entry->flags & MENUS_PACK_ROOT) ? "" : entry->dir;
		if (dir && ((entry->flags & MENUS_PACK_ROOT) || (*dir && dir[strlen(dir)-1] == '/')) &&
		    menusVehiclePath(f, root, dir, "manifest.txt", path, sizeof path))
			putPackPath(c, path);
	}
}

static const char *packStatusLabel(MenusPackStatus status)
{
	switch (status) {
	case MENUS_PACK_FOUND: return "ON SD";
	case MENUS_PACK_CHECKING: return "CHECKING";
	case MENUS_PACK_MISSING: return "NO PACK";
	case MENUS_PACK_INCOMPLETE: return "INCOMPLETE";
	case MENUS_PACK_VEHICLE_MISSING: return "NO CAR";
	case MENUS_PACK_VEHICLE_UNREADABLE: return "CAR DATA";
	default: return "SD ERROR";
	}
}

static void timeText(char *out, size_t n, int32_t ms)
{
	if (ms < 0 || ms >= MENUS_NO_TIME) snprintf(out, n, "--:--.---");
	else snprintf(out, n, "%d:%02d.%03d", (int)(ms / 60000), (int)(ms / 1000 % 60), (int)(ms % 1000));
}

static void previewCourse(const MenusFlow *f, MenusEventPreview *p, const MenusCircuit *course)
{
	const int index = (int)(course - f->pack->circuits);
	p->map = f->pack->maps[index];
	if (!p->map.metres) return;
	const bool metric = f->settings.metric;
	snprintf(p->distance, sizeof p->distance, "%.2f %s", p->map.metres / (metric ? 1000.0 : 1609.344),
	         metric ? "km" : "mi");
}

static bool areaPreview(const MenusFlow *f, MenusEventPreview *p)
{
	const int area = f->cursor;
	if (area < 0 || area >= f->areaCount || area >= MENUS_MAX_AREAS) return false;
	const bool attack = f->source == MENUS_SRC_TIMEATTACK;
	const int count = f->areaOpen[area], index = f->areaPreview[area];
	const char *name = menusAreaName(f, area);
	if (attack && !count) {
		snprintf(p->event, sizeof p->event, "TIME ATTACK");
		snprintf(p->course, sizeof p->course, "%s", name);
		snprintf(p->details, sizeof p->details, "Try Quick Race from Home");
		snprintf(p->goal, sizeof p->goal, "CIRCUITS");
		snprintf(p->value, sizeof p->value, "Locked");
		return true;
	}
	if (count <= 0 || index < 0 || index >= f->pack->circuitCount) return false;
	const MenusCircuit *c = &f->pack->circuits[index];
	previewCourse(f, p, c);
	snprintf(p->event, sizeof p->event, "%s    %s", attack ? "TIME ATTACK" : "QUICK RACE", name);
	snprintf(p->course, sizeof p->course, "%s", c->name && *c->name ? c->name : c->circuit);
	snprintf(p->details, sizeof p->details, "%s", c->circuit);
	snprintf(p->goal, sizeof p->goal, "%s", attack ? "OPEN" : "CIRCUITS");
	snprintf(p->value, sizeof p->value, "%d", count);
	return true;
}

static bool setupPreview(const MenusFlow *f, MenusEventPreview *p)
{
	const int index = f->selectedCircuit;
	if (f->source != MENUS_SRC_QUICK || index < 0 || index >= f->pack->circuitCount) return false;
	const MenusCircuit *c = &f->pack->circuits[index];
	const int opponents = menusQuickOppCount(f);
	char hour[12];
	mrTimeOfDayName(f->quickTimeOfDay, hour, sizeof hour);
	previewCourse(f, p, c);
	snprintf(p->event, sizeof p->event, "QUICK RACE    %s", c->circuit);
	snprintf(p->course, sizeof p->course, "%s", c->name && *c->name ? c->name : c->circuit);
	snprintf(p->details, sizeof p->details, "%s    %s", hour, mrWeatherName(f->quickWeather));
	snprintf(p->goal, sizeof p->goal, "%s", f->quickLaps == 1 ? "LAP" : "LAPS");
	snprintf(p->value, sizeof p->value, "%d", f->quickLaps);
	if (opponents == 1 && f->quickHandicapSec)
		snprintf(p->record, sizeof p->record, "1 rival    Head start %+d s", f->quickHandicapSec);
	else if (opponents)
		snprintf(p->record, sizeof p->record, "%d %s", opponents, opponents == 1 ? "rival" : "rivals");
	else snprintf(p->record, sizeof p->record, "Solo");
	return true;
}

static bool circuitPreview(const MenusFlow *f, MenusEventPreview *p)
{
	if (f->cursor < 0 || f->cursor >= f->circuitCount || f->cursor >= MENUS_MAX_CIRCUITS) return false;
	const int index = f->circuitList[f->cursor];
	if (index < 0 || index >= f->pack->circuitCount) return false;
	const MenusCircuit *c = &f->pack->circuits[index];
	const bool attack = f->source == MENUS_SRC_TIMEATTACK;
	previewCourse(f, p, c);
	snprintf(p->event, sizeof p->event, "%02d / %02d    %s", f->cursor + 1, f->circuitCount,
	         attack ? "TIME ATTACK" : "QUICK RACE");
	snprintf(p->course, sizeof p->course, "%s", c->name && *c->name ? c->name : c->circuit);
	snprintf(p->details, sizeof p->details, "%s", c->circuit);
	if (attack) {
		const int32_t best = f->timeAttackBestMs[index];
		if (best > 0 && best < MENUS_NO_TIME) {
			snprintf(p->goal, sizeof p->goal, "%s", best == f->timeAttackSavedMs[index] ? "SAVED BEST" : "SESSION BEST");
			timeText(p->value, sizeof p->value, best);
		} else {
			snprintf(p->goal, sizeof p->goal, "BEST LAP");
			snprintf(p->value, sizeof p->value, "No time");
		}
		if (f->timeAttackRecordMs[index] > 0 && f->timeAttackRecordMs[index] < MENUS_NO_TIME) {
			char time[16];
			timeText(time, sizeof time, f->timeAttackRecordMs[index]);
			snprintf(p->record, sizeof p->record, "Record  %s", time);
		}
	} else {
		snprintf(p->goal, sizeof p->goal, "%s", f->quickLaps == 1 ? "LAP" : "LAPS");
		snprintf(p->value, sizeof p->value, "%d", f->quickLaps);
	}
	return true;
}

static bool trialPreview(const MenusFlow *f, MenusEventPreview *p)
{
	const MenusPack *pack = f->pack;
	const MenusTrials *t = &f->trials;
	const MenusCircuit *course;
	const char *id;
	int32_t best;
	if (f->state == MENUS_SPEED_CITY) {
		if ((unsigned)f->cursor >= MENUS_SPEED_EVENTS) return false;
		int race = pack->speedEvent[f->cursor].race;
		course = menusFindCircuit(pack, pack->events[race].circuits[0]);
		if (!course) return false;
		id = pack->cars[pack->speedCar[t->speedCar].car].ident;
		const MenusSpeedRecord *r = &t->speed[f->cursor];
		best = r->best;
		snprintf(p->event, sizeof p->event, "SPEED CHALLENGE");
		snprintf(p->details, sizeof p->details, "%s    %s", course->circuit, id);
		if (r->record) {
			char time[16];
			timeText(time, sizeof time, r->record);
			snprintf(p->record, sizeof p->record, "Record  %s  %.12s", time, r->driver);
		}
	} else {
		bool create = f->state == MENUS_TRIAL_CREATE;
		if (!create && (!t->preview.vehicle || f->cursor >= t->count)) return false;
		int i = create ? t->circuit : t->preview.circuit;
		if (i < 0 || i >= pack->circuitCount) return false;
		int car = create && (unsigned)t->slot < SAVES_GARAGE_SLOTS ?
		          f->profile.garageCar[t->slot] : t->preview.car.carIdent;
		if (car < 0 || car >= pack->carCount) return false;
		id = pack->cars[car].ident;
		course = &pack->circuits[i];
		best = f->timeAttackSavedMs[i];
		snprintf(p->event, sizeof p->event, "TIME TRIAL    %.3s", create ? t->name : t->files[f->cursor]);
		snprintf(p->details, sizeof p->details, "%s    %s", id, mrWeatherName(create ? t->weather : t->preview.weather));
	}
	previewCourse(f, p, course);
	snprintf(p->course, sizeof p->course, "%s", course->name && *course->name ? course->name : course->circuit);
	snprintf(p->goal, sizeof p->goal, "YOUR BEST");
	timeText(p->value, sizeof p->value, best > 0 ? best : -1);
	return true;
}

void menusViewLoadingTitle(const MenusFlow *f, char *out, int size)
{
	if (!out || size <= 0) return;
	const MenusLaunch *l = &f->launch;
	const char *name;
	if (l->watchDemo) name = l->exhibition ? "Exhibition" : "Watch Demo";
	else if (l->freeDrive) name = l->source == MENUS_SRC_CHAPTER ? "Practice" : "Free Drive";
	else if (l->trialKind == MENUS_TRIAL_SPEED) name = "Speed Challenge";
	else if (l->trialKind == MENUS_TRIAL_FILE) name = "Time Trial";
	else if (l->source == MENUS_SRC_TIMEATTACK) name = l->ghostAttack ? "Ghost Attack" : "Time Attack";
	else if (l->source == MENUS_SRC_QUICK) {
		const char *laps = l->laps == 1 ? "lap" : "laps";
		if (l->quickOppCount > 0)
			snprintf(out, size, "Quick Race   %d %s   %d cars", l->laps, laps, l->quickOppCount + 1);
		else snprintf(out, size, "Quick Race   %d %s   Solo", l->laps, laps);
		return;
	} else {
		name = menusModeName(f->pack, l->mode);
		if (l->circuitCount > 1) {
			snprintf(out, size, "%s   %u / %u", name, l->circuitIndex + 1, l->circuitCount);
			return;
		}
	}
	snprintf(out, size, "%s", name);
}

bool menusViewEventPreview(const MenusFlow *f, MenusEventPreview *p)
{
	if (!p || !f || !f->pack) return false;
	memset(p, 0, sizeof *p);
	if (f->state == MENUS_TRIAL_CREATE || f->state == MENUS_TRIAL_SELECT || f->state == MENUS_SPEED_CITY)
		return trialPreview(f, p);
	if (f->state == MENUS_CITY) return areaPreview(f, p);
	if (f->state == MENUS_PRERACE) return setupPreview(f, p);
	if (f->state == MENUS_CIRCUITS) return circuitPreview(f, p);
	if (f->state != MENUS_EVENTS || f->cursor < 0 || f->cursor >= f->eventCount)
		return false;
	const int race = f->eventList[f->cursor];
	if (race < 0 || race >= f->pack->eventCount) return false;
	const MenusEvent *e = &f->pack->events[race];
	if (e->circuitCount < 1 || !e->circuits[0]) return false;
	const char *id = e->circuits[0];
	const MenusCircuit *course = menusFindCircuit(f->pack, id);
	if (course) previewCourse(f, p, course);
	const char *name = course && course->name && *course->name ? course->name : id;
	snprintf(p->event, sizeof p->event, "%02d / %02d    %s", f->cursor + 1, f->eventCount, menusModeName(f->pack, e->mode));
	snprintf(p->course, sizeof p->course, "%s", name);
	if (e->circuitCount > 1) snprintf(p->details, sizeof p->details, "First  %s    %d circuits", id, e->circuitCount);
	else if (e->laps > 0) snprintf(p->details, sizeof p->details, "%s    %d %s", id, e->laps, e->laps == 1 ? "lap" : "laps");
	else snprintf(p->details, sizeof p->details, "%s", id);

	const MenusEventTimes t = menusEventTimes(f, race);
	if (t.timedRunLimitMs > 0 || t.hotlapTargetMs > 0) {
		const bool timed = t.timedRunLimitMs > 0;
		snprintf(p->goal, sizeof p->goal, "%s", timed ? "TIME LIMIT" : "TARGET");
		timeText(p->value, sizeof p->value, timed ? t.timedRunLimitMs : t.hotlapTargetMs);
	} else if (e->hasRules && e->opponents > 0) {
		snprintf(p->goal, sizeof p->goal, "%s", e->opponents == 1 ? "OPPONENT" : "OPPONENTS");
		snprintf(p->value, sizeof p->value, "%u", (unsigned)e->opponents);
	} else {
		snprintf(p->goal, sizeof p->goal, "CHAPTER");
		snprintf(p->value, sizeof p->value, "%d", f->chapter + 1);
	}
	const int32_t lap = f->profile.bestMs[race];
	const int32_t best = lap > 0 && lap < MENUS_NO_TIME ? lap : f->profile.savedHotlapMs[race];
	if (best > 0 && best < MENUS_NO_TIME) {
		char time[16];
		timeText(time, sizeof time, best);
		snprintf(p->record, sizeof p->record, "Best  %s", time);
	} else if (f->profile.recordScoreKnown[race])
		snprintf(p->record, sizeof p->record, "%.0f Kudos", f->profile.raceKudos[race]);
	else snprintf(p->record, sizeof p->record, "No record");
	return true;
}

static void putRaceTimes(Ctx *c, const MenusRaceResult *r)
{
	char total[16], best[16];
	timeText(total, sizeof total, r->finished && !r->timedOut && r->totalMs > 0 ? r->totalMs : -1);
	timeText(best, sizeof best, !r->abandoned && r->bestLapMs > 0 ? r->bestLapMs : -1);
	put(c, " Time %s  Best lap %s", total, best);
}

void menusViewSavingResult(const MenusFlow *f, MenusViewLines out)
{
	memset(out, 0, sizeof(MenusViewLines));
	Ctx c = {(MenusViewLines *)out, 0, NULL, NULL};
	put(&c, "%s", L(f, "RESULT_RACE_RECORDS", "Result"));
	putRaceTimes(&c, &f->result);
	put(&c, "Saving result...");
}

/* Scroll window so the cursor stays visible in `rows` list rows. */
static int windowStart(int cursor, int count, int rows)
{
	if (count <= rows || cursor < rows / 2) return 0;
	int s = cursor - rows / 2;
	return s + rows > count ? count - rows : s;
}

static void putTimeAttackBest(Ctx *c, const MenusFlow *f)
{
	if (f->launch.trialKind == MENUS_TRIAL_SPEED) {
		const MenusSpeedRecord *row = &f->trials.speed[f->launch.speedCity];
		char time[16];
		timeText(time, sizeof time, row->best ? row->best : -1);
		put(c, " Speed Challenge  %s", time);
		return;
	}
	int circuit = f->selectedCircuit;
	if (!f->pack || circuit < 0 || circuit >= f->pack->circuitCount) return;
	int32_t best = f->timeAttackBestMs[circuit];
	if (best <= 0) return;
	char time[16];
	timeText(time, sizeof time, best);
	put(c, " %s %s", best == f->timeAttackSavedMs[circuit] ? "Saved best" : "Session best", time);
}

static const char *timeAttackRecordNotice(const MenusFlow *f, const MenusCircuit *circuit)
{
	if (!circuit || !circuit->timeAttackRecordEligible) return "No record slot for this circuit";
	if (f->timeAttackSaveMismatch) return "Saved laps use a different circuit pack";
	if (!f->saveEnabled) return "Record storage unavailable";
	return NULL;
}

static void renderPrerace(Ctx *c, const MenusFlow *f)
{
	char t[16];
	const bool adjustTimedRun = f->source == MENUS_SRC_CHAPTER && f->timedRunLimitMs > 0;
	const bool adjustHotlap = f->source == MENUS_SRC_CHAPTER && f->hotlapTargetMs > 0;
	const bool adjustHandicap = f->source == MENUS_SRC_CHAPTER && f->pack && f->selectedEvent >= 0 &&
	    f->pack->events[f->selectedEvent].mode == EVENT_ONE_ON_ONE;
	put(c, "%s", L(f, "PRE_INSTRUCTIONS", "Event"));
	if (f->source == MENUS_SRC_CHAPTER && f->selectedEvent >= 0 && f->pack) {
		const MenusEvent *e = &f->pack->events[f->selectedEvent];
		if (e->chapter >= 0 && e->chapter < f->pack->chapterCount)
			put(c, "%s %d: %s", "Chapter", e->chapter + 1, f->pack->chapters[e->chapter].name);
		else if (evcSelected(f, f->selectedEvent)) {
			put(c, "Win this car: %s", f->pack->cars[f->carChallengeCar].ident);
		}
		const bool timed = e->mode == EVENT_TIMED_RUN;
		int32_t target = adjustTimedRun ? f->timedRunLimitMs : adjustHotlap ? f->hotlapTargetMs : e->timeMs;
		timeText(t, sizeof t, target);
		if (adjustTimedRun || adjustHotlap) {
			put(c, "%s  %s %s", menusModeName(f->pack, e->mode),
			    timed ? "Limit" : L(f, "RESULT_TARGET", "Target"), t);
			if (e->circuitCount == 1)
				put(c, "%s  %s: %d", e->circuits[0], L(f, "PRE_LAPS", "Laps"), e->laps);
			else if (e->circuitCount > 1)
				put(c, "%d circuits  First: %s (%u laps)", e->circuitCount,
				    e->circuits[0], (unsigned)e->circuitLaps[0]);
		} else {
			put(c, "%s", menusModeName(f->pack, e->mode));
			int preview = e->circuitCount > 3 ? 2 : e->circuitCount;
			for (int i = 0; i < preview; i++) {
				const MenusCircuit *k = menusFindCircuit(f->pack, e->circuits[i]);
				if (e->circuitCount > 1 && e->circuitLaps[i])
					put(c, " %s (%u laps)", e->circuits[i], (unsigned)e->circuitLaps[i]);
				else put(c, " %s %s", e->circuits[i], k ? k->name : "");
			}
			if (preview < e->circuitCount) put(c, " +%d more circuits", e->circuitCount - preview);
			if (e->circuitCount == 1) put(c, "%s: %d", L(f, "PRE_LAPS", "Laps"), e->laps);
			if (adjustHandicap) put(c, "Handicap: %+d s", f->handicapSec);
			else if (f->requestValue > 0) {
				char want[32];
				evpText(e, !f->settings.metric, f->requestValue, want, sizeof want);
				put(c, "%s", want);
			} else if (e->mode != EVENT_STREET_RACE)
				put(c, "%s: %s", timed ? "Time limit" : L(f, "RESULT_TARGET", "Target"), e->timeMs >= 0 ? t : "-");
		}
		char best[16];
		int32_t lap = f->profile.bestMs[f->selectedEvent];
		int32_t saved = f->profile.savedHotlapMs[f->selectedEvent];
		bool savedOnly = lap >= MENUS_NO_TIME && saved > 0;
		timeText(best, sizeof best, savedOnly ? saved : lap);
		put(c, "%s: %s", savedOnly ? "Saved Hotlap time" : "Best", best);
		EvbRestriction bonus;
		if (evbRestriction(f, f->selectedEvent, &bonus)) {
			put(c, "Car Restriction: %s%s", bonus.car ? bonus.car : "None", bonus.carMet ? " (met)" : "");
			if (bonus.from == 0.0f && bonus.to == 0.0f) put(c, "Time Restriction: None (met)");
			else put(c, "Time Restriction: %.2f - %.2f%s", bonus.from, bonus.to, bonus.timeMet ? " (met)" : "");
		}
		if (e->chapter >= 0 && !evcSelected(f, f->selectedEvent)) {
			if (f->jokerArmed) put(c, "Joker: ARMED (2x win, -50 fail)");
			else if (menusCanPlayJoker(f)) put(c, "Jokers: %ld  (X: Play Joker)", (long)f->profile.jokers);
		}
	} else if (f->pack && f->selectedCircuit >= 0) {
		const MenusCircuit *k = &f->pack->circuits[f->selectedCircuit];
		put(c, "%s", f->source == MENUS_SRC_TIMEATTACK ? L(f, "HOME_TIMEATTACK", "Time attack")
		                                               : L(f, "HOME_QUICK", "Quick race"));
		put(c, " %s %s%s", k->circuit, k->name, k->caveat ? " (caveat)" : "");
		if (f->source == MENUS_SRC_TIMEATTACK) {
			putTimeAttackBest(c, f);
			if (f->timeAttackRecordMs[f->selectedCircuit] > 0) {
				timeText(t, sizeof t, f->timeAttackRecordMs[f->selectedCircuit]);
				put(c, " Record %s  %s", t, f->timeAttackRecordDriver[f->selectedCircuit]);
			}
			if (f->ghostAvailable && f->ghostBestMs > 0) {
				timeText(t, sizeof t, f->ghostBestMs);
				put(c, " Ghost  %s", t);
			}
			if (timeAttackRecordNotice(f, k)) put(c, " Session times only");
		}
	}
	const MenusVehicle *vehicle=menusSelectedVehicle(f);
	char vehicleLine[2 * MENUS_VIEW_COLS + 1];
	int vehicleLineLength = snprintf(vehicleLine, sizeof vehicleLine, "%s / %s",
		vehicle ? vehicle->label : baseVehicleLabel(f->pack, "Pack vehicle"),
		f->settings.manual ? "Manual selected" : "Auto selected");
	putWrapped(c, " ", vehicleLine, 3);
	if (!adjustTimedRun && !adjustHotlap && vehicleLineLength < MENUS_CONSOLE_COLS) put(c, "");
	int race = f->source == MENUS_SRC_CHAPTER ? f->selectedEvent : -1;
	const char *blockedCircuit;
	const char *why = menusEventBlockerDetail(f, race, c->probe, c->probeUser, &blockedCircuit);
	const char *startLabel = (f->source == MENUS_SRC_CHAPTER && evcSelected(f, f->selectedEvent) &&
	                          menusCheatActive(f, "CHALL")) ? "Skip Car Challenge (CHALL)"
	                                                        : L(f, "PRE_START_RACE", "Start race");
	item(c, f, MENUS_PRERACE_START, !why, "%s", startLabel);
	item(c, f, MENUS_PRERACE_BACK, true, "%s", L(f, "BACK", "Back"));
	if (f->source == MENUS_SRC_QUICK) {
		item(c, f, MENUS_PRERACE_FREE_DRIVE, !why, "Free Drive  (X)");
		item(c, f, MENUS_PRERACE_QUICK_LAPS, true, "%s  %d", L(f, "PRE_LAPS", "Laps"), f->quickLaps);
		char hour[12];
		mrTimeOfDayName(f->quickTimeOfDay, hour, sizeof hour);
		item(c, f, MENUS_PRERACE_QUICK_TIME, true, "Time of day  %s", hour);
		item(c, f, MENUS_PRERACE_QUICK_WEATHER, true, "%s  %s", L(f, "PRE_WEATHER", "Weather"),
		     mrWeatherName(f->quickWeather));
		for (int s = 0; s < 5; s++) {
			int cid = f->quickOppCar[s];
			const char *carName = (cid >= 0 && f->pack && cid < f->pack->carCount) ? f->pack->cars[cid].ident : "-";
			item(c, f, MENUS_PRERACE_QUICK_OPP1 + s, true, "Opponent %d  %s", s + 1, carName);
		}
		const int oppCount = menusQuickOppCount(f);
		if (oppCount == 1)
			item(c, f, MENUS_PRERACE_QUICK_HANDICAP, true, "Head start  %+d s", f->quickHandicapSec);
		else
			item(c, f, MENUS_PRERACE_QUICK_HANDICAP, false, "Head start  (1 opp only)");
		item(c, f, MENUS_PRERACE_QUICK_DEMO, !why && oppCount >= 1, "Watch Demo");
	} else if (f->source == MENUS_SRC_TIMEATTACK) {
		item(c, f, MENUS_PRERACE_TA_GHOST, true, "Ghost Attack  %s", f->ghostEnabled ? "On" : "Off");
		item(c, f, MENUS_PRERACE_TA_STYLE, true, "Ghost style  %s", f->ghostSolid ? "Solid" : "Ghostly");
	}
	EvpChoice want;
	if (f->source == MENUS_SRC_CHAPTER && evcSelected(f, f->selectedEvent)) {
		item(c, f, MENUS_PRERACE_LIMIT_DOWN, true, "Previous colour");
		item(c, f, MENUS_PRERACE_LIMIT_UP, true, "Next colour");
	} else if (f->source == MENUS_SRC_CHAPTER && f->requestValue > 0 && f->pack &&
	           evpChoice(&f->pack->events[f->selectedEvent], !f->settings.metric, 0, 0, &want)) {
		item(c, f, MENUS_PRERACE_LIMIT_DOWN, f->requestValue - want.step >= want.low,
		     want.step > 1 ? "Ask for 1 s less" : "Ask for 1 less");
		item(c, f, MENUS_PRERACE_LIMIT_UP, f->requestValue + want.step <= want.high,
		     want.step > 1 ? "Ask for 1 s more" : "Ask for 1 more");
	} else if (adjustHandicap) {
		item(c, f, MENUS_PRERACE_LIMIT_DOWN, f->handicapSec > -60, "Opponent starts 1 s later");
		item(c, f, MENUS_PRERACE_LIMIT_UP, f->handicapSec < 60, "You start 1 s later");
	} else if (adjustTimedRun) {
		item(c, f, MENUS_PRERACE_LIMIT_DOWN, f->timedRunLimitMs > 1000, "Reduce time limit by 1 s");
		item(c, f, MENUS_PRERACE_LIMIT_UP, f->timedRunLimitMs < f->timedRunDefaultMs, "Increase time limit by 1 s");
	} else if (adjustHotlap) {
		item(c, f, MENUS_PRERACE_LIMIT_DOWN, f->hotlapTargetMs > 1000, "Reduce target by 0.1 s");
		item(c, f, MENUS_PRERACE_LIMIT_UP, f->hotlapTargetMs < f->hotlapDefaultMs, "Increase target by 0.1 s");
	}
	if (f->source == MENUS_SRC_CHAPTER)
		item(c, f, menusPracticeItem(f), f->pack->events[f->selectedEvent].circuitCount > 1 ||
		     !menusPracticeBlocker(f, 0, c->probe, c->probeUser), "Practice");
	const char *notice = f->message;
	if (notice == menusPackStatusBlocker(MENUS_PACK_MISSING) ||
	    notice == menusPackStatusBlocker(MENUS_PACK_UNREADABLE) ||
	    notice == menusPackStatusBlocker(MENUS_PACK_INCOMPLETE) ||
	    notice == menusPackStatusBlocker(MENUS_PACK_VEHICLE_MISSING) ||
	    notice == menusPackStatusBlocker(MENUS_PACK_VEHICLE_UNREADABLE) ||
	    notice == menusPackStatusBlocker(MENUS_PACK_CHECKING)) notice = NULL;
	if (!notice && blockedCircuit) showBlockedCircuit(c, f, blockedCircuit, why);
	else if (notice || why) putWrapped(c, "! ", notice ? notice : why, MENUS_LOAD_NOTICE_ROWS);
}

int menusViewRender(const MenusFlow *f, MenusViewLines out)
{
	return menusViewRenderWithProbe(f, out, f->probe, f->probeUser);
}

int menusViewRenderWithProbe(const MenusFlow *f, MenusViewLines out, MenusPackProbe probe, void *user)
{
	memset(out, 0, sizeof(MenusViewLines));
	Ctx c = {(MenusViewLines *)out, 0, probe, user};
	const MenusPack *p = f->pack;
	char t1[16];
	switch (f->state) {
	case MENUS_BOOT:
		put(&c, "Loading...");
		break;
	case MENUS_SPLASH: {
		const MenusSplashInfo *sp = menusSplashInfo(f->splashIndex);
		put(&c, "Intro");
		if (sp->caption && *sp->caption) put(&c, " %s", sp->caption);
		item(&c, f, 0, true, "Skip intro  (START)");
		break;
	}
	case MENUS_TITLE:
		put(&c, "%s", L(f, "TITLE_METRO", "Title"));
		put(&c, "");
		item(&c, f, 0, true, "%s", L(f, "TITLE_PRESS_START", "Start"));
		put(&c, "");
		if (!p) put(&c, "frontend.msrfe missing: neutral labels");
		put(&c, "SELECT exit");
		break;
	case MENUS_ATTRACT: {
		if (p && p->demoCount) {
			const MenusDemo *d = &p->demos[f->demoIndex % p->demoCount];
			put(&c, "Demo preview");
			put(&c, " %s", d->name);
			put(&c, " %s (%ds)", d->circuit, d->timeoutSec > 0 ? d->timeoutSec : 90);
			if (f->attractReturn == MENUS_OPTIONS) {
				put(&c, " LEFT/RIGHT: change demo");
				put(&c, "");
				const MenusCircuit *k = menusFindCircuit(p, d->circuit);
				const char *why = k ? menusPackStatusBlocker(menusCircuitPackStatus(k, probe, user, NULL))
				                    : "Circuit unavailable";
				item(&c, f, 0, !why, "Watch Demo");
				item(&c, f, 1, true, "%s", L(f, "BACK", "Back"));
				break;
			}
		} else put(&c, "Demo unavailable");
		put(&c, "");
		item(&c, f, 0, true, "%s", L(f, "BACK", "Back"));
		break;
	}
	case MENUS_MODE:
		put(&c, "%s", L(f, "TITLE_MODE_SELECT", "Mode"));
		item(&c, f, 0, true, "%s", L(f, "TITLE_SINGLE", "One player"));
		item(&c, f, 1, false, "%s", L(f, "TITLE_MULTI", "Several players"));
		break;
	case MENUS_HOME: {
		static const char *ids[MENUS_HOME_COUNT] = {"HOME_GARAGE", "HOME_STREET", "HOME_TIMEATTACK", "HOME_QUICK",
			"HOME_INTERNET", "HOME_SAVE", "HOME_OPTIONS", "HOME_QUIT"};
		static const char *fb[MENUS_HOME_COUNT] = {"Garage", "Career", "Time trial", "Quick race", "Online",
			"Save", "Options", "Quit"};
		put(&c, "Kudos %.0f   Chapter %d", f->profile.kudos, f->profile.highestChapter + 1);
		for (int i = 0; i < MENUS_HOME_COUNT; i++)
			item(&c, f, i, menusHomeEnabled(f, (MenusHomeItem)i), "%s", L(f, ids[i], fb[i]));
		put(&c, "");
		uint32_t help[MENUS_HOME_COUNT] = {HELP_GARAGE, HELP_STREET, HELP_TIMEATTACK, HELP_QUICK, HELP_INTERNET_U,
			HELP_SAVE, HELP_OPTIONS, HELP_QUIT};
		uint32_t h = help[f->cursor];
		if (f->profile.garageSlot == -1 &&
		    (f->cursor == MENUS_HOME_STREET || f->cursor == MENUS_HOME_TIMEATTACK || f->cursor == MENUS_HOME_QUICK))
			h = HELP_NEED_CAR;
		if (f->cursor == MENUS_HOME_INTERNET && menusHomeEnabled(f, MENUS_HOME_INTERNET))
			put(&c, " Speed Challenge and local time trials");
		else putHelpRecord(&c, p, h, 8);
		if (!p) put(&c, "frontend.msrfe missing");
		break;
	}
	case MENUS_GARAGE: {
		put(&c, "%s", L(f, "HOME_GARAGE", "Garage"));
		if (p && p->carCount) {
			if (f->profile.ownedCount > 0 || f->profile.carsEarned > 0)
				put(&c, " Y: Car Challenge  X: Discard  SELECT: Exhibition (%d/%ld)", f->profile.ownedCount, (long)f->profile.garageUsable);
			else
				put(&c, " Y: Car Challenge  SELECT: Exhibition");
		}
		if (f->vehicleSelectionMissing) put(&c, " Saved car missing. Choose a car");
		const char *baseName = baseVehicleLabel(p, "Car supplied by the circuit pack");
		int count=1+(p ? p->vehicleCount : 0);
		if (count==1) {
			putWrapped(&c, " ", baseName, 3);
			item(&c, f, 0, true, "%s", L(f, "GARAGE_DRIVE", "Use this car"));
			break;
		}
		/* Keep enough items on either side of the cursor for the touch
		 * layout to show its scroll arrows throughout the full roster. */
		const int rows=24;
		int first=windowStart(f->cursor,count,rows);
		put(&c," %d / %d",f->cursor+1,count);
		const char *focused = f->cursor > 0 && f->cursor < count ?
			p->vehicles[f->cursor-1].label : baseName;
		if (strlen(focused) > MENUS_CONSOLE_COLS - 4)
			putWrapped(&c, " ", focused, 3);
		const bool enforce = (f->profile.ownedCount > 0 || f->profile.carsEarned > 0) && p && p->carCount > 0;
		for (int i=first;i<count && i<first+rows;i++) {
			const char *name=i ? p->vehicles[i-1].label : baseName;
			const bool owned = !enforce || menusGarageOwnedSlot(f, i) >= 0;
			item(&c,f,i,owned,"%s%s",i==f->vehicleChoice ? "* " : "",name);
		}
		break;
	}
	case MENUS_CAR_CHALLENGE: {
		int cars[CAR_LIST_MAX];
		int n = evcCars(f, cars, CAR_LIST_MAX), rows = 24, first = windowStart(f->cursor, n, rows);
		put(&c, "Car Challenge: lap target");
		for (int i = first; i < n && i < first + rows; i++) {
			char line[64];
			evcLine(f, cars[i], line, sizeof line);
			item(&c, f, i, !evcBlocker(f, cars[i]), "%s", line);
		}
		break;
	}
	case MENUS_CAR_OPTIONS: {
		if (f->tintRow) {
			const CaoRow *row = &f->carRows[f->tintRow - 1];
			put(&c, "%s", row->label);
			for (int i = 0; i < row->choiceCount; i++) item(&c, f, i, true, "%s", row->choices[i].label);
			break;
		}
		put(&c, "Car options: %s", f->pack && f->carChallengeCar >= 0 && f->carChallengeCar < f->pack->carCount ?
		    f->pack->cars[f->carChallengeCar].ident : "");
		for (int i = 0; i < f->carRowCount; i++) {
			const CaoRow *row = &f->carRows[i];
			const char *shown = "";
			if (row->kind == CAO_ROW_REGISTRATION) shown = f->carRec.registration;
			else {
				const int value = caoRowValue(&f->carRec, row->kind);
				for (int k = 0; k < row->choiceCount; k++)
					if (row->choices[k].value == value || (k == 0 && !*shown)) shown = row->choices[k].label;
			}
			if (row->kind == CAO_ROW_CONTINUE) item(&c, f, i, true, "%s", row->label);
			else item(&c, f, i, true, "%s: %s", row->label, shown);
		}
		break;
	}
	case MENUS_WELCOME:
		put(&c, "%s", L(f, "STREET_WELCOME", "Welcome"));
		putHelpRecord(&c, p, HELP_STREET, 8);
		put(&c, "");
		item(&c, f, MENUS_WELCOME_CONTINUE, true, "Continue");
		item(&c, f, MENUS_WELCOME_BACK, true, "%s", L(f, "BACK", "Back"));
		break;
	case MENUS_CHAPTERS: {
		put(&c, "Kudos %.0f", f->profile.kudos);
		int n = p ? p->chapterCount : 0, rows = 24, s = windowStart(f->cursor, n, rows);
		const char *fmt = L(f, "CHAPTER_FMT", "Chapter %d");
		const char *pc = strchr(fmt, '%');      /* pack text used as a format: exactly one %d */
		if (!pc || pc[1] != 'd' || strchr(pc + 2, '%')) fmt = "Chapter %d";
		for (int i = s; i < n && i < s + rows; i++) {
			char head[24];
			snprintf(head, sizeof head, fmt, i + 1);
			item(&c, f, i, menusChapterEnabled(f, i), "%s %s %.0f", head, p->chapters[i].name, p->chapters[i].cumBase);
		}
		break;
	}
	case MENUS_EVENTS: {
		const MenusChapter *ch = &p->chapters[f->chapter];
		put(&c, "%d %s  Kudos %.0f", f->chapter + 1, ch->name, f->profile.kudos);
		const char *blockedCircuit = NULL, *reason = NULL;
		if (f->cursor >= 0 && f->cursor < f->eventCount)
			reason = menusEventBlockerDetail(f, f->eventList[f->cursor], probe, user, &blockedCircuit);
		int rows = blockedCircuit ? MENUS_VIEW_ROWS - 2 - MENUS_PACK_NOTICE_ROWS : 24;
		int s = windowStart(f->cursor, f->eventCount, rows);
		for (int i = s; i < f->eventCount && i < s + rows; i++) {
			const MenusEvent *e = &p->events[f->eventList[i]];
			const bool open = menusEventAvailable(f, e->index);
			const char *status = "LOCKED";
			if (open) {
				status = "UNAVAILABLE";
				if (!menusChapterRulesBlocker(e)) {
					const MenusCircuit *k = menusFindCircuit(p, e->circuits[0]);
					status = k ? packStatusLabel(menusCircuitPackStatus(k, probe, user, NULL)) : "NO ROUTE";
					if (e->circuitCount > 1 && menusEventBlockerWithProbe(f, e->index, probe, user))
						status = "CHECK PACKS";
					else if (menusOpponentsBlocker(f, e->index)) status = "UNAVAILABLE";
				}
			}
			/* The tab marks a separate right-aligned cell on the touch screen.
			 * Keep the entire circuit ID. WESTMINSTER 29 alone needs 14 columns. */
			const char *id = e->circuitCount ? e->circuits[0] : "";
			if (!open && e->hasThreshold)
				item(&c, f, i, false, "%-9s %s\tLOCKED %.0f", menusModeName(p, e->mode), id, e->threshold);
			else
				item(&c, f, i, open, "%-9s %s\t%s", menusModeName(p, e->mode), id, status);
		}
		if (blockedCircuit) showBlockedCircuit(&c, f, blockedCircuit, reason);
		else if (reason) putWrapped(&c, "! ", reason, 2);
		break;
	}
	case MENUS_INTERNET:
		put(&c, "Internet");
		put(&c, "Offline events");
		item(&c, f, INTERNET_TRIALS, true, "Time Trials");
		item(&c, f, INTERNET_SPEED, true, "Speed Challenge");
		item(&c, f, INTERNET_CREATE, f->profile.ownedCount > 0 && f->saveEnabled, "Create Time Trial");
		item(&c, f, INTERNET_BROWSER, false, "Launch Browser");
		item(&c, f, INTERNET_BACK, true, "Back");
		if (f->cursor == INTERNET_SPEED) put(&c, " Choose a loan car and set a best lap");
		else if (f->cursor == INTERNET_TRIALS) put(&c, " Load a saved challenge from this SD");
		else if (f->cursor == INTERNET_CREATE && !f->profile.ownedCount) put(&c, " Win a car in Your Garage first");
		break;
	case MENUS_SPEED_CAR:
		put(&c, "Speed Challenge");
		put(&c, "Choose a loan car");
		for (int i = 0; i < MENUS_SPEED_CARS; i++)
			item(&c, f, i, true, "%s\t%s", p->cars[p->speedCar[i].car].ident, p->speedCar[i].paint);
		item(&c, f, MENUS_SPEED_CARS, true, "Back");
		put(&c, " No garage mileage or Kudos");
		break;
	case MENUS_SPEED_CITY:
		put(&c, "Speed Challenge");
		put(&c, "%s    Your best", p->cars[p->speedCar[f->trials.speedCar].car].ident);
		for (int i = 0; i < MENUS_SPEED_EVENTS; i++) {
			int race = p->speedEvent[i].race;
			const char *id = p->events[race].circuits[0];
			const MenusCircuit *course = menusFindCircuit(p, id);
			char time[16];
			int32_t best = f->trials.speed[i].best;
			timeText(time, sizeof time, best ? best : -1);
			item(&c, f, i, course != NULL, "%s\t%s", id, time);
		}
		item(&c, f, MENUS_SPEED_EVENTS, true, "Back");
		break;
	case MENUS_TRIAL_SELECT: {
		const MenusTrials *t = &f->trials;
		put(&c, "Select Time Trial");
		int first = windowStart(f->cursor, t->count + 1, 12);
		if (!t->count) put(&c, "No trials saved yet");
		for (int i = first; i < first + 12 && i <= t->count; i++) {
			if (i == t->count) item(&c, f, i, true, "Back");
			else item(&c, f, i, true, "Trial %s", t->files[i]);
		}
		if (t->truncated) put(&c, " First %d trials shown", MENUS_TRIAL_MAX);
		if (f->cursor < t->count && !t->preview.vehicle) put(&c, " Trial unavailable");
		break;
	}
	case MENUS_TRIAL_CREATE: {
		const MenusTrials *t = &f->trials;
		int idx = (unsigned)t->slot < SAVES_GARAGE_SLOTS ? f->profile.garageCar[t->slot] : -1;
		put(&c, "Create Time Trial");
		item(&c, f, TRIAL_CIRCUIT, true, "Circuit\t%s", t->circuit >= 0 ? p->circuits[t->circuit].circuit : "Select");
		item(&c, f, TRIAL_WEATHER, true, "Weather\t%s", mrWeatherName(t->weather));
		item(&c, f, TRIAL_CAR, true, "Change car\t%s", idx >= 0 && idx < p->carCount ? p->cars[idx].ident : "None");
		item(&c, f, TRIAL_NAME, true, "Trial name\t%s", t->name);
		item(&c, f, TRIAL_SAVE, t->circuit >= 0, "Save Trial");
		item(&c, f, TRIAL_BACK, true, "Back");
		if (f->cursor == TRIAL_NAME) {
			put(&c, " L/R letter %d   Left/Right edit", t->letter + 1);
			put(&c, " A picks the next free name");
		}
		break;
	}
	case MENUS_CITY:
		put(&c, "%s", L(f, "EVENT_WHERE", "Where?"));
		put(&c, "%s", L(f, "EVENT_CITY", "Areas"));
		for (int i = 0; i < f->areaCount; i++) {
			if (f->source != MENUS_SRC_TIMEATTACK) item(&c, f, i, true, "%s", f->areaNames[i]);
			else if (f->areaOpen[i]) item(&c, f, i, true, "%s   %d open", f->areaNames[i], f->areaOpen[i]);
			else item(&c, f, i, true, "%s   Locked", f->areaNames[i]);
		}
		break;
	case MENUS_CIRCUITS: {
		put(&c, "%s: %s", L(f, "EVENT_CIRCUITS", "Circuits"), menusAreaName(f, f->area));
		if (!f->circuitCount && f->source == MENUS_SRC_TIMEATTACK) {
			int next = menusNextOpenArea(f);
			put(&c, "No circuits unlocked here yet.");
			if (next >= 0) item(&c, f, 0, true, "Show %s", menusAreaName(f, next));
			else put(&c, "Try Quick Race from Home.");
			break;
		}
		const MenusCircuit *selected = NULL;
		MenusPackStatus selectedStatus = MENUS_PACK_FOUND;
		if (f->cursor >= 0 && f->cursor < f->circuitCount) {
			selected = &p->circuits[f->circuitList[f->cursor]];
			selectedStatus = menusCircuitPackStatus(selected, probe, user, NULL);
		}
		bool showRepair = selected && !f->message && selectedStatus != MENUS_PACK_FOUND &&
		                  selectedStatus != MENUS_PACK_CHECKING;
		int rows = showRepair ? MENUS_VIEW_ROWS - 1 - MENUS_PACK_NOTICE_ROWS : 24;
		int s = windowStart(f->cursor, f->circuitCount, rows);
		for (int i = s; i < f->circuitCount && i < s + rows; i++) {
			const MenusCircuit *k = &p->circuits[f->circuitList[i]];
			MenusPackStatus status = i == f->cursor ? selectedStatus : menusCircuitPackStatus(k, probe, user, NULL);
			bool enabled = status == MENUS_PACK_FOUND || status == MENUS_PACK_CHECKING;
			const char *label = packStatusLabel(status);
			/* Keep pack status visible when the circuit name is clipped on a narrow screen. */
			put(&c, "%c%c%-8s  %s  %s", i == f->cursor ? '>' : ' ', enabled ? ' ' : '?',
			    label, k->circuit, k->name);
		}
		if (showRepair)
			showBlockedCircuit(&c, f, selected->circuit, menusPackStatusBlocker(selectedStatus));
		break;
	}
	case MENUS_PRERACE:
		renderPrerace(&c, f);
		break;
	case MENUS_PRACTICE_STAGES: {
		const MenusEvent *event = &p->events[f->selectedEvent];
		put(&c, "Choose a practice circuit");
		for (int i = 0; i < event->circuitCount; i++)
			item(&c, f, i, !menusPracticeBlocker(f, i, probe, user), "%d. %s", i + 1, event->circuits[i]);
		item(&c, f, event->circuitCount, true, "%s", L(f, "BACK", "Back"));
		break;
	}
	case MENUS_RACE:
		put(&c, "Racing: %s", f->launch.circuit ? f->launch.circuit : "");
		put(&c, "START pause");
		break;
	case MENUS_PAUSE: {
		const MenusCircuit *circuit = menusFindCircuit(p, f->launch.circuit);
		const char *name = circuit && circuit->name && circuit->name[0] ? circuit->name : f->launch.circuit;
		put(&c, "%s", L(f, "PAUSE_TITLE", "Paused"));
		if (name) put(&c, " %s", name);
		put(&c, "");
		const bool practice = f->launch.freeDrive && f->launch.source == MENUS_SRC_CHAPTER;
		const char *resume = L(f, "PAUSE_RESUME", "Resume race");
		if (!strcmp(resume, "EXIT") || !strcmp(resume, "Exit")) resume = "Resume race";
		item(&c, f, MENUS_PAUSE_RESUME, true, "%s", practice ? "Resume practice" : f->launch.freeDrive ? "Resume driving" : resume);
		item(&c, f, MENUS_PAUSE_RESTART, true, "%s",
		     practice ? "Restart practice" : f->launch.freeDrive ? "Restart Free Drive" : L(f, "PAUSE_RESTART_RACE", "Restart race"));
		item(&c, f, MENUS_PAUSE_QUIT, true, "%s",
		     practice ? "Leave practice" : f->launch.freeDrive ? "Leave Free Drive" : L(f, "PAUSE_QUIT_RACE", "Quit race"));
		item(&c, f, MENUS_PAUSE_CAMERA, true, "Camera  %s", f->raceCameraName ? f->raceCameraName : "Behind");
		if (menusCheatActive(f, "ADJCAM")) {
			item(&c, f, MENUS_PAUSE_CAM_DIST, true, "Cam distance  %.1f", (double)f->adjCamDist);
			item(&c, f, MENUS_PAUSE_CAM_HEIGHT, true, "Cam height    %.1f", (double)f->adjCamHeight);
			item(&c, f, MENUS_PAUSE_CAM_RIGIDITY, true, "Cam rigidity  %.1f", (double)f->adjCamRigidity);
		}
		if (f->launch.ghostAttack)
			item(&c, f, menusPauseGhostItem(f), true, "Reset ghost car");
		put(&c, "");
		put(&c, "START or B to resume");
		break;
	}
	/* The profile pages when the original art cannot be drawn (menus_scr_profile.c draws them). */
	case MENUS_SAVE_SELECT:
		put(&c, "Single player game");
		item(&c, f, MENUS_SAVE_CELL, f->profileFile, "%s", f->profileFile ? "Saved game" : "No saved game");
		item(&c, f, MENUS_SAVE_LOAD, f->profileFile, "Load game");
		item(&c, f, MENUS_SAVE_CREATE, true, "New game");
		item(&c, f, MENUS_SAVE_BACK, true, "%s", L(f, "BACK", "Back"));
		break;
	case MENUS_PLAYER_DETAILS: {
		static const char *label[3] = {"First name", "Nickname", "Last name"};
		put(&c, "Player details");
		for (int i = 0; i < 3; i++) item(&c, f, i, true, "%s: %s", label[i], f->names[i]);
		item(&c, f, MENUS_DETAILS_CONTINUE, menusDetailsComplete(f), "Continue");
		break;
	}
	case MENUS_NAME_ENTRY: {
		const char key = menusKeyChar(f->cursor);
		put(&c, "Name: %s", f->nameEdit);
		if (key) put(&c, "Letter: %c", key);
		else put(&c, "Letter: %s", f->cursor == MENUS_KEY_SPC ? "space" : f->cursor == MENUS_KEY_DEL ? "delete" : "end");
		break;
	}
	case MENUS_FILE_SAVE: {
		static const char *label[MENUS_FILE_COUNT] = {"Save game", "Proceed without saving", "File manager", "Back"};
		put(&c, "File save");
		for (int i = 0; i < MENUS_FILE_COUNT; i++)
			if (menusFileSaveHas(f, i)) item(&c, f, i, i != MENUS_FILE_MANAGER, "%s", label[i]);
		break;
	}
	case MENUS_SAVING:
		put(&c, "Saving, please wait");
		break;
	case MENUS_ENDGAME:
		put(&c, "WELL DONE!");
		put(&c, "You have reached the Final Chapter!");
		put(&c, "");
		item(&c, f, 0, true, "Continue");
		break;
	case MENUS_CREDITS:
		put(&c, "Credits");
		for (int i = 0; i < f->creditsLineCount && i < 4; i++) put(&c, " %s", f->creditsLines[i]);
		break;
	case MENUS_CONFIRM: {
		char discardMsg[64];
		if (f->confirm == MENUS_CONFIRM_DISCARD_CAR) {
			if (f->discardLoss > 0.0f) snprintf(discardMsg, sizeof discardMsg, "Lose %.1f Kudos and discard car?", (double)f->discardLoss);
			else snprintf(discardMsg, sizeof discardMsg, "Discard this car?");
		}
		const char *q = f->confirm == MENUS_CONFIRM_KNOWN_AS ? "Use these names?"
		              : f->confirm == MENUS_CONFIRM_NO_SAVE ? "Continue without saving?"
		              : f->confirm == MENUS_CONFIRM_OVERWRITE ? "Overwrite the saved game?"
		              : f->confirm == MENUS_CONFIRM_JOKER ? "Play a Joker? (2x win, -50 fail)"
		              : f->confirm == MENUS_CONFIRM_DISCARD_CAR ? discardMsg
		              : f->confirm == MENUS_CONFIRM_QUIT_GAME ? L(f, "HOME_QUIT_GAME", "Quit?")
		              : f->confirm == MENUS_CONFIRM_ABANDON ? L(f, "PRE_ABANDON", "Leave this event?")
		              : f->launch.freeDrive && f->launch.source == MENUS_SRC_CHAPTER ? "Leave practice?"
		              : f->launch.freeDrive ? "Leave Free Drive?" : L(f, "PAUSE_QUIT_Q", "Quit race?");
		put(&c, "%s", q);
		item(&c, f, 0, true, "%s", L(f, "YES", "Yes"));
		item(&c, f, 1, true, "%s", L(f, "NO", "No"));
		break;
	}
	case MENUS_RESULTS: {
		const MenusRaceResult *r = &f->result;
		if (r->stageComplete) {
			put(&c, "Circuit %u/%u complete", f->launch.circuitIndex + 1, f->launch.circuitCount);
			put(&c, " %s", f->launch.circuit);
			putRaceTimes(&c, r);
			if (r->cars) put(&c, " Place %d/%d  Points %d", r->place, r->cars, r->points);
			else {
				timeText(t1, sizeof t1, r->objectiveMs);
				put(&c, " Time left %s", t1);
			}
			put(&c, "");
			item(&c, f, MENUS_RESULT_CONTINUE, true, "Next circuit");
			item(&c, f, MENUS_RESULT_RETRY, true, "Leave event");
			break;
		}
		bool series = f->launch.mode == EVENT_TIMED_RUN && f->launch.circuitCount > 1;
		put(&c, "%s", series ? "Timed Run results" : L(f, "RESULT_RACE_RECORDS", "Result"));
		if (series) {
			if (r->finished) put(&c, " All %u circuits complete", f->launch.circuitCount);
			else put(&c, " Circuit %u/%u  %s", f->launch.circuitIndex + 1, f->launch.circuitCount,
			         f->launch.circuit ? f->launch.circuit : "");
		} else put(&c, " %s", f->launch.circuit ? f->launch.circuit : "");
		/* High up: the touch screen drops the last information rows of a long result. */
		if (f->resultBonus && r->save != MENUS_RESULT_SAVE_FAILED) {
			if (f->resultBonusReward && f->resultBonusReward[0])
				put(&c, " Bonus earned: %s (%s)", f->resultBonus, f->resultBonusReward);
			else put(&c, " Bonus earned: %s", f->resultBonus);
		}
		if (r->abandoned) put(&c, " ABANDONED");
		else if (r->timedOut) put(&c, " Time limit expired");
		else if (!r->finished) put(&c, " %s", L(f, "RESULT_FAILED", "Not finished"));
		if (series) {
			if (!r->abandoned && r->totalMs > 0) {
				timeText(t1, sizeof t1, r->totalMs);
				put(&c, " Completed lap time %s", t1);
			}
		} else putRaceTimes(&c, r);
		if (f->launch.source == MENUS_SRC_TIMEATTACK) putTimeAttackBest(&c, f);
		if (!r->abandoned && f->launch.targetMs > 0 &&
		    (f->launch.mode == EVENT_HOTLAP || f->launch.mode == EVENT_TIMED_RUN)) {
			bool timed = f->launch.mode == EVENT_TIMED_RUN;
			int32_t requested = timed ? f->launch.timedRunLimitMs : f->launch.hotlapTargetMs;
			int32_t target = requested > 0 ? requested : f->launch.targetMs;
			timeText(t1, sizeof t1, target);
			const char *label = timed ? "Time limit" : L(f, "RESULT_TARGET", "Target");
			put(&c, " %s %s%s", label, t1, !r->objectiveKnown ? "" : r->objectiveMet ? " met" : " missed");
			if (r->objectiveKnown && (timed || r->objectiveAverage)) {
				timeText(t1, sizeof t1, r->objectiveMs);
				put(&c, " %s %s", timed ? "Time left" : "Average lap", t1);
			}
		}
		if (r->challengeTarget && !r->abandoned) {
			const char *met = !r->objectiveKnown ? "" : r->objectiveMet ? " - met" : " - missed";
			if (r->challengeType == CHALLENGE_LAP) {
				timeText(t1, sizeof t1, r->challengeValue ? r->challengeValue : r->challengeTarget);
				put(&c, " %s %s%s", r->challengeValue ? "Lapped in" : "Not lapped in", t1, met);
			} else put(&c, " %s %d of %d%s", r->challengeType == CHALLENGE_OVERTAKE ? "Overtakes" : "Speed",
			           r->challengeValue, r->challengeTarget, met);
		}
		if (r->placesUnknown && f->launch.mode == EVENT_CHALLENGE)
			put(&c, r->challengeType == CHALLENGE_OVERTAKE || r->challengeType == CHALLENGE_LAP ?
			        " No result: the opponents' progress could not be read" :
			        " No result: the car's speed could not be read");
		else if (r->placesUnknown) put(&c, " Places unknown: no result");
		else if (r->cars && !r->abandoned) {
			put(&c, " Place %d/%d%s", r->place, r->cars,
			    !r->objectiveKnown || f->launch.circuitCount > 1 ? "" : r->objectiveMet ? " - won" : " - lost");
			if (f->launch.circuitCount > 1) {
				if (r->pointsNeeded && r->objectiveKnown)
					put(&c, " Points %d/%d - Series %s", r->points, r->pointsNeeded, r->objectiveMet ? "won" : "lost");
				else if (r->pointsNeeded) put(&c, " Points %d/%d", r->points, r->pointsNeeded);
				else if (r->objectiveKnown) put(&c, " Series %s", r->objectiveMet ? "won" : "lost");
			} else if (r->placeNeeded) put(&c, " Needed place %d or better", r->placeNeeded);
		}
		if (r->rivalsEntered) {
			if (r->rivalFinishesKnown)
				put(&c, " Rival finishes confirmed: %u/%u", r->rivalsFinished, r->rivalsEntered);
			else put(&c, " Rival finish data unavailable");
		}
		if (r->scoreKnown) put(&c, " Race Kudos %+.1f%s", r->attemptKudos, f->launch.jokerActive ? " (Joker)" : "");
		else if (!r->abandoned && f->launch.raceIndex >= 0) put(&c, " Race Kudos unscored");
		if (f->launch.raceIndex >= 0) {
			const char *totalLabel = r->save == MENUS_RESULT_SAVE_FAILED ? "Session Kudos" :
			                         L(f, "RESULT_YOUR_KUDOS", "Total Kudos");
			put(&c, " %s %.1f", totalLabel, f->profile.kudos);
		}
		if (r->save != MENUS_RESULT_SAVE_FAILED) {
			if (f->resultNewRace) put(&c, " %s (%d)", L(f, "RESULT_NEW_RACE", "New event"), f->resultUnlocked);
			if (f->resultChapterDone) put(&c, " %s", L(f, "RESULT_CHAPTER_DONE", "Chapter complete"));
			if (f->resultUnlockedCar) putWrapped(&c, " Car group unlocked: ", f->resultUnlockedCar, 2);
		}
		if (r->save == MENUS_RESULT_SAVE_OK) {
			if (r->recordSaved && r->bestLapSaved) put(&c, " Race record and best lap saved");
			else if (r->recordSaved) put(&c, " Race record saved");
			else if (r->bestLapSaved) put(&c, " Best lap saved");
			else put(&c, " Profile saved");
		}
		else if (r->save == MENUS_RESULT_SAVE_UNCHANGED) put(&c, " Previous records kept");
		put(&c, "");
		item(&c, f, MENUS_RESULT_CONTINUE, true, "Continue");
		item(&c, f, MENUS_RESULT_RETRY, true,
		     f->launch.mode == EVENT_CAR_CHALLENGE && !f->launch.freeDrive ? "Garage  (Y)" : "Retry  (Y)");
		if (!f->message) {
			if (r->save == MENUS_RESULT_SAVE_FAILED) put(&c, "! Profile save failed");
			else if (f->launch.source == MENUS_SRC_TIMEATTACK && !r->abandoned) {
				const MenusCircuit *circuit = menusFindCircuit(p, f->launch.circuit);
				const char *notice = timeAttackRecordNotice(f, circuit);
				if (notice) putWrapped(&c, "! ", notice, 2);
			}
		}
		break;
	}
	case MENUS_OPTIONS: {
		static const char *ids[MENUS_OPT_COUNT] = {"OPT_SETTINGS", "OPT_RECORDS", "OPT_DEMOS", "OPT_RADIO", "OPT_CHEATS", "BACK"};
		static const char *fb[MENUS_OPT_COUNT] = {"Settings", "Records", "Demos", "CD/Radio player", "Cheats", "Back"};
		put(&c, "%s", L(f, "HOME_OPTIONS", "Options"));
		for (int i = 0; i < MENUS_OPT_COUNT; i++) {
			int cheats[MENUS_MAX_CHEATS];
			bool available = (i != MENUS_OPT_RADIO || f->stereoAvailable) && (i != MENUS_OPT_CHEATS || menusCheatList(f, cheats)) &&
			                 (i != MENUS_OPT_DEMOS || (p && p->demoCount));
			const char *label = i == MENUS_OPT_DEMOS ? "Demo previews" : L(f, ids[i], fb[i]);
			item(&c, f, i, available, "%s", label);
		}
		put(&c, "");
		put(&c, " X  Controls");
		break;
	}
	case MENUS_CHEATS: {
		int cheats[MENUS_MAX_CHEATS];
		const int n = menusCheatList(f, cheats);
		put(&c, "%s", L(f, "OPT_CHEATS", "Cheat Modes"));
		for (int i = 0; i < n; i++) {
			const int cid = cheats[i];
			const char *code = p->cheats[cid];
			if (!menusCheatSupported(f, cid)) {
				item(&c, f, i, false, "%s  (not ported)", code);
			} else if (!strcmp(code, "TOD")) {
				char hour[12];
				mrTimeOfDayName(f->cheatHour, hour, sizeof hour);
				item(&c, f, i, true, "Time of day  %s", hour);
			} else {
				item(&c, f, i, true, "%-20.20s %s", menusCheatLabel(code), f->cheatOn[cid] ? "On" : "Off");
			}
		}
		item(&c, f, n, true, "%s", L(f, "BACK", "Back"));
		break;
	}
	case MENUS_RECORDS: {
		int bonusesEarned = 0;
		for (int b = 0; p && b < p->bonusCount && b < MENUS_MAX_BONUSES; b++)
			bonusesEarned += f->profile.bonusEarned[b] ? 1 : 0;
		if (f->recordBonusPage) put(&c, "Bonuses & Chapter Records");
		else put(&c, "%s", f->recordTimeAttack ? L(f, "REC_TIMEATTACK", "Time Attack Records")
		                                       : L(f, "REC_KUDOS", "Kudos Records"));
		if (f->recordCount) {
			const int pages = (f->recordCount + MENUS_RECORDS_PER_PAGE - 1) / MENUS_RECORDS_PER_PAGE;
			if (f->recordBonusPage) {
				put(&c, " Page %d/%d  Bonuses %d/%d", f->recordPage + 1, pages, bonusesEarned, p ? p->bonusCount : 0);
				if (f->profile.overallKudosRecord > 0.0f)
					put(&c, " Overall Record %.1f  %s", (double)f->profile.overallKudosRecord,
					    f->profile.overallKudosDriver[0] ? f->profile.overallKudosDriver : "-");
			} else if (f->recordTimeAttack) {
				put(&c, " Page %d/%d     Circuit bests", f->recordPage + 1, pages);
			} else {
				put(&c, " Page %d/%d     Total Kudos %.1f", f->recordPage + 1, pages, f->profile.kudos);
				if (f->profile.overallKudosRecord > 0.0f)
					put(&c, " Record %.1f  %s", (double)f->profile.overallKudosRecord,
					    f->profile.overallKudosDriver[0] ? f->profile.overallKudosDriver : "-");
			}
			item(&c, f, MENUS_RECORD_BACK, true, "%s", L(f, "BACK", "Back"));
			item(&c, f, MENUS_RECORD_PREV, f->recordPage > 0, "Previous page");
			item(&c, f, MENUS_RECORD_NEXT, f->recordPage + 1 < pages, "Next page");
			item(&c, f, MENUS_RECORD_SWITCH, true, "%s",
			     f->recordBonusPage ? L(f, "REC_KUDOS", "Kudos Records")
			                        : f->recordTimeAttack ? L(f, "REC_KUDOS", "Kudos Records")
			                                              : L(f, "REC_TIMEATTACK", "Time Attack Records"));
			for (int row = 0; row < MENUS_RECORDS_PER_PAGE; row++) {
				int index = f->recordPage * MENUS_RECORDS_PER_PAGE + row;
				if (index >= f->recordCount) break;
				int race = f->recordList[index];
				if (f->recordBonusPage) {
					if (race < MENUS_MAX_BONUSES && p && race < p->bonusCount) {
						const MenusBonus *b = &p->bonuses[race];
						const char *st = f->profile.bonusEarned[race] ? "OK" :
						                 (f->profile.bonusState[race] & 1u) ? ".." : "--";
						item(&c, f, MENUS_RECORD_FIRST_EVENT + row, true, "[%s] C%02d/%02d %-12.12s %s",
						     st, b->chapter1, b->race1, b->reward ? b->reward : "", b->name ? b->name : "");
					} else {
						int ch = race - MENUS_MAX_BONUSES;
						if (p && ch >= 0 && ch < p->chapterCount) {
							item(&c, f, MENUS_RECORD_FIRST_EVENT + row, true, "Ch%02d Rec %6.1f  %s",
							     ch + 1, (double)f->profile.chapterRecordKudos[ch],
							     f->profile.chapterRecordDriver[ch][0] ? f->profile.chapterRecordDriver[ch] : "-");
						}
					}
					continue;
				}
				if (f->recordTimeAttack) {
					timeText(t1, sizeof t1, f->timeAttackBestMs[race]);
					item(&c, f, MENUS_RECORD_FIRST_EVENT + row, true, "%-14.14s %s %s",
					     p->circuits[race].circuit, t1,
					     f->timeAttackBestMs[race] == f->timeAttackSavedMs[race] ? "Saved" : "Session");
					continue;
				}
				const MenusEvent *e = &p->events[race];
				int32_t time = f->profile.bestMs[race];
				if (time >= MENUS_NO_TIME) time = f->profile.savedHotlapMs[race];
				timeText(t1, sizeof t1, time > 0 ? time : -1);
				item(&c, f, MENUS_RECORD_FIRST_EVENT + row, true, "%-10.10s %-13.13s %s",
				     menusModeName(p, e->mode), e->circuitCount ? e->circuits[0] : "Event", t1);
			}
		} else {
			put(&c, "%s", f->recordBonusPage ? "No bonuses in this pack"
			                                 : f->recordTimeAttack ? "No Time Attack records yet"
			                                                       : "No race records yet");
			item(&c, f, MENUS_RECORD_BACK, true, "%s", L(f, "BACK", "Back"));
			item(&c, f, MENUS_RECORD_SWITCH, true, "%s",
			     f->recordBonusPage ? L(f, "REC_KUDOS", "Kudos Records")
			                        : f->recordTimeAttack ? L(f, "REC_KUDOS", "Kudos Records")
			                                              : L(f, "REC_TIMEATTACK", "Time Attack Records"));
		}
		if (p && (p->bonusCount > 0 || p->chapterCount > 0))
			put(&c, " X: %s", f->recordBonusPage ? "Race Records" : "Bonuses & Chapter Records");
		if (f->recordTimeAttack && !f->recordBonusPage && f->timeAttackSaveMismatch)
			put(&c, "Saved laps use a different circuit pack");
		break;
	}
	case MENUS_RECORD_DETAIL: {
		int race = f->selectedRecord;
		if (f->recordBonusPage) {
			if (p && race >= 0 && race < p->bonusCount) {
				const MenusBonus *b = &p->bonuses[race];
				put(&c, "%s", b->name ? b->name : "Bonus");
				put(&c, "Reward  %s", b->reward ? b->reward : "-");
				put(&c, "Chapter %d / Event %d", b->chapter1, b->race1);
				put(&c, "Target Kudos  %.0f", (double)b->kudos);
				const char *car = (b->car >= 0 && b->car < p->carCount) ? p->cars[b->car].ident : "Any car";
				put(&c, "Car  %s", car);
				if (b->timeStart10 == 0 && b->timeEnd10 == 0) put(&c, "Time  Any");
				else put(&c, "Time  %.2f - %.2f",
				         (double)((float)b->timeStart10 / 10.0f),
				         (double)((float)b->timeEnd10 / 10.0f));
				const char *st = f->profile.bonusEarned[race] ? "Earned" :
				                 (f->profile.bonusState[race] & 1u) ? "In progress" : "Locked";
				put(&c, "Status  %s", st);
			} else if (p && race >= MENUS_MAX_BONUSES && race - MENUS_MAX_BONUSES < p->chapterCount) {
				int ch = race - MENUS_MAX_BONUSES;
				const MenusChapter *mc = &p->chapters[ch];
				int passed = 0;
				for (int i = 0; i < mc->raceCount; i++)
					if ((f->profile.raceFlags[mc->firstRace + i] & 0x0cu) == 0x0cu) passed++;
				put(&c, "Chapter %d: %s", ch + 1, mc->name ? mc->name : "");
				put(&c, "Chapter Record  %.1f", (double)f->profile.chapterRecordKudos[ch]);
				if (f->profile.chapterRecordDriver[ch][0])
					put(&c, "Driven by  %s", f->profile.chapterRecordDriver[ch]);
				put(&c, "Events passed  %d/%d", passed, mc->raceCount);
			} else put(&c, "Record unavailable");
		} else if (f->recordTimeAttack) {
			put(&c, "%s", L(f, "REC_TIMEATTACK", "Time Attack Records"));
			if (p && race >= 0 && race < p->circuitCount) {
				const MenusCircuit *circuit = &p->circuits[race];
				if (circuit->name[0]) put(&c, "%s", circuit->name);
				put(&c, "%s", circuit->circuit);
				int32_t best = f->timeAttackBestMs[race];
				bool saved = best > 0 && best == f->timeAttackSavedMs[race];
				timeText(t1, sizeof t1, best > 0 ? best : -1);
				put(&c, "%s  %s", saved ? "Saved best" : "Session best", t1);
				if (f->timeAttackRecordMs[race] > 0) {
					timeText(t1, sizeof t1, f->timeAttackRecordMs[race]);
					put(&c, "Record  %s  %s", t1, f->timeAttackRecordDriver[race]);
				}
				if (saved && f->timeAttackSavedDriver[race][0])
					put(&c, "Driver  %s", f->timeAttackSavedDriver[race]);
				if (saved && f->timeAttackSavedSplits[race][0] > 0) {
					for (int i = 0; i < 2; i++) {
						timeText(t1, sizeof t1, f->timeAttackSavedSplits[race][i]);
						put(&c, "Split %d  %s", i + 1, t1);
					}
				}
			}
		} else if (p && race >= 0 && race < p->eventCount) {
			const MenusEvent *e = &p->events[race];
			const char *id = e->circuitCount ? e->circuits[0] : NULL;
			const MenusCircuit *circuit = menusFindCircuit(p, id);
			put(&c, "%s", circuit && circuit->name && circuit->name[0] ? circuit->name : id ? id : "Race record");
			put(&c, "%s", menusModeName(p, e->mode));
			if (e->chapter >= 0 && e->chapter < p->chapterCount)
				put(&c, "Chapter %d / Event %d", e->chapter + 1, race - p->chapters[e->chapter].firstRace + 1);
			int32_t time = f->profile.bestMs[race];
			int32_t saved = f->profile.savedHotlapMs[race];
			if (time > 0 && time < MENUS_NO_TIME) {
				timeText(t1, sizeof t1, time);
				put(&c, "Best lap  %s", t1);
			}
			if (saved > 0 && saved != time) {
				timeText(t1, sizeof t1, saved);
				put(&c, "Saved Hotlap time  %s", t1);
			}
			if ((time <= 0 || time >= MENUS_NO_TIME) && saved <= 0)
				put(&c, "Lap time unrecorded");
			const char *outcome = menusRecordOutcome(f, race);
			if (outcome) put(&c, "Outcome  %s", outcome);
			if (f->profile.recordScoreKnown[race]) put(&c, "Recorded Kudos  %+.1f", f->profile.raceKudos[race]);
			else put(&c, "Kudos unrecorded");
			if (f->profile.recordDriver[race][0])
				put(&c, "Driven by  %s", f->profile.recordDriver[race]);
			if (e->chapter >= 0 && e->chapter < p->chapterCount) {
				int r1 = race - p->chapters[e->chapter].firstRace + 1;
				for (int b = 0; b < p->bonusCount && b < MENUS_MAX_BONUSES; b++) {
					if (p->bonuses[b].chapter1 == e->chapter + 1 && p->bonuses[b].race1 == r1) {
						put(&c, "Bonus  %s (%s) %s", p->bonuses[b].reward ? p->bonuses[b].reward : "",
						    f->profile.bonusEarned[b] ? "Earned" : "Locked",
						    p->bonuses[b].name ? p->bonuses[b].name : "");
						break;
					}
				}
			}
		} else put(&c, "Race record unavailable");
		put(&c, "");
		item(&c, f, 0, true, "%s", L(f, "BACK", "Back"));
		break;
	}
	case MENUS_CONTROLS:
		put(&c, "%s", L(f, "OPT_CONTROLS", "Controls"));
		if (f->settings.controlLayout > 0 && f->settings.controlLayout <= 6) {
			static const char *const mapping[6][5] = {
				{"R", "L", "A", "B", "X"}, {"A", "B", "X", "R", "L"},
				{"R", "A", "L", "B", "X"}, {"A", "B", "X", "R", "L"},
				{"A", "L", "R", "B", "X"}, {"R", "L", "X", "B", "A"},
			};
			const char *const *keys = mapping[f->settings.controlLayout - 1];
			const bool digital = f->settings.controlLayout >= 4;
			put(&c, " %-16s Steer", digital ? "D-pad" : "Circle Pad");
			put(&c, " %s or ZR%*s Accelerate", keys[0], 10 - (int)strlen(keys[0]), "");
			put(&c, " %s or ZL%*s Brake", keys[1], 10 - (int)strlen(keys[1]), "");
			put(&c, " %-16s Handbrake", keys[2]);
			put(&c, " %-16s Change camera", digital ? "Pad Up/Down" : "D-pad Up/Down");
			put(&c, " Y                Look behind");
			put(&c, " C-stick          Look around");
			put(&c, " START            Pause");
			if (f->settings.manual) put(&c, " %s / %s           Shift up/down", keys[3], keys[4]);
			else put(&c, " Hold %-11s Reverse", keys[4]);
			item(&c, f, 0, true, "%s", L(f, "BACK", "Back"));
			break;
		}
		put(&c, " Circle Pad or D-pad    Steer");
		put(&c, " A or ZR                Accelerate");
		put(&c, " B or ZL                Brake");
		put(&c, " Y                      Handbrake");
		put(&c, " X                      Change camera");
		put(&c, " C-stick                Look around");
		put(&c, " START                  Pause");
		if (f->settings.manual) put(&c, " R / L                  Shift up/down");
		else put(&c, " Hold L                 Reverse");
		item(&c, f, 0, true, "%s", L(f, "BACK", "Back"));
		break;
	case MENUS_SETTINGS: {
		static const char *const kCamNames[6] = {"Last", "Bumper", "In-car", "Behind", "Chase", "Hover"};
		const int camIdx = menusSettingsDefaultCamera(&f->settingsDraft) + 1;
		put(&c, "%s", L(f, "OPT_SETTINGS", "Settings"));
		put(&c, "");
		item(&c, f, MENUS_SETTING_UNITS, true, "Speed units  %s", f->settingsDraft.metric ? "km/h" : "mph");
		item(&c, f, MENUS_SETTING_TRANSMISSION, true, "Transmission  %s",
		     f->settingsDraft.manual ? "Manual" : "Automatic");
		item(&c, f, MENUS_SETTING_ABS, true, "Anti-lock brakes  %s",
		     f->settingsDraft.absDisabled ? "Off" : "On");
		item(&c, f, MENUS_SETTING_SOUND, f->settingsSoundAvailable, "Sound  %s",
		     !f->settingsSoundAvailable ? "Unavailable" : f->settingsDraft.sound ? "On" : "Off");
		item(&c, f, MENUS_SETTING_SOUND_MODE, true, "Sound mode  %s",
		     f->settingsDraft.soundMono ? "Mono" : "Stereo");
		item(&c, f, MENUS_SETTING_MENU_MUSIC, true, "Menu music  %s",
		     f->settingsDraft.menuMusicOff ? "Off" : "On");
		item(&c, f, MENUS_SETTING_MAP, true, "In-game map  %s", f->settingsDraft.mapHidden ? "Off" : "On");
		item(&c, f, MENUS_SETTING_SCALE_MAP, true, "Scale map  %s", f->settingsDraft.scaleMap ? "On" : "Off");
		item(&c, f, MENUS_SETTING_CAMERA, true, "Default camera  %s",
		     kCamNames[camIdx >= 0 && camIdx < 6 ? camIdx : 3]);
		item(&c, f, MENUS_SETTING_MIRROR, true, "Rear mirror  %s", f->settingsDraft.mirror ? "On" : "Off");
		item(&c, f, MENUS_SETTING_MIRROR_DETAIL, f->settingsDraft.mirror, "Mirror detail  %s",
		     f->settingsDraft.mirrorLowDetail ? "Low" : "High");
		item(&c, f, MENUS_SETTING_FLYTHROUGH, true, "City flythrough  %s",
		     f->settingsDraft.flythroughOff ? "Off" : "On");
		item(&c, f, MENUS_SETTING_TYRE_SMOKE, true, "Tyre smoke  %s",
		     f->settingsDraft.tyreSmokeOff ? "Off" : "On");
		item(&c, f, MENUS_SETTING_MUSIC_VOLUME, true, "Music volume  %u/10", (unsigned)f->settingsDraft.musicVolume);
		item(&c, f, MENUS_SETTING_SFX_VOLUME, true, "Effects volume  %u/10", (unsigned)f->settingsDraft.sfxVolume);
		item(&c, f, MENUS_SETTING_ENGINE_VOLUME, true, "Engine volume  %u/10", (unsigned)f->settingsDraft.engineVolume);
		if (f->settingsDraft.controlLayout)
			item(&c, f, MENUS_SETTING_LAYOUT, true, "Controls  Classic %u", (unsigned)f->settingsDraft.controlLayout);
		else item(&c, f, MENUS_SETTING_LAYOUT, true, "Controls  3DS");
		{
			char tz[16];
			evbTimeZoneLabel(f->settingsDraft.homeTimeZone, tz, sizeof tz);
			item(&c, f, MENUS_SETTING_TIMEZONE, true, "Time zone  %s", tz);
		}
		item(&c, f, MENUS_SETTING_SAVE, true, "%s",
		     f->saveCatalogMismatch ? "Apply for this session" :
		     f->settingsSaveFailed && f->saveEnabled ? "Apply and retry save" : "Apply and save");
		item(&c, f, MENUS_SETTING_BACK, true, "%s", L(f, "BACK", "Back"));
		put(&c, "");
		put(&c, "%s", f->settingsSaveFailed ? "Last apply is active for this session" : "Back discards unapplied edits");
		break;
	}
	default:
		break;
	}
	const char *message = f->state == MENUS_PRERACE ? NULL : f->message;
	if (!message && (f->state == MENUS_HOME ||
	    (f->state == MENUS_SETTINGS && (f->saveCatalogMismatch || f->settingsSaveFailed))))
		message = f->saveNotice;
	if (message && (f->state == MENUS_SETTINGS || f->state == MENUS_HOME || f->state == MENUS_PRACTICE_STAGES)) {
		putWrapped(&c, "! ", message, f->state == MENUS_PRACTICE_STAGES ? MENUS_LOAD_NOTICE_ROWS : 2);
	} else if (message) {
		c.row = c.row < MENUS_VIEW_ROWS - 1 ? c.row : MENUS_VIEW_ROWS - 1;
		put(&c, "! %s", message);
	}
	if (f->soundNotice && (f->state == MENUS_SETTINGS || f->state == MENUS_HOME)) putWrapped(&c, "! ", f->soundNotice, 2);
	if (f->packNotice && f->state == MENUS_HOME) putWrapped(&c, "! ", f->packNotice, 2);
	int used = 0;
	for (int i = 0; i < MENUS_VIEW_ROWS; i++) used += out[i][0] != '\0';
	return used;
}
