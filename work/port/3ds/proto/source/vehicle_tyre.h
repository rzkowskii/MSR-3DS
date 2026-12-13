#ifndef MSR_VEHICLE_TYRE_H
#define MSR_VEHICLE_TYRE_H
#include <stdint.h>
/* Port of the original per-wheel suspension and tyre force model:
 *   0x8c0e054c wheel_force(out, car, idx, wheel)  -> vehicleTyreWheel (called by 0x8c0ab7b8 for idx 0..3)
 *   0x8c0df414 logf wrapper (core 0x8c0ebad0)      -> vehicleLogf
 *   0x8c0df234 expf wrapper (core 0x8c0eb958, scale 0x8c0ed2b0) -> vehicleExpf
 * Everything is on native layouts: `car` is the car record (base 0x8c51f79c, stride 0x508), `wheel` is
 * car+0x5c+0x6c*idx, `out` is the 0x50-byte accumulator frame that 0x8c0ab7b8 keeps on its stack (sp+0x94).
 * All byte offsets below are native. Floats are IEEE binary32. The oracle (and this port) round every multiply
 * before the following add (FMAC = rounded product then add) and use exact IEEE FIPR/FSQRT; real SH-4 FIPR rounds
 * differently, so on hardware the original can differ from this port in the last bit.
 *
 * OUT FRAME (read / written)
 *   +0x00..+0x0c u32[4]  ground colour sample per wheel (written; the no-ground colour is car+0x3d0)
 *   +0x14..+0x1c float[3] torque accumulator (added to)        +0x20..+0x28 float[3] world force accumulator (added to)
 *   +0x2c float  driven-wheel load total (+= 0.5*L)            +0x30 front / +0x34 rear nominal axle load (input)
 *   +0x38 float  steering delta (input)    +0x3c float front-axle input for the undriven steer-drag term
 *   +0x40 float  front load multiplier     +0x44 float front drive-split fraction
 *   +0x48 int32 set to 1 when a wheel found no ground      +0x4c int32 cleared when a driven wheel is unloaded
 * WHEEL RECORD
 *   +0x00 spring rate k, +0x04 damper rate, +0x08 compression (written), +0x0c previous compression, +0x10 droop limit,
 *   +0x1c steer (rad, front wheels written back), +0x20 spin angle (wrapped at 20 pi), +0x24 spin rate (-Vf/radius),
 *   +0x2c axle load share, +0x30 lateral stiffness reference, +0x38..+0x40 previous hub position (written),
 *   +0x44 smoothed load, +0x48 ground height without radius, +0x4c/+0x50 slip indicators, +0x54 wheel radius,
 *   +0x5c s16 contact flags (-1 none), +0x68 brake lock accumulator.
 * CAR RECORD fields read: matrix 0x00..0x3f, 0x40/0x48 displacement, 0x58, 0x210, 0x27c..0x2c8, 0x2d4, 0x2d8, 0x2dc,
 * 0x310, 0x314, 0x320, 0x324, 0x328, 0x32c (byte), 0x3b8..0x3c8, 0x3d0, 0x3dc, 0x3fc, 0x400, 0x418.
 * CAR RECORD fields written: 0x290, 0x2f4+4*idx, 0x310, 0x328, 0x3b0, 0x3f8, 0x400, the wheel record.
 * The original also writes errno (0x8c545754) from the log/exp wrappers on infinities and NaNs; the port does not. */

/* The tuning words the original reads from fixed addresses (data section initial values in the last argument).
 * X(type, member, address, initial bits). Integer words are int32. */
