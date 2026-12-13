#ifndef MSR_KUDOS_STYLE_H
#define MSR_KUDOS_STYLE_H
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t points,chains,anchor;
    float accumulator;
} KudosStyle;

/* Reviewed state-machine suffix of 0x8c0531ea (0x8c0532e2..0x8c053428).
 * speedFraction/slip must already have the source normalization and clamp.
 * Eligibility, contact timer and physics-derived inputs remain caller-owned. */
bool kudosStyleStep(KudosStyle *state,float speedFraction,float slip,float refresh,
                     bool contactActive,bool eligible);
#endif
