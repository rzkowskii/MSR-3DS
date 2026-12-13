/* Animated scenery that exists on the disc: TRAIN, PLANE, BIRDS and CLOCK_FACE (queue row V6).
 * State and geometry only, no platform headers (prop_scenery_draw.c does load and draw).
 * Evidence: qa/evidence/V6-animated-scenery.md; reference maths: tools/scenery_anim_ref.c;
 * host test: tools/test_prop_scenery.c. CHOPPER, BOAT, TRAFFIC and SEAGULL have no data and are not built. */
#ifndef MSR_PROP_SCENERY_H
#define MSR_PROP_SCENERY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "effects_vertex.h"
#include "scenery_path.h"

enum {
    PROP_MAX_TRAINS = 4, PROP_MAX_PLANES = 4, PROP_MAX_FLOCKS = 4, PROP_MAX_CLOCKS = 5,
    PROP_MAX_BIRDS = 99,        /* retail accepts a bird count below 100 */
    PROP_MAX_POINTS = 64,
    PROP_BLOB_BYTES = 16384,    /* all splines of one area (the largest area needs under 3 KiB) */
    PROP_MODEL_CORNERS = 96,    /* the disc Train model is 48 */
    PROP_PLANE_QUAD = 6, PROP_PLANE_TRAIL = 42
};

/* Spline kinds in effects/scenery.bin (tools/scenery_pack.py). */
enum { PROP_SPLINE_TRAIN = 1, PROP_SPLINE_PLANE, PROP_SPLINE_BIRDS, PROP_SPLINE_CLOCK_BIG, PROP_SPLINE_CLOCK_SMALL };

typedef struct { float t, speed; int32_t wait, dir; float tmin, tmax; int32_t timer, cars; } PropTrain;
typedef struct { float centre[3], bigLen, smallLen, yaw; } PropClock;
typedef struct { float pos[3], dir[3], off[3], vel[3]; int32_t timer; float pitch, yaw; int32_t frame; } PropBird;
typedef struct { float pos[3], spread, t, speed; int32_t count; } PropFlock;

typedef struct {
    uint32_t blob[PROP_BLOB_BYTES / 4];      /* the file's splines in their on-disc chunk layout */
    const uint8_t *trainPath[PROP_MAX_TRAINS], *planePath[PROP_MAX_PLANES], *birdPath[PROP_MAX_FLOCKS];
    const uint8_t *clockBig[PROP_MAX_CLOCKS], *clockSmall[PROP_MAX_CLOCKS];
    unsigned trains, planes, flockPaths, clocks, bigCount, smallCount;
    EffectVertex model[PROP_MODEL_CORNERS];  /* train, model space; material 0 first, then material 1 */
    uint32_t modelCount[2];

    bool night;
    unsigned flocks;                         /* flocks alive: 0 at night or with 5 or more cars */
    PropTrain train[PROP_MAX_TRAINS];
    SceneryPlaneTimer plane[PROP_MAX_PLANES];
    PropClock clock[PROP_MAX_CLOCKS];
    PropFlock flock[PROP_MAX_FLOCKS];
    PropBird bird[PROP_MAX_FLOCKS][PROP_MAX_BIRDS];
    float flap[10];
} PropScenery;

/* A whole effects/scenery.bin. False (and *s empty) when it is not usable. */
bool propSceneryParse(PropScenery *s, const void *file, size_t size);
/* The one-shot setup after a race load. cars = cars in the race ([0x8c1860f8]). Draws from sceneryRand. */
void propSceneryStart(PropScenery *s, bool night, int cars);
/* Race restart: trains and planes go back to their start, birds carry on, no RNG calls. */
void propSceneryRestart(PropScenery *s);
/* One 30 Hz tick. Do not call while paused ([0x8c53b380]). */
void propSceneryStep(PropScenery *s);

/* Car matrix, rows of 4: right, up, forward, position (0x8c05149c). */
void propSceneryTrainCar(const PropScenery *s, unsigned train, int car, float m[16]);

/* Triangle lists in world space. eye = camera position; farLimit = the view's far distance
 * (150 x IngameDrawDistance, [0x8c1ac43c]); 0 or less: no distance rejection. All return corner counts. */
unsigned propSceneryTrainVerts(const PropScenery *s, const float eye[3], float farLimit, unsigned material,
                               EffectVertex *out, unsigned cap);
unsigned propSceneryBirdVerts(const PropScenery *s, const float eye[3], float farLimit, EffectVertex *out,
                              unsigned cap);
unsigned propSceneryClockVerts(const PropScenery *s, const float eye[3], float farLimit, int hour, int minute,
                               int second, EffectVertex *out, unsigned cap);
/* One plane: the quad and, by day, its trail (*trailCount is 0 at night). Planes are never distance
 * rejected; when any corner is farther than reach (> 0), the whole plane is pulled towards the eye so the
 * caller's far clip keeps it with the same picture. */
void propSceneryPlaneVerts(const PropScenery *s, unsigned plane, const float eye[3], float reach,
                           EffectVertex quad[PROP_PLANE_QUAD], EffectVertex trail[PROP_PLANE_TRAIL],
                           unsigned *trailCount);
#endif
