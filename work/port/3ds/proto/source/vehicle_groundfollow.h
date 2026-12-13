#ifndef MSR_VEHICLE_GROUNDFOLLOW_H
#define MSR_VEHICLE_GROUNDFOLLOW_H
#include <stdint.h>
/* Port of the original per-tick car entry and ground following:
 *   0x8c099c2c track ground lookup          -> vehicleTerrainLookup (VehicleTerrainFn adapter: vehicleTerrainFromTrack)
 *   0x8c0aa1ae 4-wheel ground following     -> vehicleGroundFollow
 *   0x8c0aa12a derived chassis parameters   -> vehicleDeriveChassis
 *   0x8c03c14e per-tick car physics entry   -> vehiclePhysicsEntry (a driver: calls the main step 0x8c0ab7b8 and the wall step
 *                                              0x8c032ac0 through the VehiclePhysicsHooks callbacks)
 * VehicleGroundCar mirrors the native car record (base 0x8c51f79c, stride 0x508) with native byte offsets; only the fields these
 * functions touch are named, the rest is padding. Units are the game's own (distance per tick).
 * The tick length is the BSS global at 0x8c1bb95c (read as a float); here it is the `step` argument.
 * The oracle's FIPR/FSRRA are exact IEEE; SH-4 hardware FIPR rounds differently, so on real hardware the original may differ in the
 * last bit from this port. Every FMAC is a rounded multiply followed by a rounded add. */
typedef struct {
    float spring;                /* +0x00 of a wheel record (car+0x5c+i*0x6c); wheel 0 and wheel 2 are read by vehicleDeriveChassis */
    uint8_t pad04[0x54-4];
    float radiusOffset;          /* +0x54 added to the terrain height by the ground following */
    uint8_t pad58[0x6c-0x58];
} VehicleGroundWheel;            /* sizeof == 0x6c */
typedef struct {
    float matrix[16];            /* +0x00 rows right, up, forward, position (+0x30 +0x34 +0x38; +0x34 is the height) */
    float velocity[3];           /* +0x40 +0x44 +0x48; +0x44 is the vertical velocity, adjusted by the spring */
    float angular[3];            /* +0x4c +0x50 +0x54; +0x4c and +0x54 are written by the ground following */
    uint8_t pad58[4];
    VehicleGroundWheel wheel[4]; /* +0x5c stride 0x6c */
    uint8_t pad20c[4];
    float smoothedPedalB;        /* +0x210 */
    uint8_t pad214[0x28c-0x214];
    float chassisMass;           /* +0x28c (chassis input of vehicleDeriveChassis) */
    uint8_t pad290[0x2c8-0x290];
    float chassisScale;          /* +0x2c8 */
    uint8_t pad2cc[0x328-0x2cc];
    float pedalB;                /* +0x328 */
    uint8_t pad32c[3];
    uint8_t button32f;           /* +0x32f nonzero sets bit 3 of +0x40c */
    uint8_t pad330[0x360-0x330];
    float axisUp[3];             /* +0x360 dotted with the rebuilt up row -> +0x54 */
    uint8_t pad36c[4];
    float axisForward[3];        /* +0x370 dotted with the rebuilt forward row -> +0x4c */
    uint8_t pad37c[0x3b8-0x37c];
    float halfTrack;             /* +0x3b8 */
    float frontZ;                /* +0x3bc */
    float rearZ;                 /* +0x3c0 */
    float derived3c4;            /* +0x3c4 written by vehicleDeriveChassis */
    float derived3c8;            /* +0x3c8 written by vehicleDeriveChassis */
    uint8_t pad3cc[0x40c-0x3cc];
    uint8_t flags40c;            /* +0x40c rebuilt every tick (bit 3 = button32f) */
    uint8_t pad40d[0x46c-0x40d];
    uint32_t flags46c;           /* +0x46c bit 0 cleared every tick */
} VehicleGroundCar;              /* sizeof == 0x470 */
_Static_assert(sizeof(VehicleGroundWheel)==0x6c,"VehicleGroundWheel size");
_Static_assert(sizeof(VehicleGroundCar)==0x470,"VehicleGroundCar size");

/* The terrain lookup interface 0x8c099c2c(pos, normalOut, surfaceOut) -> height (fr0).
 * pos: world position, only x (pos[0]) and z (pos[2]) are read. Returns the terrain height at (x,z);
 * -10000.0 when no triangle covers the point (normalOut and *surfaceOut then keep the value -1 written to *surfaceOut at entry, normal untouched);
 * 0.0 with normal (0,1,0) when no track is loaded or the lookup is disabled. normalOut receives the unit up-pointing triangle normal,
 * *surfaceOut the triangle's u16 surface id (zero extended) or -1. The ground following ignores both outputs. */
typedef float (*VehicleTerrainFn)(void *ctx,const float pos[3],float normalOut[3],int32_t *surfaceOut);

/* 0x8c099c2c on the native track blob (pointer kept in the BSS global 0x8c114898, disable flag in 0x8c114894; offsets in the blob
 * are relative so the same bytes work on 32 and 64 bit hosts). `track` NULL or `disabled` != 0 selects the no-track path.
 * The blob must be well formed: nothing is bounds checked, like the original. See the check script header for the layout. */
float vehicleTerrainLookup(const uint8_t *track,int32_t disabled,const float pos[3],float normalOut[3],int32_t *surfaceOut);
typedef struct { const uint8_t *track; int32_t disabled; } VehicleTrackRef;
float vehicleTerrainFromTrack(void *ctx,const float pos[3],float normalOut[3],int32_t *surfaceOut); /* ctx = const VehicleTrackRef * */

/* 0x8c0aa1ae: probes the four wheel corners (+-halfTrack, 0.2, front/rear z; odd wheels are +x, wheels 2 and 3 are rear), lifts the car
 * height (+0x34) by the accumulated correction, adjusts +0x44, then rebuilds the up/forward/right rows from the four corners and writes
 * the +0x4c / +0x54 projections. Must be called with the rows non degenerate (a zero row gives NaN like the original). */
void vehicleGroundFollow(VehicleGroundCar *car,float step,VehicleTerrainFn terrain,void *ctx);

/* 0x8c0aa12a: derived chassis parameters car+0x3c4 / +0x3c8 from wheel 0 and wheel 2 spring values, +0x2c8, +0x28c, +0x3bc, +0x3c0. */
void vehicleDeriveChassis(VehicleGroundCar *car,float step);

/* 0x8c03c14e: per-tick entry. Callbacks are the original callees; any may be NULL (skipped). */
typedef struct {
    void (*mainStep)(void *car,void *ctx);                                   /* 0x8c0ab7b8(car) */
    void (*wallStep)(void *car,void *car2,const float prevMatrix[16],void *ctx); /* 0x8c032ac0(car, car, snapshot) */
    void (*debugFill)(void *car,const void *table,void *ctx);                /* 0x8c03c048(car, 0x8c112200), only when debugFlag != 0 */
} VehiclePhysicsHooks;
/* debugFlag is the i32 at 0x8c112198 (0 in the static image); debugTable the table address passed on (0x8c112200). */
void vehiclePhysicsEntry(VehicleGroundCar *car,int32_t debugFlag,const void *debugTable,const VehiclePhysicsHooks *hooks,void *ctx);
#endif
