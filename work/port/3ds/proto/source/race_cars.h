#ifndef MSR_RACE_CARS_H
#define MSR_RACE_CARS_H
#include <stdbool.h>
#include <stdint.h>
#include "aidriver_path.h"
#include "aidriver_step.h"
#include "carpairs_step.h"
#include "drive_replay_sim.h"
#include "vehicle_sim.h"
/* N-car race tick: the player car plus opponents, in the order of the original CARS task update 0x8c03bad4
 * (qa/vehicle-dynamics-scout.md, verified skeleton). See qa/integration/OPPONENTS-WIRE.md.
 *
 *   0x8c0a4f6c  AI brain, the original's (ai_race.c -> ai_brain.c), when aiRaceStart attached one to `brain`.
 *   LOOP A      per car i = 0..n-1 (car stride 0x508): clear +0x344, input (pad 0x8c03c282 | AI 0x8c0a5538), start hold
 *               0x8c03cd06, quantisation 0x8c0115fc, handling 0x8c03c14e  (vehicleSimDynamics / vehicleSimDynamicsRaw)
 *   race-wide   0x8c07e900 order + 0x8c07ebec rubber band (brain)
 *   physics     0x8c09d830 car -> body for every car, then ONE 0x8c09c214(list, 1) with car-car pairs (carpairs_step.c)
 *               when pairs (original [carset+0x1df14] == 0), else one per-body call with pairs off (collision_step.c);
 *               then 0x8c09d888 body -> car for every car
 *   LOOP B      0.96 pure wall loss (in vehicleSimBodyImport); 0x8c0a50d0 recovery (brain); Kudos and gates: caller
 * Without a brain an AI car gets no input. RACE_INPUT_SCRIPT is a test driver (drive_replay_sim.c), never a race.
 * Tick pacing is the caller's: one raceCarsTick is one original tick, whatever the tick rate (VehicleSimConfig.tickRate). */

#define RACE_CARS_MAX AI_MAX_CARS          /* 6: the AI block table 0x8c5481fc holds 6 x 0x144 */
#define RACE_CARS_AI_BRAIN 1               /* the original AI drives opponents (ai_race.c) */
struct AiRaceState;

/* Native-layout image for carpairsStep (addresses are 32-bit, image[a - base] holds address a). */
#define RACE_CARS_IMAGE_BASE 0x10000000u
#define RACE_CARS_POOL_OFF   0x0000u       /* pool header, hash[64], +0x2190 max, +0x2194 gain, +0x2198 contact-body list */
#define RACE_CARS_LIST_OFF   0x21a0u       /* list head cell (0x8c547e38) */
#define RACE_CARS_BODY_OFF   0x2200u       /* body records (0x8c5478f8, 0xe0 used of each 0x100) */
#define RACE_CARS_BODY_STRIDE 0x100u
#define RACE_CARS_SHAPE_OFF  0x2800u       /* shapes: u32 count + 8 local vertices */
#define RACE_CARS_SHAPE_STRIDE 0x50u
#define RACE_CARS_NODE_OFF   0x2a00u       /* contact nodes, 0x70 each */
#define RACE_CARS_NODE_STRIDE 0x70u
#define RACE_CARS_NODES      160u
#define RACE_CARS_IMAGE_SIZE (RACE_CARS_NODE_OFF + RACE_CARS_NODES * RACE_CARS_NODE_STRIDE)

typedef enum { RACE_INPUT_PAD = 0, RACE_INPUT_SCRIPT = 1, RACE_INPUT_AI = 2, RACE_INPUT_GHOST = 3 } RaceInputSource;

typedef struct {
    const VehicleCarParams *params; /* this opponent's selected_carparams packet (CARS.INI + NRM block), may equal the player's */
    float spawnX, spawnZ;           /* start position (ai_opponents.c aiFieldPlace) */
    float dirX, dirZ;               /* travel direction */
    float laneOffset;               /* RACE_INPUT_SCRIPT lane (metres, drive_replay_sim convention) */
    RaceInputSource source;
    int cardefPlus1;                /* CARS.INI index + 1 (driver D+0x00), 0 = the roster does not say */
    const char *ident;              /* CARS.INI Ident, NULL = the roster does not say; must outlive the race */
    const ContactBody *body;        /* this car's selected_body packet; NULL = the player's (developer roster) */
    int gridPlus1;                  /* start slot + 1 (0x8c01b978), 0 = the list order (ai_opponents.c) */
} RaceOpponentSpec;

typedef struct {
    VehicleSim *sim;                /* car 0: the player's sim (owned by the caller); others: RaceCars.own[i-1] */
    RaceInputSource source;
    DriveReplaySim *script;         /* RACE_INPUT_SCRIPT test driver (host tools and the developer roster) */
    VehicleSimInput input;          /* input used this tick */
    float drawOffset;               /* settled record height above the ground at the spawn (render, like main.c simDrawOffset) */
    bool live;                      /* false after a failed init/tick: no longer stepped, collided or drawn */
    unsigned pairFrames;            /* ticks with car+0x344 == 8 (car-car contact) */
    int rosterSlot;                 /* player 0; otherwise one-based index in the requested roster */
    int cardefPlus1;                /* from RaceOpponentSpec */
    const char *ident;
} RaceCar;

