#ifndef MSR_VEHICLE_DRIVETRAIN_H
#define MSR_VEHICLE_DRIVETRAIN_H
#include <stdint.h>
#include "vehicle_gearbox.h"
/* Port of the original engine / drivetrain / gear-state driver 0x8c0dfd90 (1946 bytes, the per-tick call made by the main
 * handling step 0x8c0ab7b8 at 0x8c0abe7a). It composes the verified ports:
 *   vehicle_engine.c   vehicleNetTorque (0x8c0aacfe)
 *   vehicle_gearbox.c  vehicleGearRatio (0x8c0aa9be), vehicleAutoShift (0x8c0aab34), vehicleGearControl (0x8c0aaa24)
 *   vehicle_drive.c    vehicleDriveFactor (0x8c0aae18), vehicleSlipLimit (0x8c0aad70), vehicleWheelDriven (0x8c0ac256)
 * Link vehicle_drivetrain.c with those three files (not vehicle_orient.c: it defines vehicleHorizontalSpeed too).
 *
 * VehicleDrivetrain mirrors the native car record (base 0x8c51f79c, stride 0x508) with the native offset of every
 * field in the comments; it is a compact mirror, not a byte-exact image. The gearbox block already holds the shared
 * fields (displacement +0x40, forward row +0x20, +0x214..+0x22c, +0x2e0, +0x314/+0x318/+0x31c, pedals +0x324/+0x328,
 * buttons +0x32d/+0x32e, tick rate global 0x8c1bb95c); the engine block inside it holds +0x21c/+0x220/+0x24c/+0x320 and
 * the driver scale 0x8c1a2b28 + (car+0x414)*0x28c. That one driver float is also the "model table +0x44" float the
 * original reads (0x8c1a2ae4 + idx*0x28c + 0x44 is the same address), so there is one field for both uses.
 * Units are the game's own. Every FMAC is a rounded multiply followed by a rounded add; the oracle's FIPR/FSRRA are exact
 * IEEE (SH-4 hardware FIPR rounds differently, so the original may differ by an ulp on a console). */
typedef struct {
    VehicleGearbox gearbox;   /* engine curve and torque scale, driver scale, displacement +0x40, forward row +0x20, gears, pedals, tick rate */
    float right[3];           /* +0x00 matrix row 0, dotted with the displacement to give the lateral speed */
    float wheelRadius;        /* +0x188 (circumference = 2*pi*this) */
    float field160;           /* +0x160 launch assist factor */
    float field28c;           /* +0x28c launch assist factor (mass-like) */
    float launchBase;         /* +0x2a8 */
    float launchMul;          /* +0x2ac */
    float tractionMul;        /* +0x2b4 multiplier for the +0x58 coefficient */
    float wheelSpin[4];       /* +0x2f4 per-wheel angular speed averaged over the driven wheels */
    float tractionCoef;       /* +0x58 output: launch/traction coefficient */
    float engineRpmOut;       /* +0x304 output: engine rpm */
    float engineRpm;          /* +0x308 engine rpm state (read at entry, written back) */
    float groundRpm;          /* +0x30c output: wheel-locked engine rpm (E[7]) */
    float driveAccel;         /* +0x310 output: signed per-tick^2 longitudinal acceleration (negative = forward gear) */
    uint8_t clutchButton;     /* +0x32c nonzero: engine decoupled from the wheels */
    int32_t drivetrain;       /* +0x3dc 0 all wheels, 1 front pair, 2 rear pair */
    float launchState;        /* +0x3f4 read, and set to 1.0 when the clutch factor exceeds 0.1 and this is above 0 */
    float launchInput;        /* +0x3f8 scales the input: 5 + 10*this */
    int32_t carType;          /* +0x418 0: the +0x58 coefficient is capped at 0.1 */
    struct {
        float spin;           /* +0x5c+0x6c*i +0x24 driven-wheel spin target, blended toward the engine-implied speed */
        float accumA;         /*              +0x4c  += 0.5*x */
        float accumB;         /*              +0x50  += x */
    } wheel[4];
} VehicleDrivetrain;

/* The engine-state table at 0x8c5b82ac (10 floats, 40 bytes, zeroed then filled every call). groundRpm is the global
 * 0x8c5b82c8 that 0x8c0aae18 reads. */
typedef struct {
    float circumference;      /* +0x00 2*pi*radius */
    float radius;             /* +0x04 */
    float diameter;           /* +0x08 */
    float speed;              /* +0x0c sqrt(forward^2 + lateral^2) per tick */
    float revPerTick;         /* +0x10 */
    float roadRpm;            /* +0x14 (revPerTick*tickRate)*60 */
    float torque;             /* +0x18 */
    float groundRpm;          /* +0x1c roadRpm * ratio (0x8c5b82c8) */
    float ratio;              /* +0x20 gear ratio read BEFORE the shift logic of this call runs */
    float driveForce;         /* +0x24 torque*ratio/radius */
} VehicleEngineState;

/* 0x8c0dfd90(car, flag, fr4 unused, fr5 = input). flag is r5 (the main step passes 1); input is the float the main step
 * computes (dead-zoned, scaled by 5+10*launchInput and clamped to 1, it only feeds the clutch factor term).
 * Feeds supplied to the drive factor 0x8c0aae18 by this function (the drive report asked the caller for these):
 *   groundRpm = table->groundRpm just written, engineRpm = car+0x308 at entry, wheelAvg = mean of wheelSpin[] over the
 *   driven wheels, lateral = dot(right, displacement), speedSq = forward^2 + lateral^2, pedal = car+0x324 at entry.
 * Preconditions: gear and targetGear in -1..5 (the ratio table has 8 entries; the original reads past it).
 * Side effects: all the output fields above, gearbox gear/targetGear/shiftTimer/throttle (the gear logic may zero the pedal),
 * wheel[i].spin/accumA/accumB for driven wheels, and *table. Nothing else is written. */
void vehicleDrivetrainStep(VehicleDrivetrain *car, VehicleEngineState *table, int flag, float input);
#endif
