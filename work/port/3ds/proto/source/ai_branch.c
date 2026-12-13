/* Port of the retail AI route loading code (SH-4 disassembly of MSR.BIN). */
#include "ai_branch.h"
#include "aidriver_math.h"
#include "aidriver_path.h"
#include "aidriver_track.h"
#include "aibrain.h"
#include "camera.h"

#define G_TABLE    0x8c547e3cu /* junction table, 24-byte entries                    */
#define G_COUNT    0x8c5489ccu /* main-line segment count                            */
#define G_BASE     0x8c5489d0u /* main-line segment base                             */
#define G_BRANCH   0x8c5489d4u /* branch segment base per slot                       */
#define G_LAP      0x8c548a2cu
#define G_BYTE_A41 0x8c548a41u
#define G_LOADED   0x8c548a44u /* u16                                                */
#define G_NBRANCH  0x8c548af0u /* s16                                                */
#define G_HANDLE   0x8c53b4e4u
#define G_DEFROOT  0x8c53b378u
#define G_NCARS    0x8c1860f8u
#define G_ROUTEF   0x8c11496cu
#define G_ROUTEI   0x8c114970u
#define G_ERRNO    0x8c545754u
#define CARS       0x8c51f79cu
#define SEG        68u
#define WALK_LIMIT 4096        /* guard against cyclic chunk links */
#define MAX_GROUPS 26          /* size of the loader's stack count array */

/* ---- chunk tree ---- */
static uint32_t childAddr(AiMem *m, uint32_t c, uint32_t f) {
    return (f & 0x40000000u) ? c + 12u + aiR32(m, c + 8u) : c + 8u;
}
static uint32_t findKind(AiMem *m, uint32_t p, uint32_t kind, uint32_t skip, int depth) {
    if (!p) return 0;
    for (int n = 0; n < WALK_LIMIT && depth < 32; n++) {
        if (((aiR32(m, p) >> 8) & 0xffffu) == kind && p != skip) return p;
        uint32_t f = aiR32(m, p);
        if (f & 0x80000000u) {
            uint32_t r = findKind(m, childAddr(m, p, f), kind, 0, depth + 1);
            if (r) return r;
        }
        uint32_t next = aiR32(m, p + 4u);
        if (!next) return 0;
        p += next;
    }
    return 0;
}
uint32_t ai_8c0735e8(AiMem *m, uint32_t chunk, uint32_t kind) {
    if (!chunk) chunk = aiR32(m, G_DEFROOT);
    return findKind(m, chunk, kind, 0, 0);
}
uint32_t ai_8c07365e(AiMem *m, uint32_t chunk, uint32_t kind) {
    if (!chunk) chunk = aiR32(m, G_DEFROOT);
    return findKind(m, chunk, kind, chunk, 0);
}
uint32_t ai_8c0736de(AiMem *m, uint32_t chunk) {
    if (!chunk) chunk = aiR32(m, G_DEFROOT);
    if (!chunk) return 0;
    uint32_t f = aiR32(m, chunk);
    if (!(f & 0x80000000u)) return chunk + 8u;
    return (f & 0x40000000u) ? chunk + 12u : 0u;
}
uint32_t ai_8c07385a(AiMem *m, uint32_t chunk, uint32_t kind) {
    if (!chunk) return 0;
    uint32_t f = aiR32(m, chunk);
    if (!(f & 0x80000000u)) return 0;
    return findKind(m, childAddr(m, chunk, f), kind, 0, 0);
}

/* ---- geometry ---- */
uint32_t ai_8c0a3f08(AiMem *m, float x0, float z0, float x1, float z1, float px, float pz) {
    (void)m;
    float a = z0 - z1, dz = z1 - z0, dx = x1 - x0, ndx = x0 - x1;
    float v = a * px, p;
    p = pz * dx; v = p + v;
    p = z0 * ndx; v = p + v;
    p = x0 * dz; v = p + v;
    return (int16_t)(uint16_t)aiMsrFtrc(v) > 0;
}

/* 0x8c0a39c8(segment, x, z): progress past the segment's cross line. */
static float crossing(AiMem *m, uint32_t seg, float x, float z) {
    return aiPathCrossing(aiPtr(m, seg, 0x20), x, z);
}
/* sqrt(dz*dz + dx*dx) as FMUL, FMAC, FSQRT; d = a - b in x/z */
static float distXZ(float dx, float dz) {
    float s = dz * dz, p = dx * dx;
    s = p + s;
    return aiMsrSqrt(s);
}
static float segDist(AiMem *m, uint32_t a, uint32_t b) {
    float dx = aiRF(m, a) - aiRF(m, b);
    float dz = aiRF(m, a + 8u) - aiRF(m, b + 8u);
    return distXZ(dx, dz);
}

