#ifndef MSR_CAR_SHADING_H
#define MSR_CAR_SHADING_H

#include <stdint.h>
#include <math.h>

/* Clamp the lighting result. Treat invalid NaN inputs as dark. */
static inline float carLightUnit(float x)
{
    if (!(x>0.0f)) return 0.0f;
    return x<1.0f ? x : 1.0f;
}

/* Keep the half-unit bit until integer rounding. Adding 0.5f first can
 * round the float immediately below a tie up to the wrong byte. */
static inline uint8_t carLightByte(float x)
{
    return (uint8_t)(((unsigned)(carLightUnit(x)*510.0f)+1u)/2u);
}

/* Round signed reflection coordinates to 1/4096, ties away from zero.
 * Only the normal signed-short range takes the bounded conversion. */
static inline int16_t carReflectionCoord(float uv)
{
    if (!(fabsf(uv)<=8.0f)) return (int16_t)lroundf(uv*4096.0f);
    const int twice=(int)(uv*8192.0f);
    return (int16_t)(twice>=0 ? (twice+1)/2 : -((1-twice)/2));
}

#endif
