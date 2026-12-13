#ifndef MSR_PORTMATH_H
#define MSR_PORTMATH_H
/* Deterministic float math for the port (x-walldrift lane).
 *
 * Platform libm transcendental functions are not bit-identical: macOS libm and newlib (devkitARM)
 * differ by an ulp on ordinary arguments (e.g. atan2f(0x40e8e480, 0x4098b300) is 0x3f7d8e20 on macOS
 * and 0x3f7d8e1f in newlib; the latter is the correctly rounded one). Host checks and the 3DS build
 * then diverge as soon as such a value feeds a feedback loop (wall riding amplifies it).
 *
 * These replacements use only IEEE-754 double +, -, *, / and sqrt (correctly rounded on every target),
 * no libm transcendental and no extended precision, so the host (arm64/x86-64, SSE2) and ARM11 VFPv2
 * produce the same bits when compiled with -ffp-contract=off. Results are within 1 ulp of the exact value
 * (usually correctly rounded). They are not the original game's math (SH-4 FSCA/FSRRA tables); they only
 * make the port reproducible across builds. Header-only so existing host check commands need no new file.
 * pmSinf/pmCosf reduce with a three-part pi/2: accurate for |x| < 2^20 rad, deterministic (less accurate) beyond. */
#include <stdint.h>
#include <string.h>

static inline double pmBits2d(uint64_t u) { double d; memcpy(&d, &u, sizeof d); return d; }
static inline uint64_t pmD2bits(double d) { uint64_t u; memcpy(&u, &d, sizeof u); return u; }
static inline int pmIsNan(double x) { return x != x; }
static inline double pmFabs(double x) { return pmBits2d(pmD2bits(x) & 0x7fffffffffffffffull); }
static inline double pmCopysign(double x, double s) { return pmBits2d((pmD2bits(x) & 0x7fffffffffffffffull) | (pmD2bits(s) & 0x8000000000000000ull)); }
/* round to nearest integer (ties away), |x| < 2^52 */
static inline double pmRint(double x) { double a = pmFabs(x); double r = (double)(int64_t)(a + 0.5); return pmCopysign(r, x); }

