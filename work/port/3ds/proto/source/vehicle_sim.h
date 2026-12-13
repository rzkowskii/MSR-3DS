#ifndef MSR_VEHICLE_SIM_H
#define MSR_VEHICLE_SIM_H
#include <stdint.h>
#include "collision.h"
#include "collision_step.h"
#include "contact_asset.h"
#include "vehicle_groundprobe.h"
#include "vehicle_mainstep.h"
#include "vehicle_setup.h"
#include "wallquery.h"
/* Per tick player car simulation that runs the ORIGINAL ported handling (vehicle_*.c) on the St James collision grid.
 * See qa/VEHICLE-SIM.md for every decision and its evidence.
 *
 * One game tick, in the original order of 0x8c03bad4:
 *   vehicleSimInput     pad -> car+0x320 steer, +0x324 throttle (pedal A), +0x328 brake (pedal B)   (0x8c03c282 mode 0)
 *                       start hold (0x8c03cd06) and the 8 bit input quantisation (0x8c0115fc)
 *   vehicleSimDynamics  vehiclePhysicsStep = 0x8c03c14e (pedal B smoothing, main step 0x8c0ab7b8, then the car's own wall probe
 *                       0x8c032ac0 = vehicleWallProbe with the track wall query 0x8c09ae6e = wallQueryGridFn on the same grid;
 *                       build with -DVEHICLE_SIM_NO_WALL_PROBE to leave it out). The probe answers only for edges with flag bit 0
 *                       set and the body driver below only scans edges with bit 0 clear, so each wall edge has one owner.
 *   vehicleSimCollide   car -> body 0x8c09d830, collisionStep = 0x8c09c214 (pairs off), body -> car 0x8c09d888, wall hit speed loss 0.96
 * vehicleSimTick runs the three in that order. Units are metres, seconds and radians; displacement is per tick.
 *
 * Build: -ffp-contract=off for every file; vehicle_gearbox.c and vehicle_drivetrain.c additionally need
 * -DvehicleHorizontalSpeed=vehicleGearboxHorizontalSpeed (see vehicle_mainstep.h). */

typedef struct {
    float tickRate;       /* BSS 0x8c1bb95c while racing: [0x8c1bb960]/2 = 30 Hz NTSC, 25 PAL50 (race task list 0x8c10a910, qa/TICKRATE.md) */
    float driverScale;    /* driver table D[idx]+0x44 rubber band scale; 1.0 for the single car of a hot lap */
    int32_t automatic;    /* D+0x18 -> car+0x2e0. Retail: car-options TRANSMISSION (0x8c536928, menu 0x8c05437c, 0=MANUAL 1=AUTOMATIC per label table 0x8c112a6c (order inferred), default 1 at 0x8c05253e) (queue V9)
                             -> race setup 0x8c01c462 (R+0x2d78) -> driver copy 0x8c012890 (D+0x18) -> 0x8c03b6b2 (lane 3.3) */
    int32_t abs;          /* D+0x1c -> car+0x2d4. Retail: car-options ABS (0x8c53692c, 0=OFF 1=ON, default 1 at 0x8c052540) -> 0x8c01c468 (R+0x2d7c)
                             -> 0x8c0128a4 (D+0x1c) -> 0x8c03b6b4. 0 = wheels lock under full brake (vehicle_tyre.c lock path), 1 = AbsBrakeForceScale cap */
    int32_t gripCondition;/* 0x8c1a3f34, 0 = dry */
    uint32_t groundRgb;   /* colour the 3DS grid has no per vertex data for (only feeds the no-ground colour word) */
    int32_t control;      /* D+0x04 -> car+0x418: 1 human (default), 0 AI, 2 ghost; gates 0x8c0a5538, the avoid test and the 0.96 wall loss */
    int32_t slot;         /* car list index i (0 = the player): car+0x408/+0x470/+0x478 references and +0x414 (0x8c03b776) */
    /* Supplied lookups must be initialized for the same grid and outlive the sim. NULL builds an owned lookup. */
    const VehicleGroundGrid *sharedGround;
    const WallQueryGrid *sharedWallQuery;
} VehicleSimConfig;
void vehicleSimConfigDefault(VehicleSimConfig *config);

