#ifndef MSR_MENUS_PACK_H
#define MSR_MENUS_PACK_H
/* Frontend pack (frontend.msrfe, format MSRFE1) written by tools/prepare_frontend_pack.py
 * from the owner's own FRONTEND data. Plain C99, no 3DS dependency: host-tested by
 * tools/menus_test.c. The pack is parsed in place; all strings point into `buf`. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "car_groups.h"

#define MENUS_PACK_MAX_BYTES (4u << 20)
#define MENUS_MAX_LABELS   96
#define MENUS_MAX_TEXTS    160
#define MENUS_MAX_VARS     40
#define MENUS_MAX_MODES    9
#define MENUS_MAX_CHAPTERS 25    /* qa/FRONTEND-SAVE.md 3.1: 24 CHAPTERnn + FINAL_CHAPTER */
#define MENUS_MAX_EVENTS   585   /* 0x249 static race records */
#define MENUS_MAX_CIRCUITS 270   /* 0x10e routes */
#define MENUS_MAX_DEMOS    20    /* 0x14 demos */
#define MENUS_MAX_EVENT_CIRCUITS 16  /* owner data has up to 10 (STREET RACE series) */
#define MENUS_DEFAULT_INITIAL_JOKERS 0
#define MENUS_DEFAULT_MAX_JOKERS     5
#define MENUS_DEFAULT_JOKERS_EVERY   500
#define MENUS_MAX_BONUSES  50    /* 0x32 [BONUS] records (saves_profile.h SAVES_BONUSES) */
#define MENUS_MAX_OPEN     10    /* array 0x8c1a2948 */
#define MENUS_MAX_CHEATS   16    /* the original registers 8 (0x8c05f7d4) */
#define MENUS_BONUS_TEXT   32
#define MENUS_MAX_RIVALS   5
#define MENUS_DEMO_CARS    6
#define MENUS_SPEED_EVENTS 3
#define MENUS_SPEED_CARS   2
#define MENUS_DEMO_BYTES   8192u

/* Optional top-screen thumbnails. The byte pairs share the dashboard's orientation. */
#define MENUS_MAP_POINTS 64
#define MENUS_MAP_BYTES (8 + MENUS_MAX_CIRCUITS * (16 + 3 + 2 * MENUS_MAP_POINTS))
typedef struct { const uint8_t *xy; uint16_t metres; uint8_t count; } MenusMap;

/* Circuit pack flags (K rows). */
#define MENUS_PACK_BUILDS    1u  /* qa/route-pack-drive-receipt.json build_rc == 0 */
#define MENUS_PACK_DRIVES    2u  /* host event drive passed */
#define MENUS_PACK_ROOT      4u  /* pack builder placed this circuit in the root */
#define MENUS_PACK_SUBDIR    8u  /* pack builder included this circuit's subdirectory */

typedef struct { const char *id, *text; } MenusLabel;
typedef struct { uint32_t addr; const char *text; } MenusText;
typedef struct { const char *key, *value; } MenusVar;
typedef struct { float cumBase; int firstRace, raceCount; const char *name; } MenusChapter;
typedef struct {
	int index, chapter, mode, laps;
	int catalogLaps;                /* E field 5: the word existing saves are bound to (menusPackCatalogId) */
	bool hasThreshold;
	bool scannedTime;               /* Time supplied separately, old catalog field is -1 */
	float threshold;
	int32_t timeMs;                 /* -1 when the section has no Time key */
	int circuitCount;
	uint8_t circuitLaps[MENUS_MAX_EVENT_CIRCUITS]; /* Zero when absent. */
	const char *circuits[MENUS_MAX_EVENT_CIRCUITS];
	/* R row: static race fields of STREET RACE and CHALLENGE (false in older packs). */
	bool hasRules;
	uint8_t subtype, opponents;     /* CHALLENGE Type; number of Opponent= keys */
	int32_t points;                 /* Points=, 0 when absent */
	float speed;                    /* CHALLENGE Speed/Overtake, stage +0x1c */
	uint8_t maxOvertake;            /* CHALLENGE OVERTAKE stage +0x18; 0 in packs without the column */
	/* S row: car (J index) of each Opponent=, for the score of ONE ON ONE and STREET RACE. */
	uint8_t rivalCount, rivalCar[MENUS_MAX_RIVALS];
} MenusEvent;
typedef struct {
	const char *circuit, *name, *dir;
	bool caveat;
	unsigned flags;
	bool timeAttackRecordEligible;  /* Only when supplied by the owner pack. */
	int timeAttackRace, timeAttackSplit;  /* -1 in packs without retail slot metadata. */
} MenusCircuit;
typedef struct { const char *circuit; int race; bool starter; bool hasGmt; int gmt; } MenusRoute;
typedef struct { const char *name, *circuit; int timeoutSec; } MenusDemo;
typedef struct {
	int count, viewedCar, multiplayer;
	int car[MENUS_DEMO_CARS], paint[MENUS_DEMO_CARS];
	char plate[MENUS_DEMO_CARS][16];
} MenusDemoGrid;
typedef struct {
	const char *slug, *label, *carId, *paintSlot, *renderModel;
	bool sharedCircuit;
} MenusVehicle;
typedef struct { const char *name; int chapter, firstCar, carCount; } MenusCarGroup;
typedef struct {
	const char *ident; int challengeRace;
	const char *style;              /* NULL in older packs */
	float scale;                    /* CARS.INI Scale; 0 in packs without the column */
} MenusCar;
typedef struct {
	int chapter1, race1, car, timeStart10, timeEnd10;
	float kudos;
	const char *reward, *name;
} MenusBonus;
#define MENUS_MAX_PACK_VEHICLES 768

