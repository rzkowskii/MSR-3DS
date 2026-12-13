/* Probe / geometry cluster, from the SH-4 disassembly of MSR.BIN. Float operation order is the
 * original's; FMAC is a rounded multiply then a rounded add (as in the project oracle). */
#include "ai_geom.h"
#include "aidriver_math.h"
#include "aidriver_track.h"

#define SEG 68u
#define BRANCH_TABLE 0x8c547e3cu   /* rows of 6 segment pointers */
#define LAP_LENGTH   0x8c548a2cu
#define MAIN_COUNT   0x8c5489ccu
#define MAIN_BASE    0x8c5489d0u
#define MATH_ERRNO   0x8c545754u

/* Hand the runtime library's errno (written by the retail maths wrappers) to retail memory. */
static void errnoBegin(void){aiMsrErrno = 0;}
static void errnoEnd(AiMem *m){if (aiMsrErrno) aiW32(m, MATH_ERRNO, (uint32_t)aiMsrErrno);}

/* ---- 0x8c02bfb6: FIPR with lane 3 zero on both sides ---- */
static float dot3(const float a[3], const float b[3]){
    float s = 0.0f, p;
    p = a[0] * b[0]; s = s + p;
    p = a[1] * b[1]; s = s + p;
    p = a[2] * b[2]; s = s + p;
    s = s + 0.0f;
    return s;
}
float ai_8c02bfb6(AiMem *m, uint32_t a, uint32_t b){
    float u[3], v[3];
    for (int i = 0; i < 3; i++) u[i] = aiRF(m, a + 4u * i);
    for (int i = 0; i < 3; i++) v[i] = aiRF(m, b + 4u * i);
    return dot3(u, v);
}

void ai_8c0977a4(AiMem *m, uint32_t out, uint32_t rows, uint32_t vec){
    aiWF(m, out, ai_8c02bfb6(m, rows, vec));
    aiWF(m, out + 4, ai_8c02bfb6(m, rows + 16, vec));
    aiWF(m, out + 8, ai_8c02bfb6(m, rows + 32, vec));
}

uint32_t ai_8c0987d4(AiMem *m, uint32_t dividend, uint32_t divisor){
    if (!divisor) { aiW32(m, MATH_ERRNO, 0x44e); return 0; }
    if (divisor == 0xffffffffu) return 0u - dividend;          /* INT32_MIN / -1 wraps */
    return (uint32_t)((int32_t)dividend / (int32_t)divisor);
}

uint32_t ai_8c098888(AiMem *m, uint32_t dividend, uint32_t divisor){
    if (!divisor) { aiW32(m, MATH_ERRNO, 0x44e); return 0; }
    return dividend / divisor;
}

void ai_8c0a412e(AiMem *m, uint32_t A){
    aiW8(m, A + 0x122, 1);
    aiW8(m, A + 0x133, 0);
    aiWF(m, A + 0xd8, 0.0f);
    uint32_t seg = aiR32(m, A + 4);
    aiW32(m, A + 0x118, (uint32_t)aiRS16(m, seg + 0x28));
    aiWF(m, A + 0xdc, 20.0f);
    aiW8(m, A + 0x11f, 0);
    uint32_t d = aiR32(m, aiR32(m, A + 4) + 0x20) - BRANCH_TABLE;
    uint32_t q = ai_8c0987d4(m, d, 24);
    q = ai_8c098888(m, q, 24);
    aiW8(m, A + 0x11e, q);
}

/* 0x8c0a39c8(seg, A+0x20, A+0x28) */
static float crossing(AiMem *m, uint32_t seg, uint32_t A){
    float x = aiRF(m, A + 0x20), z = aiRF(m, A + 0x28);
    errnoBegin();
    float r = aiPathCrossing(aiPtr(m, seg, 0x20), x, z);
    errnoEnd(m);
    return r;
}

/* The oracle's arithmetic yields the quiet NaN 0x7fc00000 for any NaN result; the host keeps an
 * operand's payload. Only reachable with the probe target exactly on the car (atan2(0,0)). */
static float nanQ(float v){if (v != v) {uint32_t u = 0x7fc00000u; memcpy(&v, &u, 4);} return v;}

static float absNeg(float v){return 0.0f > v ? -v : v;}

static void setSegment(AiMem *m, uint32_t A, uint32_t seg){
    aiW32(m, A + 4, seg);
    aiW32(m, A + 8, aiR32(m, seg + 0x24));
}