typedef struct {
    float x,y,z;          /* car+0x30..0x38 */
    float forward[3];     /* unit travel direction = -(car+0x20..0x28): the car drives along -row2 (front axle at local -z) */
    float up[3];          /* car+0x10..0x18 */
    float yaw;            /* atan2(forward.x, forward.z): the Race.yaw convention of the 3DS prototype (travel = sin,cos) */
    float speed;          /* signed forward speed in m/s: (displacement . forward_xz) * tickRate */
    float speedMph;       /* |horizontal displacement| / (1609.3/(3600*tickRate)), the original's own mph conversion */
    float displacement[3];/* car+0x40/0x44/0x48 per tick displacement (metres per tick) */
    float yawRate;        /* car+0x50 rad per tick (positive turns toward -yaw) */
    float wheelCompression[4]; /* wheel record +0x08 */
    int32_t gear;         /* car+0x314: -1 reverse, 0 neutral, 1.. */
    bool handbrake;       /* driving handbrake, excluding the countdown hold */
    uint16_t contactFlags;/* car+0x344 after the tick: 1 wall/static (body solver, wins), 8 car-car, 2 glancing / 4 head-on hit of the
                           * wheel wall probe (only when the body solver had no contact), 0 none */
    int16_t contactClass; /* car+0x346 (body +0x63), only meaningful when contactFlags != 0 */
    unsigned wallContacts;/* wall contacts the body driver built this tick */
    int groundLost;       /* the main step reported "a wheel found no ground" (ground follow skipped) */
    float engineRpm;      /* car+0x304 engine rpm output of the drivetrain 0x8c0dfd90 (floor VD_IDLE_RPM 800) */
    float throttle;       /* car+0x324 pedal A 0..1 after the input stage (zeroed by the reverse logic) */
    float maxRevs;        /* car+0x220 = CARS.INI MaxRevs (definition +0x38) */
    int soundPitch;       /* CARS.INI SoundPitch, signed byte at definition +0xfe (semantics not decoded) */
} VehicleSimState;

typedef struct {
    float steer;          /* wanted steering in the Race.yaw convention: positive increases yaw (turn toward +x when travelling +z) */
    float pedal;          /* +1..0 throttle (pedal A), 0..-1 brake (pedal B, magnitude) */
    bool handbrake, reverse; /* reverse is a held selector in automatic mode */
    float brake;          /* independent pedal B, 0..1, combined using the stronger brake request */
} VehicleSimInput;

typedef struct {
    uint8_t steer, throttle, brake;
} VehicleSimPad;

typedef enum { VEHICLE_SHIFT_NONE=0, VEHICLE_SHIFT_UP=1, VEHICLE_SHIFT_DOWN=2 } VehicleShift;

typedef struct VehicleSim {
    _Alignas(16) uint8_t car[0x508];
    _Alignas(16) uint8_t placed[0x508]; /* the record as placed, before the settling run (vehicleSimSettleAi) */
    VehicleCarParams params;
    VehicleMainTuning tune;
    VehicleTyreTuning tyreTune;
    VehicleMainWorld world;
    VehicleMainGlobals globals;
    VehicleSimConfig config;
    VehicleGroundGrid ground;
    WallQueryGrid wallQuery;            /* owned wall lookup when config.sharedWallQuery is NULL */
    VehicleWallSpec wallSpec;           /* spec +0x288/+0x290 hull, +0x294/+0x29c wheel half extents for 0x8c032ac0 */
    CollisionStepBody bodyTemplate;
    ContactPoint bodyPosition;          /* body +0x04/+0x08 as last exported by 0x8c09d888 */
    float bodyCos,bodySin;              /* body +0x0c/+0x10 */
    float spawnGroundY;                  /* terrain height selected during placement */
    int running;                        /* 0 = start hold (countdown), 1 = released */
    int ownsGround;                     /* ground.table was allocated by this sim (not config.sharedGround) */
    unsigned lastContacts;
    int lastGroundLost;
    VehicleSimInput lastInput;
    VehicleSimPad appliedPad;
    unsigned pendingShifts;             /* manual shift bits since the previous dynamics step */
    int directInput;                    /* the car has finished (D+0x220): no 8 bit input quantisation 0x8c0115fc */
} VehicleSim;

