#ifndef MSR_CAR_POSE_H
#define MSR_CAR_POSE_H
#include <stdint.h>
/* Player car draw pose, ported from the original car draw routine 0x8c0371c4 (see qa/CARPOSE.md).
 *
 * Conventions of the original (all matrices are 16 floats, ROW-VECTOR form: rows 0..2 are the basis axes, row 3 the
 * translation, a point p maps to p.x*row0 + p.y*row1 + p.z*row2 + row3; words 3/7/11/15 are the w column):
 *   car record  native 0x508-byte record, matrix at +0x00..+0x3f (row0 right, row1 up, row2 BACK, row3 position +0x30/+0x34/+0x38),
 *               wheel record k at +0x5c + 0x6c*k (k = 0 FL, 1 FR, 2 RL, 3 RR): +0x08 hub height in the car frame,
 *               +0x1c steer angle (rad), +0x20 spin angle (rad); car +0x210 smoothed brake pedal, +0x3b8 half track,
 *               +0x3bc front axle z, +0x3c0 rear axle z.
 *   wheel local matrices (built by 0x8c0371c4 at 0x8c03727a..0x8c037b40, once per frame, before any draw):
 *     spin[k]  steer + spin, at the hub (+-half track, wheel +0x08, axle z)           -> wheel tyre/rim (car+0x488[k]) and disc (car+0x4a8[k])
 *     steer[k] steer only, hub moved along its own x by -+0.03 (0.01 while car+0x210 > 0.05) -> brake caliper (car+0x498[k])
 *   draw matrix of a wheel part = carPoseCompose(spin[k] or steer[k], car)  (0x8c097844), the body uses the car matrix itself
 *   (0x8c0dcb90(car, car+0x480) after the routine forces car +0x0c/+0x1c/+0x2c = 0 and +0x3c = 1). */

/* Native offsets */
enum { CAR_POSE_WHEEL0=0x5c, CAR_POSE_WHEEL_STRIDE=0x6c };

/* 0x8c097844(dst, parent, child): dst rows 0..2 = child rows 0..2 expressed in the parent basis, dst row 3 = parent row 3 +
 * child row 3 in the parent basis. Words 3, 7, 11, 15 of dst are NOT written (as in the original). Bit exact to the oracle. */
void carPoseCompose(float dst[16],const float parent[16],const float child[16]);

/* The per-wheel part of 0x8c0371c4 for wheel k (0..3) of the native car record. Writes the 12 words the original writes
 * (0..2, 4..6, 8..10, 12..14) of spin and steer bit exactly; words 3/7/11/15 are set to 0,0,0,1 (the original copies stale
 * scratch words there that nothing reads). Either output may be NULL. */
void carPoseWheelLocal(const uint8_t *car,int k,float spin[16],float steer[16]);

/* All eight wheel local matrices in the order of the original loop (wheel 0..3). */
void carPoseWheelsLocal(const uint8_t *car,float spin[4][16],float steer[4][16]);

/* The body matrix the original draws with: the record's 4x4 with the w column forced to (0,0,0,1). The routine also stores
 * those four words into the record; carPoseForceW does that store (bit exact) if a caller wants the record identical. */
void carPoseBody(const uint8_t *car,float body[16]);
void carPoseForceW(uint8_t *car);

/* Mesh adaptation (3DS side, not original code). prepare_car.py writes vertices m = (-(x+cx), y+cy-low, -(z+cz)) of the source
 * part (x,y,z = source vertex, c = source part centre, low = minimum source y over body and wheels). `origin` is the 3DS mesh
 * coordinate of the point the original draws the part around (body: (0,-low,0); wheel part: its re-based hub, see
 * tools/carpose_parts.py). Produces the citro3d C3D_Mtx float layout (m[row*4 + 3 - col], column vectors) of the model matrix
 * that maps mesh vertex m to the world point the original draws: world = (-(m.x-o.x))*R0 + (m.y-o.y)*R1 + (-(m.z-o.z))*R2 + R3,
 * where R = `pose` in row-vector form. */
void carPoseMeshMatrix(const float pose[16],const float origin[3],float c3d[16]);

typedef struct {
    float low;            /* minimum source y over the selected body and wheel parts (carpose_parts.txt) */
    float wheelOrigin[4][3]; /* 3DS mesh coordinates of the re-based origin of WFL, WFR, WBL, WBR */
} CarPoseParts;

typedef struct {
    float body[16];       /* C3D_Mtx layout model matrices, world space (multiply by the view matrix) */
    float wheel[4][16];
    float spinWorld[4][16];  /* row-vector world matrices of the spinning parts (tyre/rim, disc) */
    float steerWorld[4][16]; /* row-vector world matrices of the caliper parts */
} CarPose;

/* Builds every matrix the original builds for one frame, from the native record, plus the mesh adapted C3D matrices. */
void carPoseBuild(const uint8_t *car,const CarPoseParts *parts,CarPose *out);

/* Loads carpose_parts.txt ("MSRCP1", then "low <f>", then four "wheel <name> <x> <y> <z>" lines in WFL, WFR, WBL, WBR order).
 * Returns 0 on success. */
int carPosePartsLoad(CarPoseParts *parts,const char *path);
int carPosePartsLoadChecked(CarPoseParts *parts,const char *path,const uint32_t *expectedHash);
#endif
