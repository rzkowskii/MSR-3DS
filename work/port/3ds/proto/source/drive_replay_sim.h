#ifndef MSR_DRIVE_REPLAY_SIM_H
#define MSR_DRIVE_REPLAY_SIM_H
#include <stdbool.h>
#include "race.h"
#include "route.h"
/* Scripted diagnostic driver tuned for the ORIGINAL ported handling (vehicle_sim.c), not retail AI.
 * It only produces pad inputs (steer, pedal) for the same physics a human drives; it never moves the car.
 * See qa/REPLAYDRIVER.md for the tuning evidence (qa/VEHICLE-GRIP.md skidpad) and measured lap times.
 *
 * Differences from drive_replay.c (calibrated to the removed stand-in physics) (queue C4):
 *  - speed sensitive steer law: steer = wanted curvature / driveReplaySimSteerGain(v) (skidpad table),
 *    clamped to the stable limit |steer| <= stableK / v (about 6.5 / v; beyond it the rear lets go);
 *  - a precomputed speed profile on the lane path (lateral limit + braking backward pass) instead of the
 *    instantaneous pure pursuit curvature;
 *  - a pedal law for the non linear throttle (hold pedal plus proportional terms, proportional brake). */

#define DRIVE_REPLAY_SIM_MAX_SAMPLES 2048

typedef struct {
    float laneOffset;     /* metres from the route polyline, same convention as driveReplayInput:
                             + moves toward the decreasing yaw side (-x when travelling +z) */
    float sampleSpacing;  /* path resampling step in metres (1.0) */
    float curvWindow;     /* half chord of the three point curvature estimate in metres (8) */
    int   curvSmooth;     /* moving average half width in samples applied to the curvature (6) */
    float latAccel;       /* planned lateral acceleration in m/s^2 (steady stable limit measured 1.8 g) */
    float brakeDecel;     /* planned braking deceleration in m/s^2 (measured mean 1.32 g from 20 to 5 m/s) */
    float vmax;           /* m/s cap of the profile */
    float lookBase;       /* pure pursuit look ahead = lookBase + lookPerSpeed * v (m) */
    float lookPerSpeed;
    float previewTime;    /* s: target speed = min of the profile over [s, s + v*previewTime + previewBase] */
    float previewBase;    /* m */
    float stableK;        /* |steer| <= stableK / v (6.5) */
    float holdPedal;      /* pedal that roughly holds speed (skidpad: 0.5 .. 0.65) */
    float throttleGain;   /* pedal per m/s below target */
    float coastBand;      /* m/s above target that are handled by lifting off (pedal holdPedal .. 0) */
    float brakeGain;      /* brake pedal per m/s above target + coastBand */
    float tickRate;       /* physics ticks per second of the car being driven (30 retail race, qa/TICKRATE.md). The car's steering
                           * lock is a function of the PER TICK speed (0x8c0ab7b8: limit = k / |v per tick|, ctSpeedExp 1.0), so the
                           * 60 Hz gain table is read at v * 60 / tickRate. stableK is in the same 60 Hz units. */
} DriveReplaySimConfig;

typedef struct {
    DriveReplaySimConfig config;
    unsigned count;
    float spacing;        /* actual spacing = length / count */
    float length;
    float x[DRIVE_REPLAY_SIM_MAX_SAMPLES], z[DRIVE_REPLAY_SIM_MAX_SAMPLES];
    float curvature[DRIVE_REPLAY_SIM_MAX_SAMPLES];   /* signed, + = turning toward increasing yaw */
    float speed[DRIVE_REPLAY_SIM_MAX_SAMPLES];       /* planned speed profile m/s */
    unsigned lastIndex;
    int haveIndex;
} DriveReplaySim;

typedef struct {
    float profileSpeed, targetSpeed;
    bool steeringClipped, dynamicSteeringClipped, previewReducedPedal, atSpeedCap;
} DriveReplaySimObservation;

void driveReplaySimConfigDefault(DriveReplaySimConfig *config);
/* Diagnostic controller calibration for the actual simulation tick rate. */
void driveReplaySimConfigForRate(DriveReplaySimConfig *config, float tickRate);
/* Curvature (1/m) per unit of steer at speed v (m/s), from the skidpad of qa/VEHICLE-GRIP.md section 1. */
float driveReplaySimSteerGain(float speed);
/* Largest |steer| that stays in the stable range at speed v: min(1, stableK / v). */
float driveReplaySimSteerLimit(float speed, float stableK);
/* Resample the lane path, estimate curvature, build the speed profile. 0 = ok, non zero = route unusable. */
int driveReplaySimInit(DriveReplaySim *sim, const Route *route, const DriveReplaySimConfig *config);
/* Nearest path sample index to (x, z) (local search after the first call). */
unsigned driveReplaySimLocate(DriveReplaySim *sim, float x, float z);
/* Pedal law alone: wanted speed and current speed -> pedal in [-1, 1]. */
float driveReplaySimPedal(const DriveReplaySimConfig *config, float target, float speed);
/* One tick: steer in the Race.yaw convention (+ increases yaw), pedal +1..0 throttle, 0..-1 brake. */
void driveReplaySimInput(DriveReplaySim *sim, const Race *race, float *steer, float *pedal);
/* The same controller step with optional pre-tick diagnostics. */
void driveReplaySimInputObserved(DriveReplaySim *sim, const Race *race, float *steer, float *pedal,
                                 DriveReplaySimObservation *observation);
#endif