#define VEHICLE_TYRE_TUNING_FIELDS(X) \
    X(f,rearLoadK,0x8c0f7454,0x3f333333) X(f,rearLoadHalf,0x8c0f7458,0x3f000000) X(i,steerWriteBack,0x8c0f74cc,0x00000001) \
    X(f,torqueScaleY,0x8c107618,0x3f800000) X(f,torqueScaleX,0x8c10761c,0x3f800000) X(f,fyScale,0x8c107620,0x3f000000) \
    X(f,flongScale,0x8c107624,0x3f000000) X(f,pitchTorque,0x8c107628,0x3f800000) X(i,brakeAbs,0x8c107630,0x00000001) \
    X(f,lockBase,0x8c107634,0x00000000) X(f,lockOverload,0x8c107638,0x3fd9999a) X(f,brakeDecay,0x8c107640,0x3f7851ec) \
    X(f,brakeSpinGain,0x8c107644,0x3cf5c28f) X(f,steerFactorGain,0x8c10764c,0x3f800000) X(f,steerFactorExp,0x8c107650,0x3f800000) \
    X(i,loadMode,0x8c107654,0x00000001) X(f,loadLowpass,0x8c107658,0x3f800000) X(f,loadRefBlend,0x8c10765c,0x00000000) \
    X(f,loadSpread,0x8c107660,0x3f19999a) X(f,stiffMin,0x8c107668,0x3dcccccd) X(f,wheelspinGain,0x8c10766c,0x3f400000) \
    X(f,slipLow,0x8c107670,0x3f4ccccd) X(f,slipHigh,0x8c107674,0x41000000) X(i,stiffVariant,0x8c107678,0x00000002) \
    X(f,steerDrag,0x8c10767c,0x3e19999a) X(i,ellipseVariant,0x8c107680,0x00000000) X(f,pedalBExp,0x8c10768c,0x3f800000) \
    X(f,pedalBMin,0x8c107690,0x3f733333) X(f,ellipseEnable,0x8c107694,0x3f800000) X(f,fyGain,0x8c107698,0x3f800000) \
    X(i,tiltExp,0x8c10769c,0x00000000) X(f,airTorque,0x8c1076a0,0x3dcccccd) X(f,lowLoadForce,0x8c1076a4,0x3be56042) \
    X(f,loadCap,0x8c1076b0,0x4149999a) X(f,gripScale,0x8c1076b8,0x3f7d70a4) X(f,one,0x8c1076d4,0x3f800000) \
    X(f,mph20,0x8c1076d8,0x41a00000) X(f,mph40,0x8c1076dc,0x42200000) X(i,dragSignFlag,0x8c1076f4,0x00000000) \
    X(i,dragEnable,0x8c1076f8,0x00000001) X(f,ellipseW,0x8c1076fc,0x3f19999a) X(f,ellipseA,0x8c107700,0x3f19999a) \
    X(f,lonW,0x8c107704,0x3ecccccd) X(f,lonA,0x8c107708,0x3f4ccccd) X(f,aiScaleA,0x8c10770c,0x3f333333) \
    X(f,aiScaleB,0x8c107710,0x3f800000) X(i,lateralVariant,0x8c114a48,0x00000000) X(f,lateralGain,0x8c114a4c,0x40400000) \
    X(f,throttleAccumGain,0x8c1191f0,0x40a00000) X(f,throttleAccumMix,0x8c1191f8,0x3f800000)

typedef struct {
#define VEHICLE_TYRE_DECL_f(n) float n;
#define VEHICLE_TYRE_DECL_i(n) int32_t n;
#define X(t,n,a,d) VEHICLE_TYRE_DECL_##t(n)
    VEHICLE_TYRE_TUNING_FIELDS(X)
#undef X
    float gripTable[6];     /* 0x8c1076bc: 1.0 .96 .92 .88 .84 .80, indexed by gripCondition%6 (0x8c02fb40 is a remainder routine) */
} VehicleTyreTuning;

/* What the ground probe 0x8c09a2c4 returns for the hub point. The probe is a track-data INPUT: it is a spatial-hash
 * triangle lookup in the track mesh at [0x8c114898] (+ the helper 0x8c099c2c) whose data format needs its own effort.
 * The original first stores -1 to its flags output; on a miss it returns -10000 and leaves the surface word that the
 * caller pre-set to -1, so a miss sample should carry surf = 0xffff. On a hit it writes normal, colour, flags and the
 * 3-bit vertex-flag mask. The port stores the sample's fields exactly as the original stores them. */
typedef struct {
    float normal[3];        /* unit surface normal written to the caller */
    uint32_t rgb;           /* packed vertex colour, becomes out[idx] */
    int32_t flags;          /* triangle flags (the original discards them) */
    uint32_t surf;          /* low 16 bits are stored at wheel+0x5c */
    float height;           /* ground height, or -10000 for no hit */
} VehicleGroundSample;

typedef struct {
    float tickRate;         /* BSS 0x8c1bb95c G: ticks per second (speeds are per tick) */
    float loadScale;        /* BSS 0x8c54c9ec S: global load scale (rubber banding) */
    int32_t trackLoaded;    /* [0x8c114898] != 0: a track mesh exists, so the ground probe is called */
    int32_t gripCondition;  /* [0x8c1a3f34] grip condition (0 = dry); index gripCondition%6 into gripTable */
    const VehicleGroundSample *ground; /* result of 0x8c09a2c4 for this wheel (the probe is an input) */
    const VehicleTyreTuning *tune;     /* NULL = the original's initial values (vehicleTyreDefaultTuning) */
} VehicleTyreWorld;

void vehicleTyreDefaultTuning(VehicleTyreTuning *t);
/* 0x8c0e054c. out/car are native byte buffers (0x50 and 0x508 bytes), wheel = car+0x5c+0x6c*idx. */
void vehicleTyreWheel(uint8_t *out,uint8_t *car,int idx,const VehicleTyreWorld *world);
/* 0x8c0df414 / 0x8c0df234: single-precision log / exp as the game's libm computes them (bit exact). */
float vehicleLogf(float x);
float vehicleExpf(float x);
#endif
