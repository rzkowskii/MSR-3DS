#ifndef MSR_VEHICLE_GEARBOX_H
#define MSR_VEHICLE_GEARBOX_H
#include <stdint.h>
#include "vehicle_engine.h"
/* Port of the original gearbox: gear ratio getter 0x8c0aa9be, set gear 0x8c0aa9ca, horizontal speed 0x8c0aa0e8,
 * shift controller 0x8c0aaa24 and automatic shift decision 0x8c0aab34 (which calls the drive torque 0x8c0aa930
 * ported in vehicle_engine.c). Fields mirror the native car record (offsets in the comments); the struct is a compact
 * mirror, not a byte-exact image. The engine block holds +0x21c/+0x220/+0x24c/+0x320 and the +0x40/+0x44/+0x48
 * displacement that both modules share.
 * Gear numbering: -1 reverse, 0 neutral, 1.. forward. The ratio table is indexed gear+1 (index 0 reverse, 1 neutral).
 * The table ends at sixth gear. Automatic shifting evaluates the next ratio only
 * when an upshift is possible. The direct ratio getter requires a valid index. */
typedef struct {
    VehicleEngine engine;      /* +0x21c,+0x220,+0x24c curve,+0x320 steer,+0x40 displacement; driver scale (0x8c1a2b28+idx*0x28c) */
    float forward[3];          /* +0x20 matrix row used as the forward direction */
    int32_t topGear;           /* +0x214 highest gear (upshift needs gear < topGear) */
    int32_t shiftLength;       /* +0x218 shift duration in ticks */
    float ratio[8];            /* +0x22c gear ratios, index = gear+1 */
    int32_t autoFlag;          /* +0x2e0 nonzero: automatic gearbox (reverse button only); zero: sequential buttons */
    int32_t gear;              /* +0x314 current gear, only written directly by the shift logic */
    int32_t targetGear;        /* +0x318 requested gear */
    int32_t shiftTimer;        /* +0x31c shift countdown / clutch timer */
    float throttle;            /* +0x324 pedal A (zeroed by the reverse logic) */
    float brake;               /* +0x328 pedal B (compared with 1.0 by the automatic shift) */
    uint8_t shiftUp;           /* +0x32d shift up button (==1) */
    uint8_t shiftDown;         /* +0x32e shift down / reverse button (==1 sequential, nonzero as signed byte when automatic) */
    float tickRate;            /* global float at 0x8c1bb95c (physics ticks per second, BSS) */
} VehicleGearbox;
float vehicleGearRatio(const VehicleGearbox *car,int idx);          /* 0x8c0aa9be: ratio[idx] */
void vehicleSetGear(VehicleGearbox *car,int gear);                  /* 0x8c0aa9ca */
float vehicleHorizontalSpeed(const VehicleGearbox *car);            /* 0x8c0aa0e8: |(vx,0,vz)| per tick */
void vehicleGearControl(VehicleGearbox *car);                       /* 0x8c0aaa24 */
/* 0x8c0aab34. arg is the fr4 argument (the caller passes the driven wheel rpm); it is divided by the gear ratios. */
void vehicleAutoShift(VehicleGearbox *car,float arg);
#endif