void ai_8c0a07e8(AiMem *m, uint32_t A){
    uint32_t seg0 = aiR32(m, A + 4);
    float s = aiRF(m, A + 0x3c), d0 = aiRF(m, seg0 + 0x10);
    float hi = d0 + aiRF(m, A + 0x48);
    if (hi > s) {
        float lo = d0 + aiRF(m, A + 0x4c);
        if (s > lo) return;
    }
    float best = 1000.0f;
    uint32_t bestSeg = 0;                 /* r9: only read when best != 1000 */
    float lap = aiRF(m, LAP_LENGTH);
    if (aiR32(m, BRANCH_TABLE)) {
        uint32_t row = 0, col = 0;
        do {
            uint32_t endSeg = aiR32(m, BRANCH_TABLE + 24u * (row + 1));
            uint32_t first = aiR32(m, BRANCH_TABLE + 24u * row + 4u * col);
            float pos, bound;
            if (aiRF(m, first + 0xc) > aiRF(m, endSeg + 0xc)) {
                float e = aiRF(m, endSeg + 0xc);
                pos = aiRF(m, A + 0x38);
                bound = e + lap;
                if (e > pos) pos = aiRF(m, A + 0x38) + lap;
            } else {
                bound = aiRF(m, endSeg + 0xc);
                pos = aiRF(m, A + 0x38);
            }
            if (!(aiRF(m, first + 0xc) > pos) && !(pos > bound)) {
                uint32_t p = first;
                float b = aiRF(m, p + 0xc);
                if (aiRF(m, first + 0xc) > aiRF(m, p + 0xc)) b = b + lap;
                if (pos > b && aiR32(m, p + 0x20) == 0) {
                    do {
                        p += SEG;
                        b = aiRF(m, p + 0xc);
                        if (aiRF(m, first + 0xc) > b) b = b + lap;
                    } while (pos > b && aiR32(m, p + 0x20) == 0);
                }
                if (aiR32(m, p + 0x20) == 0) {
                    float t = aiRF(m, A + 0x3c), q = aiRF(m, p + 0x10);
                    float u = q + aiRF(m, p + 0x14);
                    if (u > t) {
                        float v = q + aiRF(m, p + 0x18);
                        if (t > v) {
                            aiW32(m, A + 4, p);
                            ai_8c0a412e(m, A);
                            aiW32(m, A + 0x140, 1);
                            return;
                        }
                    }
                    float sum = aiRF(m, p + 0x10) + aiRF(m, p + 0x18);
                    float base = aiRF(m, p + 0x10);
                    if (sum > aiRF(m, A + 0x3c)) sum = aiRF(m, p + 0x18) + base;
                    else sum = aiRF(m, p + 0x14) + base;
                    float diff = absNeg(sum - aiRF(m, A + 0x3c));
                    if (best > diff) { bestSeg = p; best = diff; }
                }
            }
            col++;
            if (aiR32(m, BRANCH_TABLE + 24u * row + 4u * col) == 0) { col = 0; row += 2; }
        } while (aiR32(m, BRANCH_TABLE + 24u * row));
    }

    /* nearest main-line segment, every second record */
    float x = aiRF(m, A + 0x20), z = aiRF(m, A + 0x28);
    uint32_t base = aiR32(m, MAIN_BASE);
    int32_t count = aiRS32(m, MAIN_COUNT), near = 0;
    float dz = aiRF(m, base + 8) - z, dx = aiRF(m, base) - x;
    float dist = dz * dz, t = dx * dx; dist = dist + t;
    for (int32_t i = 0; i < count; i += 2) {
        uint32_t p = base + (uint32_t)i * SEG;
        dx = aiRF(m, p) - aiRF(m, A + 0x20);
        dz = aiRF(m, p + 8) - aiRF(m, A + 0x28);
        float e = dz * dz; t = dx * dx; e = e + t;
        if (dist > e) { near = i; dist = e; }
        if (i > INT32_MAX - 2) break;
    }
    uint32_t seg = base + (uint32_t)near * SEG;
    float c = crossing(m, seg, A);
    /* walk forward (the original has no iteration limit; neither has next-segment data that
     * loops for ever in a real route). The guard only stops a corrupt route. */
    for (uint32_t guard = 0; c > 0.0f && 0 < (int32_t)((uint32_t)aiR32(m, MAIN_COUNT) - 1u) && guard < (1u << 20); guard++) {
        uint32_t b = aiR32(m, MAIN_BASE);
        uint32_t last = b + (aiR32(m, MAIN_COUNT) - 1u) * SEG;
        uint32_t link = aiR32(m, seg + 0x20);
        if (link && (seg < b || seg > last)) seg = aiR32(m, link);
        else seg = seg == last ? b : seg + SEG;
        c = crossing(m, seg, A);
        if (m->faults) return;
    }
    setSegment(m, A, seg);
    c = crossing(m, aiR32(m, A + 8), A);
    if (0.0f > c) {
        int32_t k = 0;
        if ((int32_t)(aiR32(m, MAIN_COUNT) - 1u) > 0) {
            do {
                uint32_t p = aiR32(m, aiR32(m, A + 4) + 0x24);
                setSegment(m, A, p);
                if (aiR32(m, aiR32(m, A + 4) + 0x20) && aiR8(m, A + 0x122)) aiW8(m, A + 0x122, 0);
                c = crossing(m, aiR32(m, A + 8), A);
                k++;
            } while (0.0f > c && k < (int32_t)(aiR32(m, MAIN_COUNT) - 1u));
        }
    }
    s = aiRF(m, A + 0x3c);
    int inside = aiRF(m, seg + 0x14) > s && s > aiRF(m, seg + 0x18);
    uint32_t chosen = seg, state = 2, flag = 0;
    if (!inside && !(best == 1000.0f)) {
        float v = aiRF(m, seg + 0x18) > aiRF(m, A + 0x3c) ? aiRF(m, seg + 0x18) : aiRF(m, seg + 0x14);
        float diff = absNeg(aiRF(m, A + 0x3c) - v);
        if (diff > best) { chosen = bestSeg; state = 3; flag = 1; }
        else state = 4;
    }
    setSegment(m, A, chosen);
    aiW32(m, A + 0x118, (uint32_t)aiRS16(m, aiR32(m, A + 4) + 0x28));
    aiW8(m, A + 0x122, flag);
    aiW32(m, A + 0x140, state);
}

