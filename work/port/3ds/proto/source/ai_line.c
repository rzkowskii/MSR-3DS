/* Clean-room port of MSR.BIN 0x8c0a0fc6, 0x8c0a11e2, 0x8c0a12a4, 0x8c0a161e, 0x8c0a1708 and
 * 0x8c0a18e8 (AI line setup). Float operation order follows the SH-4 code. */
#include "ai_line.h"
#include "aidriver_math.h"

#define G_BASE    0x8c5489d0u /* main line segment array */
#define G_COUNT   0x8c5489ccu /* main line segment count */
#define G_LAP     0x8c548a2cu /* lap length */
#define G_ORDER   0x8c548994u /* u32[]: AI block pointers by order position */
#define G_ORDERN  0x8c1860f8u /* entries used in G_ORDER */
#define G_RECS    0x8c1a2d04u /* 0x28c-byte records, indexed by s8 a+0x121 */
#define G_START   0x8c53b384u /* read through 0x8c073ea0 */
#define G_START2  0x8c53b388u

#define SEG 68u
#define G_ERRNO   0x8c545754u /* runtime maths errno word */

/* The retail maths wrappers store their errno in memory; mirror the port's global there. */
static void errnoFlush(AiMem *m){ if (aiMsrErrno) { aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno); aiMsrErrno = 0; } }

/* Store an arithmetic result. A NaN becomes 0x7fc00000, the oracle's result for any NaN-producing
 * operation (host FPUs would keep an operand's sign and payload). */
static void storeF(AiMem *m, uint32_t addr, float v){
    if (v != v) aiW32(m, addr, 0x7fc00000u);
    else aiWF(m, addr, v);
}

static uint32_t lastSeg(AiMem *m){ return (aiR32(m, G_COUNT) - 1u) * SEG + aiR32(m, G_BASE); }
static uint32_t linNext(AiMem *m, uint32_t s){ return s == lastSeg(m) ? aiR32(m, G_BASE) : s + SEG; }

/* Walk forward from seg until seg.dist reaches dist (modulo half a lap); return seg's previous. */
uint32_t ai_8c0a0fc6(AiMem *m, uint32_t seg, float dist){
    float lap = aiRF(m, G_LAP);
    float d = aiRF(m, seg + 0xc) - dist;
    if (d > lap / 2.0f) d -= lap;
    else if (-lap / 2.0f > d) d += lap;
    while (0.0f > d) {
        uint32_t j = aiR32(m, seg + 0x20);
        if (!j) seg = linNext(m, seg);
        else if (aiRF(m, aiR32(m, j) + 0x10) == 0.0f) seg = aiR32(m, j);
        else seg = linNext(m, seg);
        d = aiRF(m, seg + 0xc) - dist;
        if (d > lap / 2.0f) d -= lap;
        else if (-lap / 2.0f > d) d += lap;
    }
    return aiR32(m, seg + 0x24);
}

/* 0 when a car less than 4 units ahead in the order table is within 3 units of `lateral`. */
uint32_t ai_8c0a11e2(AiMem *m, uint32_t a, float lateral){
    int32_t pos = aiRS8(m, a + 0x12a);
    int32_t n = aiRS32(m, G_ORDERN);
    int32_t i = pos == 1 ? n : (int32_t)((uint32_t)pos - 1u);
    uint32_t o = aiR32(m, G_ORDER + (uint32_t)i * 4u);
    float own = aiRF(m, a + 0x38);
    float d = aiRF(m, o + 0x38) - own;
    float lap = aiRF(m, G_LAP);
    int32_t k = 0;
    if (0.0f > d) d += lap;
    if (!(4.0f > d)) return 1;
    if (!((int32_t)((uint32_t)aiRS32(m, G_ORDERN) - 1u) > 0)) return 1;
    for (;;) {
        float s = lateral - aiRF(m, o + 0x3c);
        if (0.0f > s) s = -s;
        if (3.0f > s) return 0;
        i = i == 1 ? n : (int32_t)((uint32_t)i - 1u);
        k++;
        o = aiR32(m, G_ORDER + (uint32_t)i * 4u);
        own = aiRF(m, a + 0x38);
        d = aiRF(m, o + 0x38) - own;
        if (lap > d) d += lap; /* retail: adds the lap whenever d < lap, unlike the first test */
        if (!(4.0f > d)) return 1;
        if (k >= (int32_t)((uint32_t)aiRS32(m, G_ORDERN) - 1u)) return 1;
    }
}

