#include "ai_obsA.h"

#define SPL_COUNT 0x8c5489ccu /* i32: main-line segment count */
#define SPL_BASE  0x8c5489d0u /* main-line segment array */
#define LAP_LEN   0x8c548a2cu /* float: lap length */
#define SEGSZ     68u

/* Following segment, as inlined by retail. 'base' is the value the caller already holds in r6.
 * A segment with a junction pointer (+0x20) that lies outside the main line follows *junction;
 * everything else steps by 68 bytes and wraps from the last main segment to 'base'. */
static uint32_t nextSeg(AiMem *m, uint32_t s, uint32_t base){
    if (aiR32(m, s + 0x20) != 0) {
        uint32_t b = aiR32(m, SPL_BASE);
        if (s < b || s > (aiR32(m, SPL_COUNT) - 1u) * SEGSZ + aiR32(m, SPL_BASE))
            return aiR32(m, aiR32(m, s + 0x20));
    }
    return s == (aiR32(m, SPL_COUNT) - 1u) * SEGSZ + base ? base : s + SEGSZ;
}

/* Heading difference in 4096-per-turn units, wrapped once into [-2048, 2048]. */
static float wrapHeading(float d){
    if (d > 2048.0f) d = d - 4096.0f;
    else if (-2048.0f > d) d = d + 4096.0f;
    return d;
}

void ai_8c09e3d2(AiMem *m, uint32_t car, uint32_t seg){
    if (aiR8(m, car + 0x122) != 0 || aiR8(m, car + 0x133) != 0) return;
    float margin = 1.5f;
    float pos = aiRF(m, car + 0x38), lap = aiRF(m, LAP_LEN);
    pos = pos + 40.0f;
    if (pos > lap) pos = pos - lap;
    uint32_t base = aiR32(m, SPL_BASE);
    uint32_t prev = seg != base ? seg - SEGSZ : (aiR32(m, SPL_COUNT) - 1u) * SEGSZ + base;
    float t = pos - aiRF(m, prev + 0x0c);
    if (0.0f > t) t = t + lap;
    float span = aiRF(m, seg + 0x0c) - aiRF(m, prev + 0x0c);
    if (0.0f > span) span = span + lap;
    /* interpolate the two edge values: +0x18 and +0x14 */
    float d18 = aiRF(m, seg + 0x18) - aiRF(m, prev + 0x18);
    float lo = t * d18; lo = lo / span; lo = lo + aiRF(m, prev + 0x18);
    float d14 = aiRF(m, seg + 0x14) - aiRF(m, prev + 0x14);
    float hi = t * d14; hi = hi / span; hi = hi + aiRF(m, prev + 0x14);
    float a = aiRF(m, car + 0x3c);
    hi = hi - margin;
    lo = lo + margin;
    if (a > hi || a > aiRF(m, car + 0x48)) {
        aiW8(m, car + 0x127, 1);
        aiWF(m, car + 0x50, hi);
        return;
    }
    a = aiRF(m, car + 0x3c);
    if (lo > a || aiRF(m, car + 0x4c) > a) {
        aiW8(m, car + 0x127, 2);
        aiWF(m, car + 0x50, lo);
        return;
    }
    aiW8(m, car + 0x127, 0);
}

