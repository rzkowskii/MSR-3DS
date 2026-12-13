#ifndef MSR_EVENT_BONUS_H
#define MSR_EVENT_BONUS_H
/* The [BONUS] inputs the front end shares with the results (qa/evidence/E8, E18):
 * the driven car, the console clock and the restriction display of 0x8c067e8c. */
#include <stdbool.h>
#include <stddef.h>
#include "menus_flow.h"

enum { EVB_TZ_MIN = -11, EVB_TZ_MAX = 12 };   /* 0x8c05ac5c / 0x8c1a4110 (E22): session RAM only */

/* Car table index of the car the next race is driven with, -1 unknown. */
int evbDrivenCar(const MenusFlow *flow);
/* Player-selected Home Time Zone (0x8c1a4110, -11..+12, not saved in MSRSINGL.SAV). */
void evbSetHomeGmt(int gmt);
void evbResetHomeGmt(void);
bool evbHomeGmtOverride(int *gmt);
bool evbHomeGmt(const MenusPack *pack, int *gmt);
/* Retail label format (0x8c05ac5c): "GMT -%d:00h", "GMT", "GMT +%d:00h". */
void evbTimeZoneLabel(int gmt, char *out, size_t size);
/* Local time of `circuit` as HH.MMSS (0x8c07d6b0) from the console clock and the active
 * home zone (player override or pack default). False when the pack lacks either zone. */
bool evbLocalHour(const MenusPack *pack, const char *circuit, float *hour);

typedef struct {
	int bonus;
	const char *car;       /* required car's ident, NULL = any */
	float from, to;        /* HH.MM window, both 0 = any time */
	bool carMet, timeMet;
} EvbRestriction;
/* True when `race` has a bonus not yet earned, the case 0x8c06840a shows the page for. */
bool evbRestriction(const MenusFlow *flow, int race, EvbRestriction *out);

#endif