/* ---- 0x8c0a64ba ---- */
void ai_8c0a64ba(AiMem *m) {
    if (aiR16(m, G_LOADED) == 0) return;
    for (uint32_t e = G_TABLE; e < G_TABLE + 0x1e0u; e += 24u)
        for (uint32_t k = 0; k < 5; k++) aiW32(m, e + 4u * k, 0);
    for (int32_t i = 0; i < aiRS32(m, G_COUNT); i++) aiW32(m, aiR32(m, G_BASE) + (uint32_t)i * SEG + 0x20u, 0);
    for (int32_t i = 1; i < aiRS32(m, G_COUNT); i++) {
        uint32_t b = aiR32(m, G_BASE);
        aiW32(m, b + (uint32_t)i * SEG + 0x24u, b + (uint32_t)(i - 1) * SEG);
    }
    uint32_t b = aiR32(m, G_BASE);
    aiW32(m, b + 0x24u, b + (uint32_t)(aiRS32(m, G_COUNT) - 1) * SEG);
}

/* ---- 0x8c0a59c8 ---- */
void ai_8c0a59c8(AiMem *m) {
    uint8_t inCorner = 0;
    int32_t best = 0, mid = 0; /* mid: r12 */
    float bestA = 0.0f;
    for (int32_t i = 0; i < aiRS32(m, G_COUNT); i++) aiW8(m, aiR32(m, G_BASE) + (uint32_t)i * SEG + 0x2au, 0);
    for (int32_t i = 0; i < aiRS32(m, G_COUNT); i++) {
        int32_t j = i;
        float sum = 0.0f;
        for (int k = 0; k < 3; k++) {
            int32_t next = (j == aiRS32(m, G_COUNT) - 1) ? 0 : j + 1;
            if (k == 2) mid = j;
            uint32_t b = aiR32(m, G_BASE);
            float d = aiRF(m, b + (uint32_t)next * SEG + 0x1cu) - aiRF(m, b + (uint32_t)j * SEG + 0x1cu);
            sum = sum + aiAngleWrap(d);
            j = (j == aiRS32(m, G_COUNT) - 1) ? 0 : j + 1;
        }
        float a = (0.0f > sum) ? -sum : sum;
        if (a > 1100.0f) aiW8(m, aiR32(m, G_BASE) + (uint32_t)mid * SEG + 0x2au, 1);
        if (aiR8(m, aiR32(m, G_BASE) + (uint32_t)mid * SEG + 0x2au)) {
            if (inCorner) {
                if (a > bestA) {
                    aiW8(m, aiR32(m, G_BASE) + (uint32_t)best * SEG + 0x2au, 0);
                    best = mid; bestA = a;
                }
            } else { inCorner = 1; best = mid; bestA = a; }
        } else { bestA = 0.0f; inCorner = 0; }
    }
    /* branch pass; inCorner and best carry over from the main line and between branches */
    for (int32_t b = 0; b < aiRS16(m, G_NBRANCH); b++) {
        uint32_t slot = G_BRANCH + 4u * (uint32_t)b;
        if (aiR32(m, aiR32(m, slot) + 0x20u) != 0) continue;
        bestA = 0.0f;
        int32_t i = 0;
        do {
            int32_t j = i, k = 0;
            float sum = 0.0f;
            while (aiR32(m, aiR32(m, slot) + (uint32_t)j * SEG + 0x20u) == 0) {
                if (k == 2) mid = j;
                uint32_t base = aiR32(m, slot);
                float d = aiRF(m, base + (uint32_t)(j + 1) * SEG + 0x1cu) - aiRF(m, base + (uint32_t)j * SEG + 0x1cu);
                sum = sum + aiAngleWrap(d);
                k++; j++;
                if (k >= 3) break;
            }
            float a = (0.0f > sum) ? -sum : sum;
            if (k == 3) {
                if (a > 1100.0f) aiW8(m, aiR32(m, slot) + (uint32_t)mid * SEG + 0x2au, 1);
                /* retail tests the MAIN line flag at the branch index */
                if (aiR8(m, aiR32(m, G_BASE) + (uint32_t)mid * SEG + 0x2au)) {
                    if (inCorner) {
                        if (a > bestA) {
                            aiW8(m, aiR32(m, slot) + (uint32_t)best * SEG + 0x2au, 0);
                            best = mid; /* bestA is not updated here, unlike the main pass */
                        } else {
                            aiW8(m, aiR32(m, slot) + (uint32_t)mid * SEG + 0x2au, 0);
                        }
                    } else { inCorner = 1; best = mid; bestA = a; }
                } else { bestA = 0.0f; inCorner = 0; }
            }
            i++;
        } while (aiR32(m, aiR32(m, slot) + (uint32_t)i * SEG + 0x20u) == 0 && !m->faults);
    }
}