void ai_8c09e4ba(AiMem *m, uint32_t car, float decel){
    float v = aiRF(m, car + (aiRF(m, car + 0x7c) > aiRF(m, car + 0x8c) ? 0x8c : 0x88));
    float cur = aiRF(m, car + 0x7c);
    float vv = v * v, cc = cur * cur;
    float gap = aiRF(m, car + 0x80) - cur;
    vv = vv - cc;
    aiWF(m, car + 0xa0, gap);
    float k = decel * 2.0f;
    float oldBrakeIn = aiRF(m, car + 0x98);
    uint32_t seg = aiR32(m, car + 4);
    k = -k;
    float need = vv / k;
    uint32_t base = aiR32(m, SPL_BASE);
    /* three segments of heading change are summed and compared with 200; the result is unused */
    uint32_t s = nextSeg(m, seg, base), p = seg;
    float turn = 0.0f;
    for (int i = 0; i < 3; i++) {
        float d = wrapHeading(aiRF(m, s + 0x1c) - aiRF(m, p + 0x1c));
        if (0.0f > d) d = -d;
        turn = turn + d;
        p = s;
        s = nextSeg(m, s, base);
    }
    (void)turn;

    if (need > gap) {
        if (aiRF(m, car + 0x94) > 0.0f) {
            aiWF(m, car + 0x90, 0.0f);
        } else {
            float x = aiRF(m, car + 0x10c);
            if (!(x > x)) { float b = aiRF(m, car + 0x98); aiWF(m, car + 0x9c, b + 0.1f); }
            else aiWF(m, car + 0x9c, 1.0f);              /* unreachable: x > x */
        }
    } else {
        if (aiRF(m, car + 0x94) > 0.0f) {
            aiW32(m, car + 0x90, aiR32(m, car + 0x94));
        } else {
            float b = aiRF(m, car + 0x98);
            aiWF(m, car + 0x9c, b + -0.1f);
            if (!(0.1f > aiRF(m, car + 0x98))) {
                if (0.1f > aiRF(m, car + 0x9c)) aiWF(m, car + 0x9c, 0.1f);
            }
        }
    }
    if (0.0f > aiRF(m, car + 0x9c)) aiWF(m, car + 0x9c, 0.0f);
    if (aiR8(m, car + 0x125) != 0) {
        if (oldBrakeIn > aiRF(m, car + 0x9c)) aiWF(m, car + 0x9c, oldBrakeIn);
        if (aiRF(m, car + 0x90) > aiRF(m, car + 0x94)) aiW32(m, car + 0x90, aiR32(m, car + 0x94));
    }
    if (aiRF(m, car + 0x9c) > 1.0f) aiWF(m, car + 0x9c, 1.0f);
}

void ai_8c09e794(AiMem *m, uint32_t car){
    if (!(aiRF(m, car + 0x98) == 0.0f)) {
        float b = aiRF(m, car + 0x98);
        aiWF(m, car + 0x9c, b + -0.1f);
        if (0.0f > aiRF(m, car + 0x9c)) aiWF(m, car + 0x9c, 0.0f);
    } else {
        aiWF(m, car + 0x9c, 0.0f);
        aiWF(m, car + 0xa0, 0.0f);
        float x = aiRF(m, car + 0x94);
        if (x > 0.0f) aiWF(m, car + 0x90, x + 0.1f);
        else aiWF(m, car + 0x90, 0.1f);
        if (aiRF(m, car + 0x90) > 1.0f) aiWF(m, car + 0x90, 1.0f);
    }
}

uint32_t ai_8c09e97a(AiMem *m, uint32_t seg, float range){
    uint32_t s = seg;
    float dist = 0.0f, sum = 0.0f;
    int32_t i = 0;
    while (range > dist && i < (int32_t)(aiR32(m, SPL_COUNT) - 1u)) {
        uint32_t nx = nextSeg(m, s, aiR32(m, SPL_BASE));
        float d = wrapHeading(aiRF(m, nx + 0x1c) - aiRF(m, s + 0x1c));
        dist = aiRF(m, s + 0x0c);            /* distance of the segment being left */
        dist = dist - aiRF(m, seg + 0x0c);
        sum = sum + d;
        if (0.0f > dist) dist = dist + aiRF(m, LAP_LEN);
        s = nextSeg(m, s, aiR32(m, SPL_BASE));
        i++;
    }
    return 0.0f > sum ? 1u : 0xffffffffu;
}

uint32_t ai_8c09ea94(AiMem *m, uint32_t seg, float range){
    int32_t limit = (int32_t)(aiR32(m, SPL_COUNT) - 1u);
    uint32_t base = aiR32(m, SPL_BASE);
    uint32_t prev = seg, s = nextSeg(m, seg, base);
    float dist = 0.0f;
    int32_t i = 0;
    while (range > dist && i < limit) {
        float d = wrapHeading(aiRF(m, s + 0x1c) - aiRF(m, prev + 0x1c));
        if (0.0f > d) d = -d;
        if (d > 100.0f) return 1;
        prev = s;
        s = nextSeg(m, s, base);
        dist = aiRF(m, s + 0x0c) - aiRF(m, seg + 0x0c);
        i++;
        if (0.0f > dist) dist = dist + aiRF(m, LAP_LEN);
    }
    return 0;
}
