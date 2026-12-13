#ifndef MSR_VEHICLE_MAINSTEP_H
#define MSR_VEHICLE_MAINSTEP_H
#include <stdint.h>
#include "vehicle_tyre.h"
/* vehicle_gearbox.h (through vehicle_drivetrain.h) and vehicle_orient.h both declare vehicleHorizontalSpeed for different struct
 * types: the gearbox copy is renamed here so that both headers can be included together. */
#define vehicleHorizontalSpeed vehicleGearboxHorizontalSpeed
#include "vehicle_drivetrain.h"
#undef vehicleHorizontalSpeed
#include "vehicle_groundfollow.h"
/* Port of the per-car main handling step and its thin physics entry:
 *   0x8c0ab7b8 main handling step (2718 bytes, frame 0xe4, 23 calls)  -> vehicleMainStep
 *   0x8c03c14e per-tick car physics entry (pedal B smoothing, snapshot, main step, wall step) -> vehiclePhysicsStep
 * It composes the verified ports (see the build note below):
 *   vehicle_tyre.c        vehicleTyreWheel (0x8c0e054c, once per wheel), vehicleLogf / vehicleExpf (0x8c0df414 / 0x8c0df234)
 *   vehicle_drivetrain.c  vehicleDrivetrainStep (0x8c0dfd90)           (with vehicle_gearbox.c, vehicle_engine.c, vehicle_drive.c)
 *   vehicle_orient.c      vehicleRotateBasis (0x8c094fce), vehicleLowSpeedHold (0x8c0ac470), vehicleLength3 (0x8c02bfcc)
 *   vehicle_groundfollow.c vehicleGroundFollow (0x8c0aa1ae), vehiclePhysicsEntry (0x8c03c14e driver)
 *
 * BUILD NOTE: vehicle_orient.c and vehicle_gearbox.c both define vehicleHorizontalSpeed (same original 0x8c0aa0e8, different
 * struct types). Link both by compiling vehicle_gearbox.c and vehicle_drivetrain.c with
 *     -DvehicleHorizontalSpeed=vehicleGearboxHorizontalSpeed
 * (no source file is edited). Compile every file with -ffp-contract=off: each multiply is rounded before the following add
 * (SH-4 FMAC), a fused multiply-add changes the result.
 *
 * `car` is the native car record (0x508 bytes, base 0x8c51f79c, stride 0x508) addressed by native byte offsets; it must be
 * 4-byte aligned. The step reads and writes the record exactly like the original: nothing is mirrored except for the
 * drivetrain call (the compact VehicleDrivetrain mirror is filled from the record and written back, round trip exact).
 *
 * WHAT THE STEP DOES, in the original's order (offsets are native car offsets)
 *   0  AI default drivetrain: tuning.aiRearDrive != 0 && +0x418 == 0 && +0x3dc == 0  ->  +0x3dc = 2
 *   1  rubber band power scale p = 1 + K*(s-1), s = driver table +0x44 (K 2.5 for s > 1, else 0.99); brake gain 1+(0.7*0.5)*pedalB;
 *      global load scale 0x8c54c9ec = 1.0, later RB (AI cars: 1 + (1-g)*(af0 + pedalB*af4), g = 0.0 from the stub 0x8c0aeaa2;
 *      human and ghost cars 1.0)
 *   2  snapshots: matrix -> +0x360, displacement -> +0x3a0, the global 3-position history ring 0x8c54c9c8 is shifted and the car
 *      position appended; speed = sqrt(vf^2 + vl^2); axle share 0.5 (all wheels driven, +0x58 cleared) / 1.0 / 0.0
 *   3  standstill timers +0x3f4 +0x3f8, then the slip angle of the rear axle (previous hub midpoints, wheel +0x38)
 *   4  speed sensitive steering of the two front wheels (+0x78 and +0xe4), +0x333 forces a direct copy of +0x320
 *   5  axle grip limits, four calls of vehicleTyreWheel, then the drivetrain (flag = the out frame word +0x4c)
 *   6  linear integration (gravity, force, 0.99 damping while +0x314 == 0), throttle squat torque, torque to angular rates
 *      (+0x4c pitch, +0x50 yaw, +0x54 roll), vehicleLowSpeedHold, small rotation damping, pitch clamp, orientation, pos += v
 *   7  the ground follow, only when no wheel reported "no ground" (out frame word +0x48 == 0)
 *   8  tail: mean ground colour -> +0x3d0, +0x400 decay, +0x3fc = pedal A, global 0x8c51f738 = 0
 * Not modelled: the debug override 0x8c0ac3d0 (only when the word 0x8c114a54 is non zero, 0 in the image) and the errno writes
 * of the log/exp wrappers. */