/* ---- 0x8c0a5cae (tail 0x8c0a6478) ---- */
int32_t ai_8c0a5cae(AiMem *m, uint32_t slot, int32_t junction, int32_t number, uint32_t data) {
    (void)number;
    uint32_t segs = data + 4u;
    int32_t n = aiRS32(m, data);
    uint32_t bp = G_BRANCH + 4u * slot;
    uint32_t g = (uint32_t)(junction - 1);
    aiW32(m, bp, segs);
#define BR(i)   (aiR32(m, bp) + (uint32_t)(i) * SEG)
#define MAIN(i) (aiR32(m, G_BASE) + (uint32_t)(i) * SEG)
#define NMAIN   aiRS32(m, G_COUNT)
    for (int32_t i = 0; i < n; i++) aiW32(m, BR(i) + 0x20u, 0);

    uint32_t e0 = G_TABLE + g * 48u, e1 = G_TABLE + (g * 2u + 1u) * 24u;
    aiW32(m, e0, aiR32(m, bp));

    /* main-line segment where the branch leaves: nearest to branch segment 0, walked back */
    uint32_t first = aiR32(m, bp);
    float bestD = segDist(m, MAIN(0), first);
    int32_t from = 0;
    for (int32_t i = 0; i < NMAIN; i++) {
        float d = segDist(m, MAIN(i), first);
        if (bestD > d) { bestD = d; from = i; }
    }
    uint32_t saved = aiR32(m, bp);
    float r = crossing(m, MAIN(from), aiRF(m, saved), aiRF(m, saved + 8u));
    for (int32_t guard = 0; !(r > 0.0f); guard++) {
        if (guard > NMAIN || m->faults) return -1;
        if (from == 0) from = NMAIN;
        from--;
        uint32_t s = aiR32(m, bp);
        r = crossing(m, MAIN(from), aiRF(m, s), aiRF(m, s + 8u));
    }
    uint32_t fromOff = (uint32_t)from * SEG;
    aiW32(m, aiR32(m, G_BASE) + fromOff + 0x20u, e0);
    aiW32(m, e0 + 0x14u, fromOff + aiR32(m, G_BASE));
    aiW32(m, e0, aiR32(m, bp));

    /* main-line segment where the branch rejoins: nearest to the last one, walked forward */
    uint32_t b0 = aiR32(m, G_BASE), lastSeg = BR(n - 1);
    bestD = segDist(m, b0, lastSeg);
    int32_t to = 0;
    for (int32_t i = 0; i < NMAIN; i++) {
        float d = segDist(m, MAIN(i), BR(n - 1));
        if (bestD > d) { bestD = d; to = i; }
    }
    lastSeg = BR(n - 1);
    r = crossing(m, MAIN(to), aiRF(m, lastSeg), aiRF(m, lastSeg + 8u));
    for (int32_t guard = 0; !(0.0f > r); guard++) {
        if (guard > NMAIN || m->faults) return -1;
        to = (to == NMAIN - 1) ? 0 : to + 1;
        lastSeg = BR(n - 1);
        r = crossing(m, MAIN(to), aiRF(m, lastSeg), aiRF(m, lastSeg + 8u));
    }
    aiW32(m, BR(n - 1) + 0x20u, e1);
    aiW32(m, e1, MAIN(to));
    aiW32(m, e1 + 0x14u, BR(n - 1));

    /* headings; the last segment points along an extrapolation of the previous step */
    for (int32_t i = 0; i < n; i++) {
        uint32_t s;
        float nx, nz;
        if (i == n - 1) {
            s = BR(n - 1);
            uint32_t q = BR(n - 2);
            float x = aiRF(m, s), z = aiRF(m, s + 8u);
            nx = x + x; nx = nx - aiRF(m, q);
            nz = z + z; nz = nz - aiRF(m, q + 8u);
        } else {
            s = BR(i);
            nx = aiRF(m, s + SEG); nz = aiRF(m, s + SEG + 8u);
        }
        float dx = nx - aiRF(m, s);
        float dz = nz - aiRF(m, s + 8u);
        float u = aiMsrRadTo4096(aiMsrAtan2(-dz, dx));
        float h = 1024.0f - u;
        aiWF(m, s + 0x1cu, h);
        h = h + 4096.0f;
        aiWF(m, s + 0x1cu, h);
        aiWF(m, s + 0x1cu, aiMsrFmod(h, 4096.0f));
    }

    /* distance (+0x0c) and lateral offset (+0x10) against the main line */
    uint32_t cur = (from == NMAIN - 1) ? aiR32(m, G_BASE) : fromOff + aiR32(m, G_BASE) + SEG;
    for (int32_t k = 0; k < n; k++) {
        uint32_t off = (uint32_t)k * SEG;
        uint32_t p = off + aiR32(m, bp);
        float cc = crossing(m, cur, aiRF(m, p), aiRF(m, p + 8u));
        for (int32_t guard = 0; cc > 0.0f; guard++) {
            if (guard > NMAIN || m->faults) return -1;
            cur = (cur == MAIN(NMAIN - 1)) ? aiR32(m, G_BASE) : cur + SEG;
            p = off + aiR32(m, bp);
            cc = crossing(m, cur, aiRF(m, p), aiRF(m, p + 8u));
        }
        uint32_t prev = (cur != aiR32(m, G_BASE)) ? cur - SEG : MAIN(NMAIN - 1);
        p = off + aiR32(m, bp);
        float cp = crossing(m, prev, aiRF(m, p), aiRF(m, p + 8u));
        float t = cp * 4096.0f, den = cp - cc;
        t = t / den;
        float ix = aiRF(m, cur) - aiRF(m, prev);
        ix = ix * t; ix = ix / 4096.0f; ix = ix + aiRF(m, prev);
        float iz = aiRF(m, cur + 8u) - aiRF(m, prev + 8u);
        iz = iz * t; iz = iz / 4096.0f; iz = iz + aiRF(m, prev + 8u);
        float dx = aiRF(m, p) - ix, dz = aiRF(m, p + 8u) - iz;
        aiWF(m, p + 0x10u, distXZ(dx, dz));
        p = aiR32(m, bp) + off;
        if (ai_8c0a3f08(m, aiRF(m, prev), aiRF(m, prev + 8u), aiRF(m, cur), aiRF(m, cur + 8u),
                        aiRF(m, p), aiRF(m, p + 8u))) {
            p = aiR32(m, bp) + off;
            aiWF(m, p + 0x10u, aiRF(m, p + 0x10u) * -1.0f);
        }
        float s = aiRF(m, cur + 0x0cu) - aiRF(m, prev + 0x0cu);
        if (0.0f > s) s = s + aiRF(m, G_LAP);
        s = s * t;
        p = aiR32(m, bp) + off;
        s = s / 4096.0f;
        s = s + aiRF(m, prev + 0x0cu);
        aiWF(m, p + 0x0cu, s);
        p = aiR32(m, bp) + off;
        if (aiRF(m, p + 0x0cu) > aiRF(m, G_LAP)) {
            p = aiR32(m, bp) + off;
            aiWF(m, p + 0x0cu, aiRF(m, p + 0x0cu) - aiRF(m, G_LAP));
        }
    }

    /* spread the end-to-end distance over the branch in proportion to its own step lengths */
    uint32_t base = aiR32(m, bp);
    float span = aiRF(m, base + (uint32_t)(n - 1) * SEG + 0x0cu) - aiRF(m, base + 0x0cu);
    if (0.0f > span) span = span + aiRF(m, G_LAP);
    float total = 0.0f;
    for (int32_t i = 0; i < n - 1; i++) total = total + segDist(m, BR(i + 1), BR(i));
    float ratio = span / total;
    for (int32_t i = 0; i < n - 1; i++) {
        float len = segDist(m, BR(i + 1), BR(i));
        uint32_t s = BR(i);
        float d = aiRF(m, s + 0x0cu), q = ratio * len;
        aiWF(m, s + SEG + 0x0cu, q + d);
        s = BR(i);
        if (aiRF(m, s + SEG + 0x0cu) > aiRF(m, G_LAP))
            aiWF(m, s + SEG + 0x0cu, aiRF(m, s + SEG + 0x0cu) - aiRF(m, G_LAP));
    }

    for (int32_t i = 1; i < n; i++) {
        aiW32(m, BR(i) + 0x24u, BR(i - 1));
        uint32_t s = BR(i);
        aiWF(m, s + 0x18u, aiRF(m, s + 0x18u) * -1.0f);
    }
    aiW32(m, aiR32(m, bp) + 0x24u, fromOff + aiR32(m, G_BASE));
    uint32_t s = aiR32(m, bp);
    aiWF(m, s + 0x18u, aiRF(m, s + 0x18u) * -1.0f);
    return 0;
#undef BR
#undef MAIN
#undef NMAIN
}

