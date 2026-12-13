/* Animated scenery path timers (PLANE, TRAFFIC) and the game RNG, ported from MSR.BIN.
 * See scenery_path.h and lanes/2.4/README.md. Compile with -ffp-contract=off. */
#include "scenery_path.h"

uint32_t sceneryRandSeed; /* 0x8c114888, 0 in the image */

void scenerySrand(uint32_t seed) { sceneryRandSeed = seed; }   /* 0x8c02fc34 */

void scenerySeedOnce(uint32_t second)
{
    static int seeded;
    if (!seeded) scenerySrand(second);
    seeded = 1;
}

int32_t sceneryRand(void)                                       /* 0x8c02fc08 */
{
    sceneryRandSeed = sceneryRandSeed * 0x41c64e6du + 12345u;
    return (int32_t)((sceneryRandSeed >> 16) & 0x7fff);
}

void sceneryPlaneUpdate(SceneryPlaneTimer *timers, int32_t count, int32_t paused)   /* 0x8c04b660 */
{
    int32_t i;
    if (paused != 0 || count <= 0) return;
    for (i = 0; i < count; i++) {
        float t = timers[i].t + timers[i].speed;
        float len = timers[i].path->length;
        timers[i].t = t;
        if (t > len) timers[i].t = t - len;       /* a single wrap per tick */
    }
}

void sceneryTrafficUpdate(SceneryTrafficTimer *timers, int32_t count, int32_t paused,
                          const SceneryTrafficVariant variants[2])                    /* 0x8c0511e6 */
{
    int32_t i;
    if (paused != 0 || count <= 0) return;
    for (i = 0; i < count; i++) {
        float t = timers[i].t + timers[i].speed;
        float limit = timers[i].path->length - timers[i].variant->start;
        timers[i].t = t;
        if (t > limit) {
            int32_t r = sceneryRand();
            int32_t sel = r >= 0 ? (r & 1) : -((-r) & 1);   /* signed r % 2 as compiled */
            timers[i].variant = &variants[sel];
            timers[i].t = variants[sel].start;
        }
    }
}