/* Clamp the lateral target a+0xd8 to the width of the line over the distance ahead. */
void ai_8c0a12a4(AiMem *m, uint32_t a, float fr15){
    float v = aiRF(m, a + 0x7c), range;
    if (v > 1.5f) range = 50.0f;
    else {
        range = 30.0f;
        if (!(0.5f > v)) {
            float t = aiRF(m, a + 0x7c);
            t = t + -0.5f;
            t = 20.0f * t;
            range = t + range;
        }
    }
    uint32_t s4 = aiR32(m, a + 4);
    float hi = 100.0f, lo = -100.0f;
    float own = aiRF(m, a + 0x38);
    float d = aiRF(m, s4 + 0xc);
    float lap = aiRF(m, G_LAP);
    d = d - own;
    if (0.0f > d) d += lap;
    if (range > d && (int32_t)(aiR32(m, G_COUNT) - 1u) > 0) {
        int branch = 0;
        int32_t steps = 0;
        uint32_t s6 = 0, s7 = 0; /* the two paths followed through a junction */
        for (;;) {
            float w1 = aiRF(m, s4 + 0x14) - fr15;
            if (0.0f > w1) w1 = 0.0f;
            float w2 = aiRF(m, s4 + 0x18) + fr15;
            if (w2 > 0.0f) w2 = 0.0f;
            (void)aiRF(m, s4 + 0x10);
            if (hi > w1) hi = w1;
            if (w2 > lo) lo = w2;
            int32_t last = (int32_t)(aiR32(m, G_COUNT) - 1u);
            uint32_t base = aiR32(m, G_BASE);
            uint32_t end = (uint32_t)last * SEG + base;
            if (!branch) {
                uint32_t j = aiR32(m, s4 + 0x20);
                if (j) {
                    if (!(aiRF(m, s4 + 0x10) == 0.0f)) break;
                    uint32_t main = s4 + SEG;
                    branch = 1;
                    int wide = aiRF(m, aiR32(m, j) + 5 * SEG + 0x10) > 0.0f;
                    uint32_t nx = s4 == end ? base : main;
                    if (wide) { s6 = aiR32(m, j); s7 = nx; }
                    else      { s7 = aiR32(m, j); s6 = nx; }
                } else {
                    steps++;
                    s4 = s4 == end ? base : s4 + SEG;
                }
            } else {
                int rejoin = 0;
                if (aiRF(m, s7 + 0x10) == 0.0f) {
                    s7 = s7 == end ? base : s7 + SEG;
                    if (aiR32(m, s6 + 0x20)) rejoin = 1;
                    else s6 += SEG;
                } else {
                    s6 = s6 == end ? base : s6 + SEG;
                    if (aiR32(m, s7 + 0x20)) rejoin = 1;
                    else s7 += SEG;
                }
                if (rejoin) { s4 = aiR32(m, aiR32(m, s6 + 0x20)); branch = 0; }
            }
            own = aiRF(m, a + 0x38);
            d = aiRF(m, (branch ? s6 : s4) + 0xc);
            d = d - own;
            if (0.0f > d) d += lap;
            if (aiRS8(m, a + 0x122)) (void)aiR16(m, s4 + 0x28);
            if (!(range > d) || steps >= last) break;
        }
    }

    if (aiRS8(m, a + 0x122)) {
        uint32_t s = aiR32(m, a + 4);
        float lat = aiRF(m, a + 0x3c), w = aiRF(m, s + 0x10);
        if (lat > w && lat - w > hi) {
            if (aiRF(m, a + 0xd8) > hi) aiWF(m, a + 0xd8, hi);
            goto done;
        }
        lat = aiRF(m, a + 0x3c);
        w = aiRF(m, s + 0x10);
        if (w > lat && lo > lat - w) {
            if (lo > aiRF(m, a + 0xd8)) aiWF(m, a + 0xd8, lo);
            goto done;
        }
        float t = aiRF(m, a + 0xd8);
        if (t > 0.0f && t > hi) { aiWF(m, a + 0xd8, hi); goto done; }
        t = aiRF(m, a + 0xd8);
        if (0.0f > t && lo > t) aiWF(m, a + 0xd8, lo);
    } else {
        float lat = aiRF(m, a + 0x3c);
        if (lat > 0.0f && lat > hi) {
            if (!(aiRF(m, a + 0xd8) > hi)) goto done;
            aiWF(m, a + 0xd8, hi);
        } else {
            lat = aiRF(m, a + 0x3c);
            if (0.0f > lat && lo > lat) {
                if (lo > aiRF(m, a + 0xd8)) aiWF(m, a + 0xd8, lo);
            } else {
                float t = aiRF(m, a + 0xd8);
                if (t > 0.0f && t > hi) aiWF(m, a + 0xd8, hi);
                else {
                    t = aiRF(m, a + 0xd8);
                    if (!(0.0f > t && lo > t)) goto done;
                    aiWF(m, a + 0xd8, lo);
                }
            }
        }
        /* The result of this call only feeds compares whose outcome is discarded. */
        if (!ai_8c0a11e2(m, a, aiRF(m, a + 0xd8))) {
            if (aiRF(m, a + 0x7c) > 0.5f) (void)aiR8(m, a + 0x12f);
        }
    }
done:
    aiWF(m, a + 0xdc, 10.0f);
}

