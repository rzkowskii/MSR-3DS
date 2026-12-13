/* EXHIBITION rule: see event_exhibition.h and qa/evidence/E27-exhibition.md. */
#include "event_exhibition.h"
#include <string.h>

static uint32_t exhRand(uint32_t *state)
{
	/* 0x8c02fc08: state = state * 0x41c64e6d + 0x3039; return (state >> 16) & 0x7fff. */
	*state = *state * 0x41c64e6du + 0x3039u;
	return (*state >> 16) & 0x7fffu;
}

int exhFindTesting(const MenusPack *pack)
{
	if (!pack) return -1;
	for (int i = 0; i < pack->demoCount && i < MENUS_MAX_DEMOS; i++) {
		if (pack->demos[i].name && strcmp(pack->demos[i].name, EXH_DEMO_NAME) == 0) return i;
	}
	return -1;
}

int exhPickDemo(const MenusPack *pack, uint32_t *randState)
{
	if (!pack || !randState) return 0;
	const int32_t r = (int32_t)exhRand(randState);
	const int32_t div = (int32_t)pack->demoCount - 1;
	return div > 0 ? (int)(r % div) : 0;   /* 0x8c02fb40: r0 == 0 returns 0 (and sets error 0x44e) */
}

bool exhBuild(const MenusPack *pack, int browsedCar, uint32_t *randState, QrDemoPlan *out)
{
	return exhBuildClock(pack, browsedCar, randState, out, NULL);
}

bool exhBuildClock(const MenusPack *pack, int browsedCar, uint32_t *randState, QrDemoPlan *out, ExhDemoClock *clock)
{
	if (clock) memset(clock, 0, sizeof *clock);
	if (!out) return false;
	memset(out, 0, sizeof *out);
	if (!pack || !randState || browsedCar < 0 || browsedCar >= pack->carCount) return false;
	const int testing = exhFindTesting(pack);
	if (testing < 0) return false;
	const int pick = exhPickDemo(pack, randState);
	const MenusDemo *src = &pack->demos[pick];
	if (!src->circuit || !src->circuit[0]) return false;
	out->origin = QR_DEMO_GARAGE;
	out->name = pack->demos[testing].name;
	out->circuit = src->circuit;       /* *(TESTING+4) = *(random demo+4) */
	out->timeoutSec = pack->demos[testing].timeoutSec > 0 ? (float)pack->demos[testing].timeoutSec
	                                                      : QR_DEFAULT_DEMO_TIMEOUT;
	out->carCount = EXH_OPPONENTS;
	for (int i = 0; i < EXH_OPPONENTS; i++) {
		out->carIdx[i] = browsedCar;
		out->colour[i] = i;
		out->plate[i][0] = 'S'; out->plate[i][1] = 'T'; out->plate[i][2] = 'R'; out->plate[i][3] = 'E';
		out->plate[i][4] = 'E'; out->plate[i][5] = 'T'; out->plate[i][6] = ' '; out->plate[i][7] = (char)('1' + i);
	}
	/* The later draws of the race set-up 0x8c012290, in the original's order (SH-4 oracle, X1 Batch 12: 12 cases):
	 * the minute (0x8c0122be), then the hour (0x8c012378; EXHIBITION is _DAT_8c186120 == 0, not the 0x10 WATCH DEMO,
	 * so it runs), then the followed car (0x8c01254e) because TESTING's ViewedCar is -1 (DEMOS.INI) and its
	 * Multiplayer is 0 (no extra draw at 0x8c01246c). rand is at most 0x7fff, so the signed remainder is unsigned. */
	const int minute = (int)(exhRand(randState) % 60u);
	const int hour = (int)(exhRand(randState) % 24u) + 1;
	if (clock) { clock->minute = minute; clock->hour = hour; }
	out->viewedCar = (int)(exhRand(randState) % (uint32_t)out->carCount);
	out->clearWeather = true;
	out->suppressResults = true;
	out->suppressSave = true;
	return true;
}
