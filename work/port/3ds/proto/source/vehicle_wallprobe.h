#ifndef MSR_VEHICLE_WALLPROBE_H
#define MSR_VEHICLE_WALLPROBE_H
#include <stddef.h>
#include <stdint.h>
/* Port of the car's own per-wheel wall probe (called by the per-tick entry 0x8c03c14e after the main step):
 *   0x8c032ac0 four wheel wall probe      -> vehicleWallProbe
 *   0x8c032a10 probe wrapper              -> vehicleWallProbeWrapper
 *   0x8c097844 4x4 matrix product         -> vehicleWallMatrixMul (the 3x4 part the probe uses)
 * The track wall query 0x8c09ae6e (3198 bytes, a hash-grid walk over track wall edges) is NOT ported: it is the
 * VehicleWallQueryFn interface below. The oracle check replaces it by a scripted hook (hit code, hit point, hit normal),
 * so the check compares every call the original makes to it (arguments bit for bit) and what the original does with the
 * answers. Everything else in the three functions above is the real arithmetic.
 *
 * VehicleWallCar mirrors the native car record (base 0x8c51f79c, stride 0x508) with native byte offsets; only the fields
 * these functions touch are named. The native pointer to the car spec at +0x408 is kept as a 32 bit slot (the original
 * reads it through r4); the host passes the spec explicitly as VehicleWallSpec (native byte offsets +0x288..+0x29c).
 * The original is called as (car, car, prevMatrix) by the caller; the second car argument is the one that is used, the
 * first only supplies the spec pointer, and the third (the 64 byte matrix snapshot) is overwritten and never read.
 * Units are the game's own (distance per tick). Like the other ports every FMAC is a rounded multiply followed by a
 * rounded add and FIPR is the oracle's exact IEEE sum (products rounded, lanes 0..3 summed from 0). The sine and cosine
 * of FSCA are the Ghidra/oracle model (float angle = 2pi*(x&0xffff)/65536 in float arithmetic, double sin/cos rounded to
 * float), not the hardware table. */
typedef struct {
    uint8_t pad00[8];
    float hubY;                  /* +0x08 local y of the wheel box (the 4x4 translation y) */
    uint8_t pad0c[0x1c-0x0c];
    float steer;                 /* +0x1c steering value; wheels 0 and 1 both use wheel 0's value */
    uint8_t pad20[0x64-0x20];
    uint32_t latch;              /* +0x64 bit 0 is the "already in contact" latch; other bits untouched */
    uint8_t pad68[0x6c-0x68];
} VehicleWallWheel;              /* sizeof == 0x6c */
typedef struct {
    float matrix[16];            /* +0x00 rows right, up, forward (+0x20 x, +0x28 z are the heading), position +0x30 +0x34 +0x38 */
    float velocity[3];           /* +0x40 +0x44 +0x48; +0x40 and +0x48 are read (and +0x44 is not) */
    float angular[3];            /* +0x4c +0x50 +0x54; +0x50 (yaw rate) receives the impulse */
    uint8_t pad58[4];
    VehicleWallWheel wheel[4];   /* +0x5c stride 0x6c */
    uint8_t pad20c[0x344-0x20c];
    uint16_t contactFlags;       /* +0x344 word: 2 = glancing wall contact, 4 = head-on; an existing 1 is never replaced */
    uint8_t pad346[2];
    float contactX;              /* +0x348 hit point x, written only while contactFlags != 1 */
    uint8_t pad34c[4];
    float contactZ;              /* +0x350 hit point z, same condition */
    uint8_t pad354[0x3b8-0x354];
    float halfTrack;             /* +0x3b8 wheel x offset magnitude (odd wheels +, even wheels -) */
    float frontZ;                /* +0x3bc wheels 0 and 1 */
    float rearZ;                 /* +0x3c0 wheels 2 and 3 */
    uint8_t pad3c4[0x408-0x3c4];
    uint32_t specSlot;           /* +0x408 native pointer to the car spec (not dereferenced by the port) */
} VehicleWallCar;                /* sizeof == 0x40c */
_Static_assert(sizeof(VehicleWallWheel)==0x6c,"VehicleWallWheel size");
_Static_assert(offsetof(VehicleWallCar,angular)==0x4c,"angular");
_Static_assert(offsetof(VehicleWallCar,wheel)==0x5c,"wheel");
_Static_assert(offsetof(VehicleWallCar,contactFlags)==0x344,"contactFlags");
_Static_assert(offsetof(VehicleWallCar,contactX)==0x348,"contactX");
_Static_assert(offsetof(VehicleWallCar,contactZ)==0x350,"contactZ");
_Static_assert(offsetof(VehicleWallCar,halfTrack)==0x3b8,"halfTrack");
_Static_assert(offsetof(VehicleWallCar,specSlot)==0x408,"specSlot");
_Static_assert(sizeof(VehicleWallCar)==0x40c,"VehicleWallCar size");

