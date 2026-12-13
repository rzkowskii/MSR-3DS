/* Animated scenery path timers and RNG (MSR.BIN PLANE/TRAFFIC task updates). */
#ifndef MSR_SCENERY_PATH_H
#define MSR_SCENERY_PATH_H
#include <stdint.h>

/* Only +0x3c of the path object is read by the timers: its length in path units. The rest of
 * the object (spline built by the slot-0x17 callbacks) is not decoded here. */
typedef struct { uint8_t pad[0x3c]; float length; } SceneryPath;

/* PLANE timer, 12 bytes, array at [0x8c52acd8], count [0x8c52acd4]. */
typedef struct { float t; float speed; const SceneryPath *path; } SceneryPlaneTimer;

/* TRAFFIC variant, 12 bytes at 0x8c53683c (two of them): only +4 (start) is read. */
typedef struct { uint32_t unknown0; float start; uint32_t unknown8; } SceneryTrafficVariant;

/* TRAFFIC timer, 16 bytes, array at [0x8c536834], count [0x8c536830]. */
typedef struct { float t; float speed; const SceneryPath *path; const SceneryTrafficVariant *variant; } SceneryTrafficTimer;

extern uint32_t sceneryRandSeed;                 /* 0x8c114888 */
void scenerySrand(uint32_t seed);                /* 0x8c02fc34 */
int32_t sceneryRand(void);                       /* 0x8c02fc08: ANSI LCG, (seed >> 16) & 0x7fff */
/* The original's boot seed, srand(RTC second) at 0x8c0103e4. The first call seeds, later calls do nothing. */
void scenerySeedOnce(uint32_t second);

/* paused = [0x8c53b380] (nonzero: no update). */
void sceneryPlaneUpdate(SceneryPlaneTimer *timers, int32_t count, int32_t paused);
void sceneryTrafficUpdate(SceneryTrafficTimer *timers, int32_t count, int32_t paused,
                          const SceneryTrafficVariant variants[2]);

#endif
