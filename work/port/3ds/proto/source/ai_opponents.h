#ifndef MSR_AI_OPPONENTS_H
#define MSR_AI_OPPONENTS_H
/* The opponents of one race stage, from the original's race data in the pack (queue G2). Portable.
 *
 * Roster events/R###_C#.opponents, "MSROPP3", written by tools/add_rosters.py (its header is the format): one row per
 * Opponent= line, in that order, with the car folder (day and night), CARS.INI index and grid slot (0x8c01b978).
 * Each car folder (vehicles/<slug>/<region>/, or the scene root for "@scene") gives its own handling parameters,
 * contact body, CARS.INI Ident and, to the renderer, its own mesh and textures.
 * There is no stand-in (docs/DECISIONS.md D3): a missing or wrong roster, AI file or car folder gives no opponents and
 * a reason for the log. A race whose result needs them then does not start (main.c); a TIMED RUN runs alone. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "asset_config.h"
#include "citytime.h"
#include "event.h"
#include "menus_pack.h"
#include "quick_race.h"
#include "race_cars.h"

#define AI_FIELD_MAX (RACE_CARS_MAX - 1)

typedef struct {
    char car[32];                   /* folder slug or "@scene", the day or night one as asked */
    int cardef, grid, roof;         /* CARS.INI index 0..55, start slot 0..count-1, D+0x24 */
    float lane;
    char plate[16];                 /* D+0x34, the registration drawn on this car; may be empty */
} AiRosterRow;

typedef struct {
    int count;
    bool pairs;                     /* car to car contact */
    AiRosterRow row[AI_FIELD_MAX];
} AiRoster;

typedef struct {
    int count;
    bool pairs;
    RaceOpponentSpec spec[AI_FIELD_MAX];   /* params, body and ident point into this struct */
    VehicleCarParams params[AI_FIELD_MAX];
    ContactBody body[AI_FIELD_MAX];
    char ident[AI_FIELD_MAX][32];
    /* For the renderer: the car folder (with the trailing slash) and what its descriptor declares. Empty for the
     * developer roster (MSROPP1), which names no car. */
    char dir[AI_FIELD_MAX][ASSET_ROOT_BYTES];
    AssetConfig assets[AI_FIELD_MAX];
    int roof[AI_FIELD_MAX];            /* D+0x24: 0 topless, 1 hard, 2 soft */
    char plate[AI_FIELD_MAX][16];      /* D+0x34 */
    /* The player's car, for the AI's car definitions: CARS.INI Ident, and index + 1 (0 unknown). */
    char playerIdent[32];
    int playerCardefPlus1;
} AiField;

typedef struct {
    const char *packRoot, *sceneRoot;  /* with the trailing slash */
    const char *rosterRel;             /* from the scene root */
    uint32_t eventFnv;                 /* FNV-1a of the event packet beside the roster */
    unsigned expected;                 /* opponent count of that packet */
    const char *circuit;               /* "AREA NN": picks the car folders' region */
    bool night;
    const char *playerRoot, *playerIdent;  /* the player's car folder and CARS.INI Ident */
} AiFieldRequest;

/* The text of an MSROPP3 roster. NULL, or what is wrong. */
const char *aiRosterParse(AiRoster *out, const void *data, size_t size, uint32_t eventFnv, unsigned expected, bool night);

/* Whether the race starts at night in that city (the original's test 0x8c0461ec, citytime.c): it picks the roster's
 * night car and roof, whether or not the pack has a night scene. The date is in the home time zone (citytimeHomeGmt),
 * as for the sky. */
bool aiRaceNight(const CityDate *date, const char *circuit);

/* Everything the opponents of a named race stage need except their meshes. NULL, or why this race has no opponents
 * (out->count is then 0). */
const char *aiFieldLoad(AiField *out, const AiFieldRequest *request);
/* SP Quick Race opponent field built from QrFieldPlan (E24 sec 1: Scale-sorted grid, STREET 1..5 plates). */
const char *aiFieldLoadQuickRace(AiField *out, const char *packRoot, const char *sceneRoot, const char *circuit,
                                 bool night, bool wet, const char *playerRoot, const char *playerIdent,
                                 const MenusPack *pack, const QrFieldPlan *plan);
/* Live AI-only WATCH DEMO / Options Demo opponent field (E24 sec 2: car 0..carCount-1 all AI). */
const char *aiFieldLoadDemo(AiField *out, const char *packRoot, const char *sceneRoot, const char *circuit,
                            bool night, const char *playerRoot, const char *playerIdent,
                            const MenusPack *pack, const QrDemoPlan *demo);
/* The developer roster of a standalone run, selected_opponents.txt ("MSROPP1": "opponent <carparams|-> <lane>").
 * It names no car: parameters "-" are the player's, and the player's mesh and contact body are used. Never for a
 * race from the menus. Returns NULL (count 0 when the file is absent), or what is wrong. */
const char *aiFieldLoadDeveloper(AiField *out, const char *sceneRoot, const VehicleCarParams *player);

/* Start positions (0x8c03ad94, qa/evidence/E4-grid-all-race-kinds.md). spread (TIMED RUN, CHALLENGE OVERTAKE): list
 * car k on AI segment (n / cars) * k. Otherwise the slot table, each car in its roster grid slot, relative to the
 * player at (px, pz), who stands in the last slot (raceCarsGridPlayer). Returns "ai-line" or "slots", or NULL when
 * the spread has no usable AI line. */
const char *aiFieldPlace(RaceOpponentSpec *spec, int count, bool spread, const AiPath *path, float px, float pz,
                         float dirX, float dirZ);

/* Gives car 0 the player's Ident and CARS.INI index (known for a Garage folder "retail-NN-..."). After
 * raceCarsInit, before aiRaceStart. */
void aiFieldPlayer(const AiField *field, RaceCars *cars);

/* A race that must not run without its other cars: the kinds whose result is a place or an overtake count, and a
 * TIMED RUN that names opponents (the original places them on the line, so alone it would be easier). The event form
 * is for the menus, whose catalog gives no count: true there means "ask aiOpponentsMenuBlocker". */
bool aiSetupNeedsOpponents(const EventSetup *setup);
bool aiEventNeedsOpponents(const MenusEvent *event);
/* Menu preflight for one stage of such a race (circuitDir "" or "circuits/X/"): NULL, or why it cannot be offered.
 * A stage whose event packet names no opponent is offered. The answer is remembered, so the menu may ask every frame. */
const char *aiOpponentsMenuBlocker(const char *packRoot, const char *circuitDir, int race, int stage);
void aiOpponentsMenuForget(void);
#endif