/* ---- 0x8c0a3c4c through the existing port aiBrainTunablesInit ---- */
static void tunables(AiMem *m) {
    AiBrainWorld w;
    memset(&w, 0, sizeof w);
    uint8_t *g = aiPtr(m, AIG_BASE, AIG_SIZE);
    if (m->faults) return;
    memcpy(w.g, g, AIG_SIZE);
    aiBrainTunablesInit(&w);
    memcpy(g, w.g, AIG_SIZE);
}

/* Main-line transform through the existing port aiPathLoadMain. That function also does the
 * link and corner passes, which retail runs later (0x8c0a64ba, 0x8c0a59c8), so the fields they
 * own (+0x20, +0x24, +0x2a) are put back. */
static int32_t loadMain(AiMem *m, uint32_t segs, int32_t n) {
    int32_t rec = n > 0 ? n : 1;
    if (n > 0x7fff) return -1;
    uint8_t *p = aiPtr(m, segs, (uint32_t)rec * SEG);
    if (m->faults) return -1;
    /* saved in blocks to bound stack use on the 3DS */
    static uint32_t keep[2048][3];
    if (rec > 2048) return -1;
    for (int32_t i = 0; i < rec; i++) {
        memcpy(&keep[i][0], p + (uint32_t)i * SEG + 0x20, 8);
        keep[i][2] = p[(uint32_t)i * SEG + 0x2a];
    }
    AiPath path;
    path.lapLength = aiRF(m, G_LAP);
    aiPathLoadMain(&path, p, segs, 0, n);
    for (int32_t i = 0; i < rec; i++) {
        memcpy(p + (uint32_t)i * SEG + 0x20, &keep[i][0], 8);
        p[(uint32_t)i * SEG + 0x2a] = (uint8_t)keep[i][2];
    }
    aiWF(m, G_LAP, path.lapLength);
    return 0;
}

