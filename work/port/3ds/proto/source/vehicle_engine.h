#ifndef MSR_VEHICLE_ENGINE_H
#define MSR_VEHICLE_ENGINE_H
/* Port of the original engine torque functions: steer load 0x8c0aa8d8, drive torque curve 0x8c0aa930,
 * engine braking 0x8c0aacb8 and net torque 0x8c0aacfe. Fields mirror the native car record:
 * +0x21c torque scale, +0x220 rev range, +0x24c torque curve (11 knots; knot 11 at +0x278 is read when
 * the normalised rpm is exactly 1.0), +0x320 steer, +0x40/+0x44/+0x48 per-tick displacement; driverScale is
 * the per-driver rubber-band factor at 0x8c1a2b28 + driverIndex*0x28c. Units are the game's own. */
typedef struct {
    float torqueScale,revRange,curve[12];
    float driverScale;
    float steer,displacement[3];
} VehicleEngine;
float vehicleSteerLoad(const VehicleEngine *car);
float vehicleDriveTorque(const VehicleEngine *car,float rpm);
float vehicleBrakeTorque(const VehicleEngine *car,float rpm);
/* sign: the original's third argument; > 0 flips the engine-braking sign before blending. */
float vehicleNetTorque(const VehicleEngine *car,float rpm,float throttle,float sign);
#endif