/* sin/cos of r with |r| <= pi/4 (Taylor, truncation < 1e-18) */
static inline double pmKSin(double r)
{
    if (pmFabs(r) < 7.450580596923828e-09) return r;
    double z = r * r, p = 0;
    static const double c[] = { -1.0/6, 1.0/120, -1.0/5040, 1.0/362880, -1.0/39916800, 1.0/6227020800.0,
                                -1.0/1307674368000.0, 1.0/355687428096000.0, -1.0/121645100408832000.0 };
    for (int i = 8; i >= 0; i--) p = p * z + c[i];
    return r + r * z * p;
}
static inline double pmKCos(double r)
{
    if (pmFabs(r) < 7.450580596923828e-09) return 1.0;
    double z = r * r, p = 0;
    static const double c[] = { -1.0/2, 1.0/24, -1.0/720, 1.0/40320, -1.0/3628800, 1.0/479001600,
                                -1.0/87178291200.0, 1.0/20922789888000.0, -1.0/6402373705728000.0 };
    for (int i = 8; i >= 0; i--) p = p * z + c[i];
    return 1.0 + z * p;
}
/* x = n*pi/2 + r, returns n mod 4 */
static inline int pmReduce(double x, double *r)
{
    const double inv = 6.36619772367581382433e-01;            /* 2/pi */
    const double p1 = 1.57079632673412561417e+00;             /* first 33 bits of pi/2 */
    const double p2 = 6.07710050630396597660e-11;             /* next 33 bits */
    const double p3 = 2.02226624879595063154e-21;             /* tail */
    if (pmFabs(x) < 0.78539816339744830962) { *r = x; return 0; }
    double n = pmRint(x * inv);
    *r = ((x - n * p1) - n * p2) - n * p3;
    return (int)((int64_t)n & 3);
}
static inline float pmSinf(float xf)
{
    double x = xf, r;
    if (pmIsNan(x) || pmFabs(x) == 1.0/0.0) return (xf - xf) / (xf - xf);
    switch (pmReduce(x, &r)) { case 0: return (float)pmKSin(r); case 1: return (float)pmKCos(r);
                               case 2: return (float)-pmKSin(r); default: return (float)-pmKCos(r); }
}
static inline float pmCosf(float xf)
{
    double x = xf, r;
    if (pmIsNan(x) || pmFabs(x) == 1.0/0.0) return (xf - xf) / (xf - xf);
    switch (pmReduce(x, &r)) { case 0: return (float)pmKCos(r); case 1: return (float)-pmKSin(r);
                               case 2: return (float)-pmKCos(r); default: return (float)pmKSin(r); }
}
/* atan(t) for 0 <= t <= 1 */
static inline double pmKAtan(double t)
{
    const double pi6 = 5.23598775598298873077e-01, sqrt3 = 1.73205080756887729353;
    double base = 0;
    if (t > 0.26794919243112270647) { t = (t * sqrt3 - 1.0) / (sqrt3 + t); base = pi6; }
    if (pmFabs(t) < 7.450580596923828e-09) return base + t;
    double z = t * t, p = 0;
    for (int k = 15; k >= 1; k--) p = p * z + ((k & 1) ? -1.0 : 1.0) / (2 * k + 1);
    return base + (t + t * z * p);
}
static inline float pmAtan2f(float yf, float xf)
{
    const double pi = 3.14159265358979311600e+00, pi2 = 1.57079632679489655800e+00;
    double y = yf, x = xf;
    if (pmIsNan(x) || pmIsNan(y)) return xf + yf;
    double ay = pmFabs(y), ax = pmFabs(x), inf = 1.0 / 0.0, a;
    if (ay == 0) a = (pmD2bits(x) >> 63) ? pi : 0;                  /* atan2(+-0, x) */
    else if (ax == 0) a = pi2;
    else if (ax == inf && ay == inf) a = (pmD2bits(x) >> 63) ? 3 * pi / 4 : pi / 4;
    else if (ax == inf) a = (pmD2bits(x) >> 63) ? pi : 0;
    else if (ay == inf) a = pi2;
    else {
        a = ay <= ax ? pmKAtan(ay / ax) : pi2 - pmKAtan(ax / ay);
        if (pmD2bits(x) >> 63) a = pi - a;
    }
    return (float)pmCopysign(a, y);
}
static inline float pmHypotf(float xf, float yf)
{
    double x = xf, y = yf, inf = 1.0 / 0.0;
    if (pmFabs(x) == inf || pmFabs(y) == inf) return (float)inf;
    if (pmIsNan(x) || pmIsNan(y)) return xf + yf;
    return (float)__builtin_sqrt(x * x + y * y);                    /* float squares are exact in double */
}
/* log(x), x > 0 finite */
static inline double pmKLog(double x)
{
    uint64_t u = pmD2bits(x);
    int e = (int)((u >> 52) & 0x7ff);
    if (e == 0) { x *= 18014398509481984.0; u = pmD2bits(x); e = (int)((u >> 52) & 0x7ff) - 54; }
    e -= 1023;
    double m = pmBits2d((u & 0x000fffffffffffffull) | 0x3ff0000000000000ull);
    if (m > 1.41421356237309514547) { m *= 0.5; e++; }
    double s = (m - 1.0) / (m + 1.0), z = s * s, p = 0;
    for (int k = 12; k >= 1; k--) p = p * z + 1.0 / (2 * k + 1);
    const double ln2hi = 6.93147180369123816490e-01, ln2lo = 1.90821492927058770002e-10;
    return e * ln2hi + (2 * s + 2 * s * z * p + e * ln2lo);
}
/* exp(z), |z| < 700 */
static inline double pmKExp(double z)
{
    const double ln2hi = 6.93147180369123816490e-01, ln2lo = 1.90821492927058770002e-10, inv = 1.44269504088896338700;
    double n = pmRint(z * inv), r = (z - n * ln2hi) - n * ln2lo, p = 0;
    for (int k = 20; k >= 1; k--) p = 1.0 + p * r / k;
    return p * pmBits2d((uint64_t)((int64_t)n + 1023) << 52);
}
/* powf for x > 0 finite (all port call sites); other inputs: x==0 -> 0, else NaN/inf per sign of y */
static inline float pmPowf(float xf, float yf)
{
    double x = xf, y = yf;
    if (yf == 0) return 1.0f;
    if (pmIsNan(x) || pmIsNan(y)) return xf + yf;
    if (x == 0) return y > 0 ? 0.0f : (float)(1.0 / 0.0);
    if (x < 0) return (xf - xf) / (xf - xf);
    if (x == 1.0 / 0.0) return y > 0 ? xf : 0.0f;
    double z = y * pmKLog(x);
    if (z > 709) return (float)(1.0 / 0.0);
    if (z < -708) return 0.0f;
    return (float)pmKExp(z);
}
#endif