/* Default grid placement inside 0x8c0a6544: car k on main segment k, alternating sides. */
static void placeCars(AiMem *m) {
    for (int32_t k = 0; k < aiRS32(m, G_NCARS) && !m->faults; k++) {
        uint32_t car = CARS + (uint32_t)k * AI_ROUTE_CARSTRIDE;
        uint32_t a = aiR32(m, G_BASE) + (uint32_t)k * SEG, b = a + SEG;
        float pos[3] = {aiRF(m, a), aiRF(m, a + 4u), aiRF(m, a + 8u)};
        float v[3];
        v[0] = aiRF(m, a) - aiRF(m, b);
        v[1] = aiRF(m, a + 4u) - aiRF(m, b + 4u);
        v[2] = aiRF(m, a + 8u) - aiRF(m, b + 8u);
        float lift; uint32_t bits = 0x3e4ccccdu; memcpy(&lift, &bits, 4);
        pos[1] = pos[1] + lift;
        pos[0] = pos[0] + 1.0f;
        float basis[16];
        uint8_t *rec = aiPtr(m, car, 0x40);
        memcpy(basis, rec, sizeof basis);
        camBasisFromForward(basis, v);                      /* 0x8c02c1c4 */
        memcpy(rec, basis, sizeof basis);
        v[1] = 0.0f;
        camNormalize(v, v);                                 /* 0x8c02bfdc */
        v[0] = v[0] * 1.5f;
        v[2] = v[2] * 1.5f;
        float sx = (k & 1) ? v[2] : -v[2];
        float sz = (k & 1) ? -v[0] : v[0];
        aiWF(m, car + 0x30u, pos[0] + sx);
        aiWF(m, car + 0x34u, pos[1]);
        aiWF(m, car + 0x38u, pos[2] + sz);
    }
}