/* angle difference folded once into [-2048, 2048] (units of 1/4096 turn) */
static float wrap(float v){
    if (v > 2048.0f) v = v - 4096.0f;
    else if (-2048.0f > v) v = v + 4096.0f;
    return v;
}

void ai_8c0a0cda(AiMem *m, uint32_t A){
    if (!aiR8(m, A + 0x120)) return;
    uint32_t car = 0x8c51f79cu + (uint32_t)(aiRS8(m, A + 0x121) * 0x508);
    /* local = 0x8c0977a4(car matrix, velocity car+0x40); the original keeps it on the stack */
    float local[3];
    for (int i = 0; i < 3; i++) local[i] = ai_8c02bfb6(m, car + 16u * i, car + 0x40);
    float slip = 0.0f;
    if (!(local[2] == 0.0f)) {
        errnoBegin();
        float a = aiMsrAtan2(local[0], local[2]);
        errnoEnd(m);
        float lim = aiRF(m, 0x8c11492cu);
        float l2 = lim * lim, sq = local[2] * local[2], t = local[0] * local[0];
        sq = sq + t;
        slip = l2 > sq ? 0.0f : a;
    }
    aiWF(m, A + 0x104, slip);

    uint32_t target = aiR8(m, A + 0x133) ? A + 0x70 : A + 0x60;
    float dx = aiRF(m, target) - aiRF(m, A + 0x20);
    float dz = aiRF(m, target + (target == A + 0x70 ? 4u : 8u)) - aiRF(m, A + 0x28);
    errnoBegin();
    float r = aiMsrRadTo4096(aiMsrAtan2(-dz, dx));
    errnoEnd(m);
    float h = 1024.0f - r; h = h + 4096.0f;
    errnoBegin();
    h = aiMsrFmod(h, 4096.0f);
    errnoEnd(m);
    aiWF(m, A + 0xc8, h);
    if (aiR8(m, A + 0x12c)) return;

    float e2 = h - aiRF(m, A + 0x78);
    uint32_t ref = aiR8(m, A + 0x133) ? A + 0xc4 : A + 0xc0;
    float e1 = wrap(aiRF(m, ref) - aiRF(m, A + 0x78));
    if (1024.0f > absNeg(e1) && !aiR8(m, A + 0x12c) && aiR8(m, A + 0x12b)) aiW8(m, A + 0x12b, 0);
    e2 = wrap(e2);
    float gain = aiRF(m, A + 0x7c);           /* A+0x12c is 0 here, so the 2.0 branch is dead */
    float len = dz * dz, t = dx * dx; len = len + t;
    e1 = e1 * gain;
    aiWF(m, A + 0xb8, aiMsrSqrt(len));
    float num = e2 * gain, d = aiRF(m, A + 0xb8);
    float q2 = num / d, q1 = e1 / d;
    float prev = aiRF(m, A + 0xa4);
    q1 = q1 * 0.5f; t = 0.5f * q2; q1 = q1 + t;
    aiWF(m, A + 0xa4, nanQ(q1));
    float damp = aiRF(m, A + 0xb4), mag = 1.0f;
    if (!(damp == 0.0f)) mag = absNeg(damp);
    if (1.0f > mag && !(aiRF(m, A + 0x7c) == 0.0f)) aiWF(m, A + 0xa4, aiRF(m, A + 0xa4) / mag);
    if ((prev > 0.0f && 0.0f > aiRF(m, A + 0xa4)) || (0.0f > prev && aiRF(m, A + 0xa4) > 0.0f))
        aiWF(m, A + 0xb4, aiRF(m, 0x8c548a28u));
    float steer = aiRF(m, A + 0xa4);
    if (steer > 512.0f) steer = 512.0f; else if (-512.0f > steer) steer = -512.0f;
    aiWF(m, A + 0xa4, steer);
    int full = aiRS8(m, A + 0x12e) == 1
            || (aiR8(m, A + 0x11d) && !aiR8(m, A + 0x12c))
            || aiR8(m, A + 0x131);
    if (full) {
        steer = aiRF(m, A + 0xa4);
        if (steer > 0.0f) aiWF(m, A + 0xa4, 512.0f);
        else if (0.0f > steer) aiWF(m, A + 0xa4, -512.0f);
    }
    uint8_t mode = aiR8(m, A + 0x12c);
    if (mode == 4 || mode == 12) aiWF(m, A + 0xa4, 0.0f);   /* unreachable: mode is 0 here */
}