typedef struct {
    int count;                      /* cars in car[] (player included); n of 0x8c03bad4 */
    RaceCar car[RACE_CARS_MAX];
    VehicleSim own[RACE_CARS_MAX - 1];
    DriveReplaySim script[RACE_CARS_MAX - 1];
    bool pairs;                     /* true: carpairsStep(list, pairs on); false: per-body collisionStep */
    _Alignas(16) uint8_t image[RACE_CARS_IMAGE_SIZE];
    CarpairsWorld world;
    CarpairsResult last;
    struct AiRaceState *brain;      /* set by aiRaceStart after raceCarsInit, NULL = none */
    unsigned ticks, pairContacts, failures;
    /* Diagnostics only, including the lead car. Speed includes sideways motion. */
    unsigned goTick, firstRunningTick, peakTick, peakSlot;
    float peakStepSquared;
} RaceCars;

/* Test placement (tools/race_cars_test.c only; a race uses raceCarsGridRetail / raceCarsGridSpread). Slot k (1-based
 * opponent index) relative to the player spawn: rows of two, 6 m apart behind the player, +-1.5 m sideways. */
void raceCarsGridSlot(float spawnX, float spawnZ, float dirX, float dirZ, int k, float *x, float *z);

/* Retail grid (oracle-equal ports in lanes/ai-brain, notes/grid.md: 0x8c03ad94 rules 4 and 6, 2,494 / 2,494 cases; the
 * Race 16 and Race 79 coordinates there are the unit tests of tools/race_cars_test.c).
 *   raceCarsGridRetail: every mode except Timed Run. Slot s of table 0x8c112240 is (x, z) = (-1.6, 0), (+1.6, 1.5), (-1.6, 10),
 *     (+1.6, 11.5), (-1.6, 20), (+1.6, 21.5) in the marker frame (+z behind the line, x along row0 = (-dirZ, dirX)). The port keeps
 *     the player exactly on the marker, so slot `slot` is placed relative to the player's slot `playerSlot` (retail: the player
 *     is slot carCount-1 because the grid order sorts by CARS.INI Scale and forces the player last).
 *   raceCarsGridSpread: Timed Run (mode 1) and mode 6 subtype 9. List index k >= 1 stands on AI segment (count / carCount) * k
 *     facing the next segment, no sideways offset. Returns false without a usable AI line. */
void raceCarsGridRetail(float playerX, float playerZ, float dirX, float dirZ, int slot, int playerSlot, float *x, float *z);
bool raceCarsGridSpread(const AiPath *path, int k, int carCount, float *x, float *z, float *dirX, float *dirZ);
/* Moves the player from the marker to its own grid slot (behind the others), where retail puts it: 0x8c03ad94 offsets
 * every car, the player in slot `playerSlot` = number of opponents (E4-grid-all-race-kinds.md). Call before the
 * player's vehicleSimInit; raceCarsGridRetail then places the field relative to the result. */
void raceCarsGridPlayer(float *x, float *z, float dirX, float dirZ, int playerSlot);

/* Builds the car list: car 0 = player (already initialised by the caller, control 1, slot 0), then every opponent with
 * vehicleSimInit (control 0, slot i, sharing the player's ground table). `route` feeds the scripted test driver (RACE_INPUT_SCRIPT).
 * Opponents whose init fails are dropped (counted in failures). Returns the number of cars (>= 1), or 0 on bad arguments. */
int raceCarsInit(RaceCars *rc, VehicleSim *player, const ContactBody *body, const CollisionGrid *grid,
                 const VehicleSimConfig *playerConfig, const Route *route,
                 const RaceOpponentSpec *opponents, int opponentCount, bool pairs);
void raceCarsFree(RaceCars *rc);
/* Start word (0x8c53b384) for every car. After the player finished or timed out nobody is held (ai_race.h). */
void raceCarsSetRunning(RaceCars *rc, int running);
/* Mark car 0 as AI-controlled (WATCH DEMO / Options Demo all-AI race, E24 sec 2). Call before aiRaceStart. */
void raceCarsSetCar0Ai(RaceCars *rc);
/* One original tick. playerInput is the pad input of car 0. Returns 0, or non zero when car 0 failed (the caller falls back);
 * failed opponents are dropped silently (live = false, failures++). */
int raceCarsTick(RaceCars *rc, const CollisionGrid *grid, const VehicleSimInput *playerInput);

/* Image helpers (exposed for the host test). */
void raceCarsImageInit(RaceCars *rc, const CollisionGrid *grid);
void raceCarsPutBody(RaceCars *rc, int i, const CollisionStepBody *b, uint32_t next);
void raceCarsGetBody(const RaceCars *rc, int i, CollisionStepBody *b);
#endif