typedef struct {
    uint8_t pad000[0x288];
    float hullHalfX;             /* +0x288 whole-car probe half extent along the car x axis */
    uint8_t pad28c[4];
    float hullHalfZ;             /* +0x290 whole-car probe half extent along the heading */
    float wheelHalfX;            /* +0x294 wheel probe half extent */
    uint8_t pad298[4];
    float wheelHalfZ;            /* +0x29c */
} VehicleWallSpec;
_Static_assert(offsetof(VehicleWallSpec,hullHalfX)==0x288,"hullHalfX");
_Static_assert(offsetof(VehicleWallSpec,hullHalfZ)==0x290,"hullHalfZ");
_Static_assert(offsetof(VehicleWallSpec,wheelHalfX)==0x294,"wheelHalfX");
_Static_assert(offsetof(VehicleWallSpec,wheelHalfZ)==0x29c,"wheelHalfZ");

/* Floats read from the data section of MSR.BIN: 0x8c0f1bf4 glance threshold (0.25), 0x8c0f1bf8 yaw gain for a glancing
 * hit, 0x8c0f1bfc yaw gain for a head-on hit, 0x8c0f1c00 yaw cap. The three yaw values are 0.0 in the shipped image
 * (no writer was found), so the yaw impulse is a no-op in the shipped game; the port keeps them as parameters so the
 * arithmetic is verified with non zero values too. */
typedef struct { float glance, yawGlance, yawHead, yawCap; } VehicleWallTune;
extern const VehicleWallTune vehicleWallShippedTune;

/* The native query 0x8c09ae6e(pos, buf, dx, dz, halfX, halfZ): an oriented rectangle at pos (x and z used) with heading
 * (dx,dz) (already normalised by the wrapper), half extents halfX across and halfZ along. Returns a bit mask; only the
 * exact value 2 counts as a hit. On a hit it fills the hit point (native buf+4..+0xc) and the hit normal (buf+0x1c..0x24).
 * `hit` is zeroed before the call (the original zeroes the normal on entry). */
typedef struct { float point[3]; float normal[3]; } VehicleWallHit;
typedef int32_t (*VehicleWallQueryFn)(void *ctx,const float pos[3],float dx,float dz,float halfX,float halfZ,VehicleWallHit *hit);

/* 0x8c032a10(matrix, ext, normalOut, pointOut): ext[0] and ext[2] are the half extents (ext[1] is never read). Builds the
 * heading from matrix +0x20/+0x28, normalises it (length + 1e-7), calls the query at matrix +0x30. Returns 1 on a
 * hit (query result exactly 2) and then copies the normal (if normalOut) and then the point (if pointOut); 0 otherwise
 * with the outputs untouched. */
int32_t vehicleWallProbeWrapper(const float m[16],const float ext[3],float normalOut[3],float pointOut[3],VehicleWallQueryFn query,void *ctx);

/* 0x8c097844(dst, a, b): dst = b composed with a (row vector convention). Only the first three columns of rows 0..2 and
 * of the translation row are written; the fourth column of dst is left untouched, like the original. */
void vehicleWallMatrixMul(float dst[16],const float a[16],const float b[16]);

/* 0x8c032ac0: see the check script header and the receipt for the full description. */
void vehicleWallProbe(VehicleWallCar *car,const VehicleWallSpec *spec,const VehicleWallTune *tune,VehicleWallQueryFn query,void *ctx);
#endif
