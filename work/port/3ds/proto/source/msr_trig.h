/* Bit-exact retail sinf/cosf (MSR.BIN 0x8c099b14 / 0x8c099998 and cores). Lane r2-lighting. */
#ifndef MSR_TRIG_H
#define MSR_TRIG_H
/* Returns the value the retail wrapper leaves in fr0. *err (optional) receives the errno the wrapper stores at
 * 0x8c545754: 0x44c if the result is Inf (unreachable from finite input), 0x44d if NaN (any Inf/NaN input), else 0. Inf/NaN input returns the NaN word 0x7f800001. */
float msrSinf(float x,int *err);   /* 0x8c099b14 */
float msrCosf(float x,int *err);   /* 0x8c099998 */
#endif
