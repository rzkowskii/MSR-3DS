/* Port of the retail AI control-output stage. Sources (SH-4 disassembly of MSR.BIN):
 * 0x8c0a5538..0x8c0a5751, 0x8c0a57b8..0x8c0a59b5, 0x8c09da6c..0x8c09ddd9.
 * Float order follows the instructions; FMAC is a rounded multiply then a rounded add. */
#include "aidriver_step.h"
#include "aidriver_math.h"
#include <string.h>

static float RF(const uint8_t *p, int o) { float f; memcpy(&f, p + o, 4); return f; }
static void WF(uint8_t *p, int o, float f) { memcpy(p + o, &f, 4); }
static int32_t RI(const uint8_t *p, int o) { int32_t v; memcpy(&v, p + o, 4); return v; }
static uint32_t RU(const uint8_t *p, int o) { uint32_t v; memcpy(&v, p + o, 4); return v; }
static float fmac(float fr0, float m, float n) { float p = fr0 * m; return n + p; }
static float K(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

#define CAR(w, k) ((w)->cars[(int32_t)(k)])
#define BLK(w, k) ((w)->blocks + (int32_t)(k) * AI_BLOCK_SIZE)

void aiDriverDefaultParams(AiDriverParams *p) {
    p->deadBand = K(0x3e4ccccdu); p->counterGain = K(0xc0a00000u); p->gainScale = 0.0f;
    p->minSpeed = K(0x3e4ccccdu); p->minAlong = K(0x3dcccccdu); p->lateralLimit = 2.0f;
    p->edgeMargin = 2.0f; p->pedalMin = K(0xbe4ccccdu); p->flags = 0x15; p->steerSlew = K(0x3e4ccccdu);
    p->edgeSteerOff = 1;
}

void aiDriverLineOverride(AiDriverWorld *w, int32_t i) {
    uint8_t *car = CAR(w, i), *A = BLK(w, i);
    const AiDriverParams *g = &w->p;
    uint8_t *seg = aiPathAt(w->path, RU(A, 4));
    int32_t fl = g->flags;
    if (!seg) return;
    if (fl & 16) { float v = RF(A, 0xd8); if (v * v > 4.0f) return; }
    if ((fl & 2) && K(0x3a83126fu) > RF(A, 0x9c)) return;
    {
        float lat = RF(A, 0x3c), lim = g->lateralLimit;
        if (!(lat > lim) && !(-lim > lat)) {
            float m = g->edgeMargin;
            float lo = RF(seg, 0x18) - m;
            if (lat > lo) { float hi = RF(seg, 0x14) + m; if (hi > lat) return; }
        }
    }
    {
        float s = g->minSpeed, vx = RF(car, 0x40), vz = RF(car, 0x48);
        float s2 = s * s, v2 = vz * vz; v2 = fmac(vx, vx, v2);
        if (s2 > v2) return;
    }
    float a = aiMsr4096ToRad(RF(seg, 0x1c));
    float dx = RF(A, 0x20) - RF(seg, 0);
    float dz = RF(A, 0x28) - RF(seg, 8);
    float cs = aiMsrCos(a);             /* 0x8c099998 first, then 0x8c099b14 */
    float sn = aiMsrSin(a);
    float across = sn * dz; across = fmac(cs, dx, across);
    float along = sn * RF(car, 0x48); along = fmac(cs, RF(car, 0x40), along);
    float h = -(RF(car, 0x20) * cs); h = h - RF(car, 0x28) * sn;
    /* debug overlay text when *(0x8c114b08) >= 0 is not ported (no state effect) */
    float a2 = along * along, m2 = g->minAlong * g->minAlong;
    if (m2 > a2) return;
    across = across * along;
    if (0.0f > across) return;
    if (fl & 1) {
        if (fl & 32) h = -h;
        float t = along * h;
        if (0.0f > t) return;
    }
    car[0x32c] = 1;
    if (fl & 4) WF(car, 0x328, 0.0f);
    if (fl & 8) WF(car, 0x320, 0.0f);
}

int32_t aiDriverAvoidHumans(AiDriverWorld *w, int32_t i) {
    uint8_t *A = BLK(w, i);
    int32_t me = (int8_t)A[0x121];
    uint8_t *in = CAR(w, i) + 0x320;    /* the caller passes &car_i[0x320] */
    uint8_t *mine = CAR(w, me);
    w->nearHuman[me] = 0;
    in[18] &= 0xef;
    for (int32_t k = 0; k < w->carCount; k++) {
        uint8_t *o = CAR(w, k);
        if (k == (int8_t)A[0x121]) continue;
        if (RI(o, 0x418) == 0) continue;
        float r = K(0x40d80000u);                          /* 6.75 */
        float dx = RF(o, 0x30) - RF(mine, 0x30);
        float dz = RF(o, 0x38) - RF(mine, 0x38);
        float d2 = dz * dz; d2 = fmac(dx, dx, d2);
        if (d2 > r * r) continue;
        if (K(0x3d4ccccdu) > RF(A, 0x7c)) {                /* 0.05 */
            uint32_t s = w->rng * 0x129412u;
            s = s ^ (uint32_t)((int32_t)s >> 7);
            w->rng = s;
            int32_t secs = w->raceTimeMs / 1000;
            if (!(secs >= 5)) return 0;
            int32_t me2 = (int8_t)A[0x121];
            w->hornTimer[me2] = w->hornTimer[me2] - 1;
            if (!(w->hornTimer[me2] > 0)) w->hornTimer[me2] = (int32_t)(w->rng & 15u) + 7;
            if (w->hornTimer[me2] > 7) {
                in[18] |= 16;
                CAR(w, 0)[0x332] |= 16;
                w->hornFlag = 1;
            }
            return 0;
        }
        float dvx = RF(o, 0x40) - RF(mine, 0x40);
        float dvz = RF(o, 0x48) - RF(mine, 0x48);
        float v2 = dvz * dvz; v2 = fmac(dvx, dvx, v2);
        if (K(0x322bcc76u) > v2) continue;
        float lat = dz * RF(mine, 8); lat = fmac(dx, RF(mine, 0), lat);
        float fwd = dz * RF(mine, 40); fwd = fmac(dx, RF(mine, 32), fwd);
        float wdt = K(0x40266666u);                        /* 2.6 */
        if (-wdt > lat) continue;
        if (lat > wdt) continue;
        if (K(0xc0000000u) > K(0xbf800000u) * fwd) continue;
        float clos = dz * dvz; clos = fmac(dvx, dx, clos);
        if (clos > 0.0f) continue;
        w->nearHuman[(int8_t)A[0x121]] = 1;
        uint8_t *seg = aiPathAt(w->path, RU(A, 4));
        float dh = RF(seg, 0x1c) - RF(A, 0x78);
        if (dh > 2048.0f) dh = dh - 4096.0f;
        else if (-2048.0f > dh) dh = dh + 4096.0f;
        float f5 = (fwd > 0.0f) ? r - fwd : r + fwd;
        f5 = f5 * 2.0f;
        if (f5 > 1.0f) f5 = 1.0f;
        if (0.0f > f5) f5 = 0.0f;
        float f11 = (lat > 0.0f) ? wdt - lat : wdt + lat;
        float f4 = lat * 5.0f;
        if (0.0f > f4) f4 = 0.0f;
        if (f4 > 1.0f) f4 = 1.0f;
        if (f5 > f11) f5 = f11;
        float lim = K(0x43c00000u);                        /* 384 */
        if (lim * lim > dh * dh) {
            float f8 = w->p.steerSlew;                     /* *(0x8c0f7340), 0.2 */
            int mode = -1;                                 /* 1: s += 2*(f8*c*f5); 0: s -= f8*c*f5*2 */
            float c = 0.0f;
            if (seg != 0 && w->p.edgeSteerOff == 0 && fwd * fwd > 16.0f) {
                float e1 = RF(seg, 0x14) - RF(A, 0x3c);
                float e2 = RF(seg, 0x18) - RF(A, 0x3c);
                e1 = e1 * e1; e2 = e2 * e2;
                c = 1.0f; mode = (e1 > e2) ? 1 : 0;
            } else if (f4 > K(0x3e4ccccdu)) { c = -1.0f; mode = 1; }
            else if (K(0x3e4ccccdu) > f4) { c = -1.0f; mode = 0; }
            if (mode == 1) {
                float s = RF(in, 0); f8 = f8 * c; f8 = f8 * f5; s = fmac(2.0f, f8, s); WF(in, 0, s);
            } else if (mode == 0) {
                float s = RF(in, 0); f8 = f8 * c; f8 = f8 * f5; f8 = f8 * 2.0f; s = s - f8; WF(in, 0, s);
            }
        }
        if (1.0f > f4 * f4) {
            if (RF(A, 0x7c) > K(0x3dcccccdu)) return 1;    /* 0.1 */
        }
    }
    return 0;
}

void aiDriverOutput(AiDriverWorld *w, int32_t i) {
    uint8_t *car = CAR(w, i), *A = BLK(w, i);
    float steer = RF(car, 0x320);
    float tgt = RF(A, 0xa4) / 512.0f;
    float lim = w->p.steerSlew;
    float d = tgt - steer;
    if (d > lim) d = lim;
    else if (-lim > d) d = -lim;
    WF(car, 0x320, RF(car, 0x320) + d);

    float a = RF(A, 0x104);
    if (A[0x12e] != 0) a = 0.0f;
    if (a > K(0x3fc90fdbu)) a = a - K(0x40490fdbu);
    else if (K(0xbfc90fdbu) > a) a = a + K(0x40490fdbu);
    float db = w->p.deadBand;
    if (0.0f > a) { a = a + db; if (a > 0.0f) a = 0.0f; }
    else { a = a - db; if (0.0f > a) a = 0.0f; }
    if (RI(car, 0x3dc) != 0) a = a * w->p.gainScale;
    float s = fmac(w->p.counterGain, a, RF(car, 0x320));
    WF(car, 0x320, s);
    if (s > 1.0f) WF(car, 0x320, 1.0f);
    else if (-1.0f > RF(car, 0x320)) WF(car, 0x320, -1.0f);

    WF(car, 0x328, RF(A, 0x9c));
    car[0x332] = 0;
    if (0.0f > RF(A, 0x90)) WF(car, 0x324, 0.0f);
    else WF(car, 0x324, RF(A, 0x90));
    car[0x32c] = (A[0x12e] == 1) ? 1 : 0;

    uint8_t *G = w->pad;
    int8_t st = (int8_t)A[0x12c];
    if (st == 1) { if (A[0x12d] != 0 && !(RI(A, 0x114) > 0)) G[13] = 1; }
    else if (st == 2) G[14] = 1;
    else if (st == 3) { if (!(RI(A, 0x114) >= 1)) G[13] = 1; }
    else if (st == 4) G[13] = 1;
    else if (st == 12) G[13] = 1;
    car[0x32d] = G[13]; car[0x32e] = G[14]; car[0x32f] = G[15]; car[0x330] = G[16];
    G[13] = 0; G[14] = 0; G[18] = 0; G[15] = 0; G[16] = 0;

    aiDriverLineOverride(w, i);
    if (aiDriverAvoidHumans(w, i) != 0) {
        WF(car, 0x328, 1.0f);
        WF(car, 0x324, 0.0f);
    }
    float t = RF(car, 0x320);
    if (t > 1.0f) WF(car, 0x320, 1.0f);
    else if (-1.0f > t) WF(car, 0x320, -1.0f);
}