/* ---- 0x8c09bdb4 ---- */
typedef struct { float x, z; } P2;

static P2 vertex(AiMem *m, uint32_t verts, uint32_t i){
    P2 p; p.x = aiRF(m, verts + 12u * i); p.z = aiRF(m, verts + 12u * i + 8); return p;
}
static int sameSide(float a, float b){
    uint32_t u, v; memcpy(&u, &a, 4); memcpy(&v, &b, 4);
    return !(a == 0.0f) && !(b == 0.0f) && (int32_t)(u ^ v) >= 0;
}

static int rayCore(AiMem *m, const uint32_t originX, const uint32_t originZ, const float *originHost,
                   uint32_t dirAddr, const float *dirHost, float *tOut, float len){
#define DIRX (dirHost ? dirHost[0] : aiRF(m, dirAddr))
#define DIRZ (dirHost ? dirHost[2] : aiRF(m, dirAddr + 8))
    float tmax = len * 2.0f;
    if (aiR32(m, 0x8c114894u)) return 0;
    float ox = originHost ? originHost[0] : aiRF(m, originX);
    uint32_t G = aiR32(m, 0x8c114898u);
    float sx = ox - aiRF(m, G + 0xc);
    float oz = originHost ? originHost[2] : aiRF(m, originZ);
    float sz = oz - aiRF(m, G + 0x10);
    float cx = sx, cz = sz, ex, ez, t;
    t = len * DIRX; ex = cx + t;
    t = len * DIRZ; ez = cz + t;
    int hit = 0;
    int32_t ix = aiMsrFtrc(cx * aiRF(m, G + 0x18));
    int32_t ixEnd = aiMsrFtrc(ex * aiRF(m, G + 0x18));
    int32_t iz = aiMsrFtrc(cz * aiRF(m, G + 0x18));
    int32_t izEnd = aiMsrFtrc(ez * aiRF(m, G + 0x18));
    uint32_t verts = G + 0x41c;
    /* hit point, an uninitialised stack slot in the original: a collinear edge met before any
     * proper crossing reads it (zero in the oracle). */
    float hx = 0.0f, hz = 0.0f;
    for (uint32_t guard = 0; guard < (1u << 16); guard++) {
        uint32_t node = 0;
        uint32_t off = aiR32(m, G + 0x1c + (((uint32_t)iz & 15u) << 6) + (((uint32_t)ix & 15u) << 2));
        if (off) {
            uint32_t key = ((uint32_t)iz << 16) | (uint32_t)ix;
            node = G + off;
            for (uint32_t n = 0; node && n < (1u << 16); n++) {
                if (aiR32(m, node + 4) == key) break;
                uint32_t next = aiR32(m, node);
                node = next ? node + next : 0;
            }
        }
        if (node) {
            uint32_t e = node + 24 + (aiR32(m, node + 8) << 3);
            for (int list = 0; list < 2; list++) {
                int32_t n = aiRS32(m, node + (list ? 16 : 12));
                for (; n > 0; n--, e += 8) {
                    P2 a = vertex(m, verts, aiR16(m, e)), b = vertex(m, verts, aiR16(m, e + 2));
                    /* ray line through the current point and the end point */
                    float rx = cx - ex, rz = ez - cz;
                    float k0 = ex * cz, k1 = cx * ez, k = k0 - k1;
                    float sa = rx * a.z; t = rz * a.x; sa = sa + t; sa = sa + k;
                    float sb = rx * b.z; t = rz * b.x; sb = sb + t; sb = sb + k;
                    if (sameSide(sa, sb)) continue;
                    /* edge line */
                    float gx = a.x - b.x, gz = b.z - a.z;
                    float j0 = a.x * b.z, j1 = b.x * a.z, j = j1 - j0;
                    float sc = gx * cz; t = gz * cx; sc = sc + t; sc = sc + j;
                    float se = gx * ez; t = gz * ex; se = se + t; se = se + j;
                    if (sameSide(sc, se)) continue;
                    float det = rz * gx, u = rx * gz; det = det - u;
                    if (!(det == 0.0f)) {
                        float px = rx * j, pz = rz * j, inv = 1.0f / det;
                        t = k * gx; px = px - t;
                        float q = k * gz; q = q - pz;
                        hx = px * inv; hz = q * inv;
                    }
                    float tt;
                    if (!(DIRX == 0.0f)) tt = (hx - sx) / DIRX;
                    else tt = (hz - sz) / DIRZ;
                    if (tmax > tt) tmax = tt;
                    hit = 1;
                }
            }
        }
        if ((ix == ixEnd && iz == izEnd) || hit) break;
        float step = aiRF(m, 0x8c10757cu);          /* FLT_MAX */
        float left = (float)ix * aiRF(m, G + 0x14);
        float low = (float)iz * aiRF(m, G + 0x14);
        float right = left + aiRF(m, G + 0x14);
        float high = low + aiRF(m, G + 0x14);
        int side = 0;
        if (ix != ixEnd) {
            float d = DIRX;
            if (0.0f > d) {
                float q = (left - cx) / d;
                if (!(0.0f > q)) { step = q; side = 1; }
            } else if (d > 0.0f) {
                float q = (right - cx) / d;
                if (!(0.0f > q)) { side = 2; step = q; }
            }
        }
        if (iz != izEnd) {
            float d = DIRZ;
            if (0.0f > d) {
                float q = (low - cz) / d;
                if (!(0.0f > q) && step > q) { step = q; side = 3; }
            } else if (d > 0.0f) {
                float q = (high - cz) / d;
                if (!(0.0f > q) && step > q) { step = q; side = 4; }
            }
        }
        switch (side) {
        case 1: ix = (int32_t)((uint32_t)ix - 1u); break;
        case 2: ix = (int32_t)((uint32_t)ix + 1u); break;
        case 3: iz = (int32_t)((uint32_t)iz - 1u); break;
        case 4: iz = (int32_t)((uint32_t)iz + 1u); break;
        default: ix = ixEnd; iz = izEnd; break;
        }
        t = step * DIRX; cx = cx + t;
        t = step * DIRZ; cz = cz + t;
        if (m->faults) break;
    }
    if (hit) *tOut = tmax;
    return hit;
#undef DIRX
#undef DIRZ
}

uint32_t ai_8c09bdb4(AiMem *m, uint32_t origin, uint32_t dir, uint32_t out, float len){
    float t = 0.0f;
    int hit = rayCore(m, origin, origin + 8, 0, dir, 0, &t, len);
    if (hit) aiWF(m, out, t);
    return (uint32_t)hit;
}

int aiGeomRay(void *aiMem, const float origin[3], const float dir[3], float *out, float len){
    return rayCore((AiMem *)aiMem, 0, 0, origin, 0, dir, out, len);
}
