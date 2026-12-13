#ifndef MSR_VEHICLE_ORIENT_H
#define MSR_VEHICLE_ORIENT_H
#include <stdint.h>
/* Port of the original car orientation and low-speed handling:
 *   0x8c02bfcc vector length            -> vehicleLength3
 *   0x8c0aa0e8 horizontal speed         -> vehicleHorizontalSpeed
 *   0x8c094f90 matrix orthonormalise    -> vehicleOrthonormalise
 *   0x8c094fce basis rotation by omega  -> vehicleRotateBasis (vehicleIntegrateOrientation = the real call, omega = car+0x4c)
 *   0x8c0ac470 low-speed / stationary hold -> vehicleLowSpeedHold
 * VehicleOrient mirrors the native car record (base 0x8c51f79c, stride 0x508) with native byte offsets; only the
 * fields these functions touch are named, the rest is padding. Units are the game's own (distance per tick).
 * Rows of the matrix are right (+0x00), up (+0x10), forward (+0x20), position (+0x30); each row is 3 floats + pad.
 * The oracle's FIPR/FSRRA are exact IEEE; SH-4 hardware FIPR rounds differently, so on real hardware the original may
 * differ in the last bit from this port. Every FMAC is a rounded multiply followed by a rounded add. */
typedef struct {
    float matrix[16];       /* +0x00 4x4: row0 right, row1 up, row2 forward, row3 position (+0x30..+0x38) */
    float velocity[3];      /* +0x40 +0x44 +0x48 per-tick displacement; +0x40/+0x48 horizontal */
    float angularVelocity[3]; /* +0x4c +0x50 +0x54; +0x50 is the yaw rate, passed as omega to the basis rotation */
    uint8_t pad058[0x210-0x58];
    float field210;         /* +0x210 smoothed value compared against 0.9 / 0.3 by the hold */
    uint8_t pad214[0x320-0x214];
    float steer;            /* +0x320 */
    float pedalA;           /* +0x324 throttle */
    uint8_t pad328[0x340-0x328];
    uint32_t flags;         /* +0x340 bit0 stationary, bit1 yaw at rest; cleared to 0 on every hold call */
} VehicleOrient;            /* sizeof == 0x344 */
_Static_assert(sizeof(VehicleOrient)==0x344,"VehicleOrient size");

/* 0x8c02bfcc: sqrt of the lane-ordered inner product of 3 floats. */
float vehicleLength3(const float v[3]);
/* 0x8c0aa0e8: |(velocity[0], 0, velocity[2])|; exactly 0 when both are zero. */
float vehicleHorizontalSpeed(const VehicleOrient *car);
/* 0x8c094f90: normalise row2; row1 -= (row1.row2)*row2 (dot recomputed per component after the in-place update);
 * normalise row1; row0 = row1 x row2. A zero row gives NaN like the original. m points at the matrix (the car record). */
void vehicleOrthonormalise(VehicleOrient *car);
/* 0x8c0978de: use row1 as the reference when correcting the imported row2. */
void vehicleOrthonormaliseUpFirst(VehicleOrient *car);
/* 0x8c094fce: row2 += omega[0]*row1; row2 += -omega[1]*row0; row1 += omega[2]*row0; then orthonormalise. */
void vehicleRotateBasis(VehicleOrient *car,const float omega[3]);
/* The original call site: 0x8c094fce(car, car+0x4c). */
void vehicleIntegrateOrientation(VehicleOrient *car);
/* 0x8c0ac470: startWord = *(int32_t*)0x8c53b384 (read through 0x8c073ea0); 0 gives hold strength 1.0, otherwise 0.2. */
void vehicleLowSpeedHold(VehicleOrient *car,int32_t startWord);
#endif