static float wrap2048(float d){
    if (d > 2048.0f) d -= 4096.0f;
    else if (-2048.0f > d) d += 4096.0f;
    return d;
}

/* Call the tracker when the car is more than 3 units outside the target band and badly turned. */
void ai_8c0a161e(AiMem *m, uint32_t a){
    uint32_t s = aiR32(m, a + 4);
    float w = aiRF(m, s + 0x10);
    float lim1 = aiRF(m, a + 0x48), lim2 = aiRF(m, a + 0x4c);
    lim1 = lim1 + w;
    lim2 = lim2 + w;
    float lat = aiRF(m, a + 0x3c), over;
    if (lat > lim1) over = aiRF(m, a + 0x3c) - lim1;
    else if (lim2 > lat) over = aiRF(m, a + 0x3c) - lim2;
    else return;
    if (0.0f > over) over = -over;
    float h = aiRF(m, a + 0x78);
    float t = wrap2048(aiRF(m, a + 0xd0) - h);
    if (0.0f > t) t = -t;
    if (over > 3.0f && t > 256.0f) ai_8c0a07e8(m, a);
}

/* Heading (a+0xc4) and aim point (a+0x70/+0x74) from the point (x,z) towards the segment edge. */
void ai_8c0a1708(AiMem *m, uint32_t a, uint32_t r5, uint32_t seg, float x, float z){
    (void)r5;
    aiMsrErrno = 0;
    float rad = aiMsr4096ToRad(aiRF(m, a + 0xc0));
    float s = aiMsrSin(rad);
    float c = -aiMsrCos(rad);
    int side = aiRS8(m, a + 0x133);
    float ox, oz;
    if (side == 1) {
        float w = aiRF(m, a + 0x48), aw = 0.0f > w ? -w : w;
        ox = c * aw;
        oz = s * aw;
        oz = -oz;
    } else {
        float w = aiRF(m, a + 0x4c), aw = 0.0f > w ? -w : w;
        c = c * aw;
        ox = -c;
        oz = s * aw;
    }
    float px = x + ox, pz = z + oz;
    rad = aiMsr4096ToRad(aiRF(m, seg + 0x1c));
    s = aiMsrSin(rad);
    c = -aiMsrCos(rad);
    side = aiRS8(m, a + 0x133);
    float ex, ez;
    if (side == 1) {
        float w = aiRF(m, seg + 0x14), aw = 0.0f > w ? -w : w;
        ex = c * aw;
        s = s * aw;
        ez = -s;
    } else {
        float w = aiRF(m, seg + 0x18), aw = 0.0f > w ? -w : w;
        c = c * aw;
        ex = -c;
        ez = s * aw;
    }
    float qx = aiRF(m, seg) + ex;
    float qz = aiRF(m, seg + 8) + ez;
    float dx = px - qx, dz = pz - qz;
    float h = aiMsrRadTo4096(aiMsrAtan2(-dz, dx));
    storeF(m, a + 0xc4, 1024.0f - h);
    storeF(m, a + 0xc4, aiRF(m, a + 0xc4) + 4096.0f);
    aiWF(m, a + 0xc4, aiMsrFmod(aiRF(m, a + 0xc4), 4096.0f));
    rad = aiMsr4096ToRad(aiRF(m, a + 0xc4));
    s = aiMsrSin(rad);
    c = aiMsrCos(rad);
    float len = aiRF(m, a + 0xe0);
    float cx = -c;
    cx = cx * len;
    side = aiRS8(m, a + 0x133);
    float cz = s * len;
    cx = -cx;
    if (side == 2) { cz = cz * -1.0f; cx = cx * -1.0f; }
    storeF(m, a + 0x70, px + cx);
    storeF(m, a + 0x74, pz + cz);
    errnoFlush(m);
}

