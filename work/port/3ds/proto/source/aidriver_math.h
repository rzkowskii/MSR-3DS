#ifndef MSR_AIDRIVER_MATH_H
#define MSR_AIDRIVER_MATH_H
/* Single-precision maths of the retail SH-4 runtime library, ported for bit-exact AI code.
 * Every function names the original entry point. Compile with -ffp-contract=off: the
 * original FMAC is modelled as a rounded multiply followed by a rounded add, which is what
 * the project oracle executes (the SH-4 hardware FMAC rounding is not established). */
#include <stdint.h>

float aiMsrRemQuo(float x, float y, int32_t *quotient); /* 0x8c0eb864 */
float aiMsrFmod(float x, float y);                      /* 0x8c0ec580 */
float aiMsrSin(float x);                                /* 0x8c099b14 -> 0x8c0df044 */
float aiMsrCos(float x);                                /* 0x8c099998 -> 0x8c0def3c */
float aiMsrAtan(float x);                               /* 0x8c0ed0cc */
float aiMsrAtan2(float y, float x);                     /* 0x8c0df1e4 -> 0x8c0eb80c */
float aiMsrLdexp(float x, int32_t n);                   /* 0x8c0ed2b0 */
float aiMsrRadTo4096(float radians);                    /* 0x8c09da06 */
float aiMsr4096ToRad(float units);                      /* 0x8c09d9ee */
float aiMsrSqrt(float x);                               /* FSQRT */
int32_t aiMsrFtrc(float x);                             /* FTRC (saturating off-range) */

/* The library wrappers also store an errno-like code (0x44c or 0x44d) at 0x8c545754 when the
 * result is infinite or NaN. The port reports it through this global instead. */
extern int32_t aiMsrErrno;
#endif