/* The settling run 0x8c03ac00 again, from the placed record, with the race's AI load factors 0x8c114af0 / af4. The
 * original loads them with the route (0x8c0ae9a2) before its CARS init settles each car; the port places the cars first.
 * Only a computer driven car (car+0x418 == 0) reads them. Call before the first tick. */
void vehicleSimSettleAi(VehicleSim *s,float aiGripBase,float aiGripPedal);

/* Builds the car record (vehicleSetupCar), places it at spawn driving toward (dirX, dirZ) (row2 = -dir) (0x8c03ad94: ground height + 1.0, orthonormal
 * rows, zero velocity), settles it with 100 main steps (0x8c03ac00) and syncs the collision body (0x8c09d7e0). `grid` and `body`
 * (the owner collision body packet) must outlive the sim. Returns 0 on success, non zero on any failure (nothing to free then). */
int vehicleSimInit(VehicleSim *sim,const VehicleCarParams *params,const ContactBody *body,const CollisionGrid *grid,
                   const VehicleSimConfig *config,float spawnX,float spawnZ,float dirX,float dirZ);
void vehicleSimFree(VehicleSim *sim);
/* 0: the car is held (hand brake, zero speed, gear 0, start word 0). 1: released (gear 1) and the body is resynced from the car
 * (0x8c074238 -> 0x8c09d7e0), as the original does when the start word becomes 1. */
void vehicleSimSetRunning(VehicleSim *sim,int running);
void vehicleSimSetAutomatic(VehicleSim *sim,bool automatic);
/* Add a manual shift for the next player pad update. NONE clears queued shifts. */
void vehicleSimRequestShift(VehicleSim *sim,VehicleShift shift);
void vehicleSimInputSet(VehicleSim *sim,const VehicleSimInput *input);
/* Center a requested pad byte in the quantizer interval. Caller checks its
 * range and requires mutually exclusive throttle and brake for signed pedal. */
VehicleSimInput vehicleSimInputForPad(VehicleSimPad pad);
/* 0x8c03c14e after the input stage. Returns 0, or non zero if the result is not finite (the sim is then unusable). */
int vehicleSimDynamics(VehicleSim *sim);
/* Same as vehicleSimDynamics for a car whose LOOP A input block car+0x320..+0x332 was already written by the AI output stage
 * 0x8c0a5538 (aidriver_step.c): skips the pad mapping 0x8c03c282, keeps the start hold 0x8c03cd06 and the quantisation 0x8c0115fc. */
int vehicleSimDynamicsRaw(VehicleSim *sim);
/* The body solver starts at GO. The per-car dynamics and wheel probe also run during the countdown. */
bool vehicleSimBodyCollisionActive(const VehicleSim *sim);
/* The two halves of vehicleSimCollide, for the multi-car driver (race_cars.c, carpairs_step.c):
 * vehicleSimBodyExport = 0x8c09d830 (body = template + persistent body pose + car displacement and yaw rate), non zero if not finite;
 * vehicleSimBodyImport = 0x8c09d888 (body -> car, 0x8c0978de) and the LOOP B pure wall loss 0x8c03bf20, non zero if not finite. */
int vehicleSimBodyExport(const VehicleSim *sim,CollisionStepBody *body);
int vehicleSimBodyImport(VehicleSim *sim,const CollisionStepBody *body);
/* After GO: 0x8c09d830, 0x8c09c214, 0x8c09d888 and wall hit speed loss. Non zero if the body driver rejected its input. */
int vehicleSimCollide(VehicleSim *sim,const CollisionGrid *grid);
int vehicleSimTick(VehicleSim *sim,const CollisionGrid *grid,const VehicleSimInput *input);
void vehicleSimGetPosition(const VehicleSim *sim,float position[3]);
void vehicleSimGetState(const VehicleSim *sim,VehicleSimState *state);
#endif