/* Next segment for interpolation: a junction target for a segment outside the main array. */
static uint32_t nextSeg(AiMem *m, uint32_t s){
    uint32_t j = aiR32(m, s + 0x20);
    if (j) {
        if (s < aiR32(m, G_BASE) || s > lastSeg(m)) return aiR32(m, j);
    }
    return linNext(m, s);
}

void ai_8c0a18e8(AiMem *m, uint32_t a, float fr15){
    aiMsrErrno = 0;
    if (aiRS8(m, a + 0x120)) ai_8c0a12a4(m, a, fr15);
    aiWF(m, a + 0xdc, aiRF(m, a + 0x7c) > 0.8f ? 10.0f : 5.0f);
    int rec = aiRS8(m, a + 0x121) * 0x28c;
    int near = aiR32(m, G_RECS + (uint32_t)rec) != 0;
    if (!near) near = aiRF(m, a + 0xdc) > 10.0f;
    if (near) {
        float lat = aiRF(m, a + 0x3c);
        if (1.0f > lat && lat > -1.0f) aiWF(m, a + 0xdc, 10.0f);
    }
    float d = aiRF(m, a + 0x38), ahead = aiRF(m, a + 0xdc);
    d = ahead + d; /* fmac 1.0 * a+0xdc + a+0x38 */
    storeF(m, a + 0x6c, d);
    float lap = aiRF(m, G_LAP);
    if (d > lap) storeF(m, a + 0x6c, aiRF(m, a + 0x6c) - lap);

    uint32_t s = ai_8c0a0fc6(m, aiR32(m, a + 8), aiRF(m, a + 0x6c));
    uint32_t n = nextSeg(m, s);
    lap = aiRF(m, G_LAP);

    float x, z;      /* point on the line (fr13, fr12) */
    float span;      /* fr14: divisor of the second interpolation below */
    int extra = aiRS8(m, a + 0x122);
    int mode = 3;
    if (extra && aiRF(m, s + 0x10) == 0.0f) mode = 1;
    else if (aiRS8(m, a + 0x122) && aiRF(m, n + 0x10) == 0.0f) mode = 2;

    if (mode != 3) {
        /* Extrapolate one segment beyond a+4: 2 * (cur - prev) + cur. */
        uint32_t cur = aiR32(m, a + 4);
        float px = aiRF(m, cur), prevx = aiRF(m, aiR32(m, cur + 0x24));
        float t = px - prevx;
        x = 2.0f * t; x = x + px;
        cur = aiR32(m, a + 4);
        uint32_t prev = aiR32(m, cur + 0x24);
        float pz = aiRF(m, cur + 8), prevz = aiRF(m, prev + 8);
        t = pz - prevz;
        z = 2.0f * t; z = z + pz;
        float head = aiRF(m, aiR32(m, a + 4) + 0x1c);
        uint32_t ref = mode == 1 ? cur : s;
        aiWF(m, a + 0x48, aiRF(m, ref + 0x14));
        aiWF(m, a + 0x4c, aiRF(m, ref + 0x18));
        float dh = wrap2048(head - aiRF(m, ref + 0x1c));
        storeF(m, a + 0xc0, dh + aiRF(m, ref + 0x1c));
        span = dh;
    } else {
        float t = aiRF(m, a + 0x6c) - aiRF(m, s + 0xc);
        if (0.0f > t) t += lap;
        float len = aiRF(m, n + 0xc) - aiRF(m, s + 0xc);
        if (0.0f > len) len += lap;
        float k = 1.0f / len;
        float v = aiRF(m, n), u = aiRF(m, s), p;
        v = v - u; x = u;
        u = aiRF(m, s + 8); z = u;
        v = v * t;
        p = k * v; x = p + x;
        v = aiRF(m, n + 8) - u;
        v = v * t;
        p = k * v; z = p + z;
        v = aiRF(m, n + 0x14); u = aiRF(m, s + 0x14);
        v = v - u; v = v * t;
        p = k * v; storeF(m, a + 0x48, p + u);
        v = aiRF(m, n + 0x18); u = aiRF(m, s + 0x18);
        v = v - u; v = v * t;
        p = k * v; storeF(m, a + 0x4c, p + u);
        float dh = wrap2048(aiRF(m, n + 0x1c) - aiRF(m, s + 0x1c));
        t = t * dh;
        v = aiRF(m, s + 0x1c);
        p = k * t; storeF(m, a + 0xc0, p + v);
        span = len;
    }
    storeF(m, a + 0xc0, aiRF(m, a + 0xc0) + 4096.0f);
    aiWF(m, a + 0xc0, aiMsrFmod(aiRF(m, a + 0xc0), 4096.0f));

    float rad = aiMsr4096ToRad(aiRF(m, a + 0xc0));
    float sn = aiMsrSin(rad);
    float cs = aiMsrCos(rad);
    float off = aiRF(m, a + 0xd8);
    float cx = -cs;
    cx = cx * off;
    sn = sn * off;
    storeF(m, a + 0x60, x + cx);
    storeF(m, a + 0x68, z + -sn);

    /* Same interpolation at the car's own distance, for the widths a+0x48/+0x4c. */
    s = ai_8c0a0fc6(m, aiR32(m, a + 8), aiRF(m, a + 0x38));
    n = nextSeg(m, s);
    float t = aiRF(m, a + 0x38) - aiRF(m, s + 0xc);
    if (0.0f > t) t += aiRF(m, G_LAP);
    for (uint32_t o = 0x14; o <= 0x18; o += 4) {
        float v = aiRF(m, n + o), u = aiRF(m, s + o);
        v = v - u; v = v * t; v = v / span;
        storeF(m, a + 0x48 + (o - 0x14), v + u);
    }
    if (!aiRS8(m, a + 0x120)) { /* retail compares a+0x3c with both widths and ignores it */
        if (!(aiRF(m, a + 0x3c) > aiRF(m, a + 0x48))) { (void)aiRF(m, a + 0x4c); }
    }
    errnoFlush(m);
    ai_8c0a1708(m, a, s, n, x, z);
    if (aiR32(m, G_START) && !aiR32(m, G_START2)) ai_8c0a161e(m, a);
}