/* ---- 0x8c0a6544 ---- */
int32_t ai_8c0a6544(AiMem *m) {
    aiW16(m, G_LOADED, 0);
    uint32_t root = aiR32(m, G_HANDLE);
    uint32_t pl = ai_8c0736de(m, root);
    aiWF(m, G_ROUTEF, pl ? aiRF(m, pl) : 0.0f);
    uint32_t c24 = ai_8c07385a(m, root, 0x24);
    if (!c24) return AI_ROUTE_NONE;
    uint32_t first = ai_8c0735e8(m, c24, 0x25);
    if (!first) return AI_ROUTE_NONE;

    int32_t groups[MAX_GROUPS] = {0};
    int32_t branches = 0, guard = 0;
    for (uint32_t item = first; item; item = ai_8c07365e(m, item, 0x25)) {
        if (++guard > WALK_LIMIT) return AI_ROUTE_BAD;
        uint32_t d = ai_8c0736de(m, item);
        if (!d) continue;
        int32_t junction = aiRS16(m, d + 6u);
        if (junction != 0) {
            if (junction < 1 || junction > MAX_GROUPS) return AI_ROUTE_BAD;
            branches++;
            groups[junction - 1]++;
            continue;
        }
        int32_t n = aiRS32(m, d + 8u);
        uint32_t segs = d + 12u;
        aiW32(m, G_BASE, segs);
        aiW32(m, G_COUNT, (uint32_t)n);
        if (loadMain(m, segs, n)) return AI_ROUTE_BAD;
        aiW8(m, G_BYTE_A41, 0);
        aiW32(m, G_ROUTEI, 2);
        placeCars(m);
        tunables(m);
        aiW16(m, G_LOADED, 1);
        if (m->faults) return AI_ROUTE_FAULT;
    }
    if (aiR16(m, G_LOADED) == 0) return AI_ROUTE_NONE;
    ai_8c0a64ba(m);
    for (uint32_t item = first; item; item = ai_8c07365e(m, item, 0x25)) {
        uint32_t d = ai_8c0736de(m, item);
        if (!d) continue;
        int32_t number = aiRS16(m, d + 4u), junction = aiRS16(m, d + 6u);
        if (junction <= 0) continue;
        int32_t before = 0;
        for (int32_t k = 1; k < junction; k++) before += groups[k - 1];
        if (ai_8c0a5cae(m, (uint32_t)(before + number - 1), junction, number, d + 8u))
            return m->faults ? AI_ROUTE_FAULT : AI_ROUTE_BAD;
    }
    aiW16(m, G_NBRANCH, (uint32_t)branches);
    ai_8c0a59c8(m);
    return m->faults ? AI_ROUTE_FAULT : AI_ROUTE_OK;
}

int32_t aiRouteLoad(AiRoute *r, uint8_t *container, uint32_t size, uint32_t addr,
                    int32_t carCount, uint8_t *cars) {
    memset(r, 0, sizeof *r);
    AiMem *m = &r->mem;
    aiMemInit(m);
    int bad = 0;
    bad |= aiMemMap(m, G_TABLE, sizeof r->table, r->table);
    bad |= aiMemMap(m, AIG_BASE, sizeof r->globals, r->globals);
    bad |= aiMemMap(m, G_HANDLE, 4, r->handle);
    bad |= aiMemMap(m, G_DEFROOT, 4, r->defRoot);
    bad |= aiMemMap(m, G_NCARS, 4, r->carCount);
    bad |= aiMemMap(m, G_ROUTEF, sizeof r->tune, r->tune);
    bad |= aiMemMap(m, G_ERRNO, 4, r->err);
    bad |= aiMemMap(m, addr, size, container);
    if (carCount > 0 && cars) bad |= aiMemMap(m, CARS, (uint32_t)carCount * AI_ROUTE_CARSTRIDE, cars);
    else carCount = 0;
    if (bad) return AI_ROUTE_FAULT;
    aiW32(m, G_HANDLE, addr);
    aiW32(m, G_NCARS, (uint32_t)carCount);
    int32_t before = aiMsrErrno;
    aiMsrErrno = 0;
    int32_t rc = ai_8c0a6544(m);
    if (aiMsrErrno) aiW32(m, G_ERRNO, (uint32_t)aiMsrErrno);
    else aiMsrErrno = before;
    return m->faults ? AI_ROUTE_FAULT : rc;
}
