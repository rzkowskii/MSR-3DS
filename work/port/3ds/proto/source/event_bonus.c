/* Bonus inputs and restriction display (event_bonus.h). */
#include "event_bonus.h"
#include "saves_bonus.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static bool g_homeGmtSet;
static int g_homeGmt;

void evbSetHomeGmt(int gmt)
{
	if (gmt < EVB_TZ_MIN) gmt = EVB_TZ_MIN;
	if (gmt > EVB_TZ_MAX) gmt = EVB_TZ_MAX;
	g_homeGmt = gmt;
	g_homeGmtSet = true;
}

void evbResetHomeGmt(void)
{
	g_homeGmtSet = false;
	g_homeGmt = 0;
}

bool evbHomeGmtOverride(int *gmt)
{
	if (!g_homeGmtSet) return false;
	if (gmt) *gmt = g_homeGmt;
	return true;
}

bool evbHomeGmt(const MenusPack *pack, int *gmt)
{
	if (g_homeGmtSet) {
		if (gmt) *gmt = g_homeGmt;
		return true;
	}
	return savesPackHomeGmt(pack, gmt);
}

void evbTimeZoneLabel(int gmt, char *out, size_t size)
{
	if (!out || !size) return;
	if (gmt < 0) snprintf(out, size, "GMT -%d:00h", -gmt);
	else if (gmt > 0) snprintf(out, size, "GMT +%d:00h", gmt);
	else snprintf(out, size, "GMT");
}

int evbDrivenCar(const MenusFlow *f)
{
	if (!f || !f->pack) return -1;
	if (!f->carChallengeActive && f->profile.ownedCount > 0 &&
	    f->profile.garageSlot >= 0 && f->profile.garageSlot < 6 &&
	    f->profile.garageCar[f->profile.garageSlot] >= 0)
		return f->profile.garageCar[f->profile.garageSlot];
	const MenusVehicle *v = menusSelectedVehicle(f);
	const char *ident = v ? v->carId : NULL;
	/* The root pack's car, when no installed vehicle row is chosen. */
	for (int i = 0; !ident && i < f->pack->varCount; i++)
		if (!strcmp(f->pack->vars[i].key, "PackedCarId")) ident = f->pack->vars[i].value;
	for (int i = 0; ident && i < f->pack->carCount; i++)
		if (!strcmp(f->pack->cars[i].ident, ident)) return i;
	return -1;
}

bool evbLocalHour(const MenusPack *pack, const char *circuit, float *hour)
{
	int city, home;
	const time_t now = time(NULL);
	struct tm date;
	if (!savesPackCircuitGmt(pack, circuit, &city) || !evbHomeGmt(pack, &home) ||
	    now == (time_t)-1 || !gmtime_r(&now, &date)) return false;
	*hour = savesLocalHour(date.tm_hour, date.tm_min, date.tm_sec, true, city, home);
	return true;
}

bool evbRestriction(const MenusFlow *f, int race, EvbRestriction *out)
{
	if (!f || !f->pack || !f->profile.bonusLive || race < 0 || race >= f->pack->eventCount) return false;
	const MenusEvent *e = &f->pack->events[race];
	if (e->chapter < 0 || e->chapter >= f->pack->chapterCount || !e->circuitCount) return false;
	const int slot = race - f->pack->chapters[e->chapter].firstRace;
	for (int i = 0; i < f->pack->bonusCount; i++) {
		const MenusBonus *in = &f->pack->bonuses[i];
		if (in->chapter1 != e->chapter + 1 || in->race1 != slot + 1) continue;
		if (f->profile.bonusEarned[i]) return false;
		const SavesBonus b = {.car = (int8_t)in->car, .timeStart10 = (uint8_t)in->timeStart10,
		                      .timeEnd10 = (uint8_t)in->timeEnd10};
		float hour = 0.0f;
		const bool timed = b.timeStart10 || b.timeEnd10;
		const bool clock = evbLocalHour(f->pack, e->circuits[0], &hour);
		const unsigned bits = savesBonusConditionFor(&b, evbDrivenCar(f), hour);
		out->bonus = i;
		out->car = in->car >= 0 && in->car < f->pack->carCount ? f->pack->cars[in->car].ident : NULL;
		out->from = (float)b.timeStart10 / 10.0f;
		out->to = (float)b.timeEnd10 / 10.0f;
		out->carMet = (bits & 1u) != 0;
		out->timeMet = (bits & 2u) != 0 && (clock || !timed);
		return true;
	}
	return false;
}