typedef struct {
	char *buf;
	uint8_t *mapData;
	MenusMap maps[MENUS_MAX_CIRCUITS];
	size_t size;
	int labelCount, textCount, varCount, chapterCount, eventCount, circuitCount, demoCount;
	int vehicleCount;
	MenusVehicle vehicles[MENUS_MAX_PACK_VEHICLES];
	int carGroupCount, carCount;
	MenusCarGroup carGroups[CAR_GROUP_MAX];
	MenusCar cars[CAR_LIST_MAX];
	MenusLabel labels[MENUS_MAX_LABELS];
	MenusText texts[MENUS_MAX_TEXTS];
	MenusVar vars[MENUS_MAX_VARS];
	const char *modeNames[MENUS_MAX_MODES];
	MenusChapter chapters[MENUS_MAX_CHAPTERS];
	MenusEvent events[MENUS_MAX_EVENTS];
	MenusCircuit circuits[MENUS_MAX_CIRCUITS];
	int routeCount;
	/* Offline trial metadata. area and route are the file's indices in LOCATIONS and ROUTES,
	 * not the order in which the installed circuit browser happens to list them. */
	int trialAreaCount;
	MenusVehicle trialRoot;  /* the one installed variant that has no shared G row */
	uint8_t trialArea[MENUS_MAX_CIRCUITS], trialRoute[MENUS_MAX_CIRCUITS];
	struct { int race, split; } speedEvent[MENUS_SPEED_EVENTS];
	struct { int car; const char *paint, *plate; } speedCar[MENUS_SPEED_CARS];
	MenusRoute routes[MENUS_MAX_CIRCUITS];  /* All appended slots, including uninstalled circuits. */
	MenusDemo demos[MENUS_MAX_DEMOS];
	MenusDemoGrid demoGrids[MENUS_MAX_DEMOS];  /* optional demo_grid.txt, independent of the garage */
	/* [BONUS], [OPEN CIRCUITS] and the cheat names; all empty in older packs. */
	int bonusCount, openCount, cheatCount;
	MenusBonus bonuses[MENUS_MAX_BONUSES];
	const char *openCircuits[MENUS_MAX_OPEN];
	const char *cheats[MENUS_MAX_CHEATS];
} MenusPack;

/* Parses a copy of `data`. Returns false (and leaves `pack` empty) on any framing error:
 * missing MSRFE1 header, wrong END count, malformed or out-of-range row. */
bool menusPackParse(MenusPack *pack, const void *data, size_t size);
/* Like menusPackParse, taking ownership of a malloc buffer of at least size + 1 bytes.
 * The parser edits the buffer and frees it on failure. */
bool menusPackParseOwned(MenusPack *pack, char *data, size_t size);
/* Parses a writable demo_grid.txt buffer, retaining no pointers to it. */
bool menusPackDemoGrids(MenusPack *pack, char *data, size_t size);
/* Takes ownership of a malloc buffer and replaces the current maps only on success. */
bool menusPackMapsOwned(MenusPack *pack, uint8_t *data, size_t size);
void menusPackFree(MenusPack *pack);
/* Identity of parsed race slots and progression rules. 0 means no parsed catalog. */
uint64_t menusPackCatalogId(const MenusPack *pack);
uint64_t menusPackTimeAttackCatalogId(const MenusPack *pack);
uint64_t menusPackRouteCatalogId(const MenusPack *pack);
/* Identity of the optional retail group and Car Challenge rows. */
uint64_t menusPackCarCatalogId(const MenusPack *pack);

/* Lookups return `fallback` when the pack has no such row. */
const char *menusLabel(const MenusPack *pack, const char *id, const char *fallback);
const char *menusText(const MenusPack *pack, uint32_t addr);
const char *menusVar(const MenusPack *pack, const char *key, const char *fallback);
int menusVarInt(const MenusPack *pack, const char *key, int fallback);
const char *menusModeName(const MenusPack *pack, int mode);
const MenusCircuit *menusFindCircuit(const MenusPack *pack, const char *circuit);

#endif
