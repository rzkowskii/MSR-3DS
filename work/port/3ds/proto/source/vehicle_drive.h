#ifndef MSR_VEHICLE_DRIVE_H
#define MSR_VEHICLE_DRIVE_H
#include <stdint.h>
/* Port of the original drive-factor chain and tyre/suspension helpers:
 *   0x8c0aad44 clutch slip, 0x8c0aae18 drive factor, 0x8c0aad70 slip limiter, 0x8c0ac284 soft knee,
 *   0x8c0ac2d2 signed soft limiter, 0x8c0ac256 driven-wheel predicate, 0x8c0ac6b2 spring force,
 *   0x8c0ac654 road-bump hash.
 * VehicleDrive mirrors only the car-record fields these functions read (native offsets in the comments);
 * it is not the whole 0x508-byte record. Units are the game's own. Products feeding an SH-4 FMAC are rounded
 * before the add (the oracle does the same); the oracle's FIPR is exact IEEE sequential, not SH-4 hardware. */
typedef struct {
    int32_t gear;          /* +0x314 current gear: <0 not in gear, 0 neutral, >=1 gears */
    int32_t drivetrain;    /* +0x3dc 0 all wheels, 1 front pair, 2 rear pair (anything else = all) */
    float launchGain;      /* +0x3f4 launch boost gain, 0 disables the launch term */
    float damperScale;     /* +0x2c4 scales the damper (velocity) term of the spring force */
    float springScale;     /* +0x2c8 scales the spring (compression) term of the spring force */
    float forwardAxis[3];  /* +0x20 matrix row 2 */
    float displacement[3]; /* +0x40 per-tick displacement */
} VehicleDrive;
/* Wheel record fields read by 0x8c0ac6b2 (offsets inside the wheel record). */
typedef struct {
    float springRate;      /* +0x00 */
    float damperRate;      /* +0x04 */
    float position;        /* +0x08 current wheel/suspension reference height */
    float previous;        /* +0x0c same quantity one tick ago */
} VehicleWheelSpring;
/* 0x8c0aad44: groundRpm = global float at 0x8c5b82c8 (BSS), engineRpm = car+0x308. Result 0..1. */
float vehicleClutchSlip(float groundRpm,float engineRpm);
/* 0x8c0aae18: r4 car, fr4 engineRpm (car+0x308), fr5 wheelAvg (mean car+0x2f4+4i over driven wheels, NaN when none),
 * fr6 lateral (dot(car+0x00,car+0x40)), fr8 speedSq (fwd^2+lat^2), fr10 pedal (car+0x324); groundRpm = [0x8c5b82c8].
 * Result is not clamped when the launch term applies (can exceed 1). */
float vehicleDriveFactor(const VehicleDrive *car,float groundRpm,float engineRpm,float wheelAvg,float lateral,float speedSq,float pedal);
/* 0x8c0aad70: signed saturating limiter of (a-b) with scale 300*c (global 0x8c107600 = 300.0), knee 0.8 width 0.4. */
float vehicleSlipLimit(float a,float b,float c);
/* 0x8c0ac284: soft knee: x below knee, cubic blend, 1.0 above knee+width. */
float vehicleSoftClamp(float x,float knee,float width);
/* 0x8c0ac2d2: sign(x)*s*softClamp(|x|/s); 0 when s*s < 1e-5. */
float vehicleSoftLimit(float x,float s,float knee,float width);
/* 0x8c0ac256: 1 if wheel idx is driven (drivetrain 1: idx<2, 2: idx>=2, else all). */
int vehicleWheelDriven(const VehicleDrive *car,int idx);
/* 0x8c0ac6b2: max(0, damperTerm + springScale*springTerm); x = ground height (fr4). */
float vehicleSpringForce(const VehicleDrive *car,const VehicleWheelSpring *wheel,float x);
/* 0x8c0ac654: pos[0] = x, pos[2] = z (pos[1] unused); 0.005 * sum of four truncation-fractions. */
float vehicleBumpHeight(const float pos[3]);
#endif
