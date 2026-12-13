#ifndef MSR_SCENE_FOG_H
#define MSR_SCENE_FOG_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SCENE_FOG_KNOTS = 5,
    SCENE_FOG_ENTRIES = 128,
    SCENE_FOG_CITY = 1,
    SCENE_FOG_SKY = 2,
};

typedef struct {
    uint8_t coefficient[SCENE_FOG_ENTRIES]; /* High byte at each PVR table index. */
    uint32_t rgb;                         /* 0x00RRGGBB */
    uint16_t density;                     /* PowerVR mantissa and signed exponent. */
    uint8_t passes;
} SceneFog;

/* Reproduce the sampling and byte conversion of the source fog curve. */
bool sceneFogTable(uint8_t output[SCENE_FOG_ENTRIES], const float values[2 * SCENE_FOG_KNOTS],
                   unsigned clearNear);
/* Load a fixed scene profile. Failure preserves the previous profile. */
bool sceneFogRead(SceneFog *out, const char *path);
/* Citro3D transmittance for 128 bins followed by the 128 next-minus-current deltas. */
void sceneFogLut(const SceneFog *fog, float near, float far, float output[2 * SCENE_FOG_ENTRIES]);

#endif
