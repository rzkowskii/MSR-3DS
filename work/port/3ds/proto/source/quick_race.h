#ifndef MSR_QUICK_RACE_H
#define MSR_QUICK_RACE_H
/* Single-player Quick Race opponents, Scale-ascending grid, ONE ON ONE handicap,
 * and live AI-only WATCH DEMO / Options Demos planning.
 * Evidence: qa/evidence/E24-quick-race-demo-ghost.md, qa/evidence/E4-grid-all-race-kinds.md.
 * Pure C11, no 3DS dependency. */
#include <stdbool.h>
#include <stdint.h>
#include "car_groups.h"
#include "eventrules.h"
#include "menus_pack.h"
#include "modes_rules.h"

#define QR_MAX_OPPONENTS MR_QR_SLOTS   /* 5 */
#define QR_MAX_DEMO_CARS MENUS_DEMO_CARS
#define QR_HANDICAP_MIN (-60)
#define QR_HANDICAP_MAX 60
#define QR_AI_PACE_SCALE 1.0f          /* 0x8c07f1dc: Quick Race kind 0xb keeps P[2] = 1.0f */
#define QR_DEFAULT_DEMO_TIMEOUT 90.0f  /* DEMOS.INI TESTING Timeout=90 */

typedef struct {
	int32_t slotIndex;   /* original Quick Race slot 0..4 */
	int32_t carIdx;      /* CARS.INI index 0..55 */
	int32_t colour;      /* paint slot 0..N */
	float scale;         /* CARS.INI Scale */
	int gridSlot;        /* 0..oppCount-1 ascending by scale (0x8c01b978) */
	char plate[16];      /* "STREET 1".."STREET 5" */
} QrGridEntry;

typedef struct {
	uint8_t mode;                         /* EVENT_ONE_ON_ONE (3) if 1 opp, else EVENT_STREET_RACE (5) */
	int oppCount;                         /* 0..5 */
	int playerGridSlot;                   /* oppCount (player starts last, 0x8c01b978) */
	int32_t handicapSec;                  /* [-60, 60] for ONE ON ONE, 0 otherwise */
	float playerStartDelaySec;            /* 4.0 + max(0, handicap) (0x8c01b68e) */
	float oppStartDelaySec;               /* 4.0 + max(0, -handicap) (0x8c01b68e) */
	bool scoreKudos;                      /* false (chapterIdx == -1 -> 0 Kudos, 0x8c05c13c) */
	bool evaluateBonuses;                 /* false (0x8c0c7b30 skips bonus evaluation) */
	bool recordTimeAttack;                /* true (0x8c0c29e0 opens TA circuit, 0x8c0c2d48 updates lap) */
	bool showTargetPassFail;              /* true only for ONE ON ONE (mode == 3) */
	QrGridEntry opp[QR_MAX_OPPONENTS];    /* first oppCount entries in packed slot order */
} QrFieldPlan;

typedef enum {
	QR_DEMO_GARAGE = 0,       /* 0x8c0c6c5a EXHIBITION */
	QR_DEMO_ATTRACT = 1,      /* 0x8c05948c idle attract */
	QR_DEMO_OPTIONS = 2,      /* 0x8c058e5c Options -> Demos */
	QR_DEMO_QUICK_RACE = 0x10 /* 0x8c0c1fd6 Quick Race WATCH DEMO */
} QrDemoOrigin;

typedef struct {
	QrDemoOrigin origin;
	const char *name;
	const char *circuit;
	float timeoutSec;
	int carCount;                      /* 1..6, all AI (controlType = 0) */
	int viewedCar;                     /* 0..carCount-1 */
	int32_t carIdx[QR_MAX_DEMO_CARS];
	int32_t colour[QR_MAX_DEMO_CARS];
	char plate[QR_MAX_DEMO_CARS][16];
	bool clearWeather;                 /* true: 0x8c012290 zeroes rain/fog */
	bool suppressResults;              /* true: _DAT_8c1a3f40 == 1 bypasses results */
	bool suppressSave;                 /* true: _DAT_8c1a3f40 == 1 bypasses save */
} QrDemoPlan;

/* Opponent eligibility (0x8c0c74b8 -> 0x8c013f80): only cars in unlocked groups (P+0x2b24[g] != 0). */
bool qrCarEligible(const MenusPack *pack, const uint8_t groupUnlocked[CAR_GROUP_MAX], int carIdx);

/* Cycles a Quick Race opponent slot through -1 (empty) and every eligible carIdx (dir = +1 or -1). */
int32_t qrCycleOpponent(const MenusPack *pack, const uint8_t groupUnlocked[CAR_GROUP_MAX],
                        int32_t curCar, int dir);

/* Counts non-empty slots (carIdx >= 0). */
int qrCountOpponents(const int32_t slotCar[QR_MAX_OPPONENTS]);

/* Builds the SP Quick Race field plan (0x8c0c1520, 0x8c01b978, 0x8c01b68e, 0x8c0c7b30). */
void qrBuildFieldPlan(const MenusPack *pack, const int32_t slotCar[QR_MAX_OPPONENTS],
                      const int32_t slotColour[QR_MAX_OPPONENTS], int32_t handicapSec,
                      QrFieldPlan *out);

/* Resolve a saved roof within this car's paint variants, keeping a manual choice intact. */
const MenusVehicle *qrRoofVariant(const MenusPack *pack, const MenusVehicle *choice, int style);
/* Resolves a shared Garage vehicle folder slug for CARS.INI carIdx, paint slot and weather.
 * Returns NULL when the pack carries no shared export for that car. */
const char *qrFindVehicleSlug(const MenusPack *pack, int carIdx, int colour, bool night, bool wet, int *outRoof);

/* True for internal demo entries ("TESTING", "TESTING_2", "TESTING_3") hidden in Options -> Demos
 * and Attract Mode (0x8c058e5c, 0x8c05948c). */
bool qrDemoIsTesting(const char *name);

/* Lists non-TESTING demo indices in pack->demos[]. Returns count. */
int qrListPublicDemos(const MenusPack *pack, int out[MENUS_MAX_DEMOS]);

/* Builds a Quick Race WATCH DEMO plan (0x8c0c1fd6 -> 0x8c01c9c0(TESTING, 0x10)).
 * Requires circuit != NULL and at least 1 opponent slot; returns false otherwise. */
bool qrBuildQuickDemo(const MenusPack *pack, const char *circuit,
                      const int32_t slotCar[QR_MAX_OPPONENTS],
                      const int32_t slotColour[QR_MAX_OPPONENTS],
                      uint32_t *randState, QrDemoPlan *out);

/* Builds an Options -> Demos or Attract Mode demo plan from pack->demos[demoIndex].
 * Uses unlocked/first available cars when DEMOS.INI opponent rows are not in frontend.msrfe. */
bool qrBuildPackDemo(const MenusPack *pack, int demoIndex, QrDemoOrigin origin,
                     const uint8_t groupUnlocked[CAR_GROUP_MAX],
                     uint32_t *randState, QrDemoPlan *out);

/* Demo exit rule (0x8c077428): ends on START press or elapsedSec > timeoutSec. */
bool qrDemoShouldExit(float elapsedSec, float timeoutSec, bool startPressed);

#endif