/* Words the step reads from fixed addresses (data section initial values in the last argument). X(type, member, address, initial bits). */
#define VEHICLE_MAIN_TUNING_FIELDS(X) \
    X(i,aiRearDrive,0x8c0f74e8,0x00000001) X(f,dampLow,0x8c0f745c,0x3f7d70a4) X(i,steerSignFlag,0x8c0f746c,0x00000000) \
    X(f,pitchClamp,0x8c0f7484,0x3ca3d70a) X(f,squatTorque,0x8c0f7488,0xc0a00000) X(f,restSpeed,0x8c0f748c,0x3c23d70a) \
    X(f,restFade,0x8c0f7490,0x3f800000) X(f,lateralDragK,0x8c0f74d8,0x00000000) X(f,torqueDivX,0x8c0f74dc,0x40800000) \
    X(f,torqueDivZ,0x8c0f74e0,0x3f800000) X(f,torqueDivY,0x8c0f74e4,0x3f800000) X(f,steerDecay,0x8c0f1e18,0x3dcccccd) \
    X(f,ctOne,0x8c0f7494,0x3f800000) X(f,ctSlipScale,0x8c0f7498,0x00000000) X(f,ctSlipDead,0x8c0f749c,0x00000000) \
    X(f,ctYawA,0x8c0f74a4,0x3ba3d70a) X(f,ctYawB,0x8c0f74a8,0x3ba3d70a) X(f,ctAnchorZ,0x8c0f74ac,0x00000000) \
    X(f,ctSteerGrip,0x8c0f74b0,0x3db851ec) X(f,ctCounterDead,0x8c0f74b4,0x3d4ccccd) X(f,ctCounterScale,0x8c0f74b8,0x40000000) \
    X(f,ctCounterCap,0x8c0f74bc,0x3f333333) X(f,ctSpeedExp,0x8c0f74c4,0x3f800000) X(i,ctFlags,0x8c0f74c8,0x00000001) \
    X(f,pitchGain,0x8c114a50,0x3fc00000) X(f,aiGripBase,0x8c114af0,0x3e4ccccd) X(f,aiGripPedal,0x8c114af4,0x40400000) \
    X(f,decay400,0x8c1191f4,0x3dcccccd)

typedef struct {
#define VEHICLE_MAIN_DECL_f(n) float n;
#define VEHICLE_MAIN_DECL_i(n) int32_t n;
#define X(t,n,a,d) VEHICLE_MAIN_DECL_##t(n)
    VEHICLE_MAIN_TUNING_FIELDS(X)
#undef X
} VehicleMainTuning;
void vehicleMainDefaultTuning(VehicleMainTuning *t);

/* Inputs the original reads from globals / other modules. */
typedef struct {
    float tickRate;                    /* BSS 0x8c1bb95c: physics ticks per second */
    float driverScale;                 /* the float at 0x8c1a2ae4 + (car+0x414)*0x28c + 0x44 (driver table, rubber band scale) */
    int32_t startWord;                 /* *(int32_t*)0x8c53b384 (read by the low-speed hold through 0x8c073ea0) */
    int32_t gripCondition;             /* 0x8c1a3f34, passed to the tyre model */
    int32_t trackLoaded;               /* [0x8c114898] != 0: a track mesh exists, so the tyre model calls the ground probe */
    VehicleGroundSample ground[4];     /* result of the ground probe 0x8c09a2c4 for wheel 0..3 (an input, see vehicle_tyre.h) */
    VehicleTerrainFn terrain;          /* the ground follow lookup 0x8c099c2c (vehicle_groundfollow.h); NULL skips nothing: required */
    void *terrainCtx;
    const VehicleMainTuning *tune;     /* NULL = the original's initial values */
    const VehicleTyreTuning *tyreTune; /* NULL = the original's initial values */
} VehicleMainWorld;

/* Globals the step writes (BSS) and the engine state table the drivetrain fills. */
typedef struct {
    float loadScale;                   /* 0x8c54c9ec: 1.0 at entry, then RB */
    uint32_t history[9];               /* 0x8c54c9c8: three previous car positions, shifted by one position per call */
    VehicleEngineState table;          /* 0x8c5b82ac (0x8c5b82c8 is table.groundRpm) */
    int32_t stubCounter;               /* 0x8c114aec: incremented by the stub 0x8c0aeaa2 (AI cars) */
    int32_t clearWord;                 /* 0x8c51f738: cleared at exit */
} VehicleMainGlobals;

/* 0x8c0ab7b8. Returns the out frame word +0x48 (1 when a wheel found no ground, then the ground follow was skipped). */
int vehicleMainStep(uint8_t *car,const VehicleMainWorld *world,VehicleMainGlobals *globals);

/* 0x8c03c14e composed with the ported pieces: pedal B smoothing / flag rebuild / matrix snapshot are done by
 * vehiclePhysicsEntry (vehicle_groundfollow.c); the main step is wired as its mainStep callback. `wallStep` is the
 * 0x8c032ac0 callback (not ported here, may be NULL), debugFlag the word 0x8c112198. Returns the main step result
 * (0 when the main step ran with ground, 1 when it reported no ground). */
typedef struct {
    void (*wallStep)(void *car,void *car2,const float prevMatrix[16],void *ctx);
    void (*debugFill)(void *car,const void *table,void *ctx);
    void *ctx;
} VehiclePhysicsCallbacks;
int vehiclePhysicsStep(uint8_t *car,int32_t debugFlag,const void *debugTable,const VehicleMainWorld *world,VehicleMainGlobals *globals,
                       const VehiclePhysicsCallbacks *callbacks);
#endif
