/* Overtake leaves, part B: retail 0x8c09ecea, 0x8c09ef22, 0x8c09efe4, 0x8c09fca4, 0x8c09fcf8,
 * 0x8c09fd66, 0x8c0a1190. Float operation order follows the disassembly. */
#include "ai_obsB.h"
#include "aidriver_math.h"

#define SPL_COUNT 0x8c5489ccu
#define SPL_BASE  0x8c5489d0u
#define LAP_LEN   0x8c548a2cu
#define SEG_SIZE  68u

/* Inline segment advance used by 0x8c09efe4 and 0x8c09fd66: a main-line segment (or one with no
 * junction pointer) steps to the next record, wrapping last -> base; a branch segment with a
 * junction pointer jumps to *junction. */
static uint32_t nextSeg(AiMem *m, uint32_t s){
    uint32_t junction = aiR32(m, s + 0x20);
    if (junction != 0) {
        if (s < aiR32(m, SPL_BASE) || s > (aiR32(m, SPL_COUNT) - 1u) * SEG_SIZE + aiR32(m, SPL_BASE))
            return aiR32(m, aiR32(m, s + 0x20));
    }
    uint32_t base = aiR32(m, SPL_BASE);
    if (s == (aiR32(m, SPL_COUNT) - 1u) * SEG_SIZE + base) return base;
    return s + SEG_SIZE;
}

void ai_8c09ecea(AiMem *m, uint32_t car, uint32_t flag){
    int hold = aiRF(m, car + 0x88) == 3.0f && (uint8_t)flag == 0;
    if (hold || !(aiRF(m, car + 0x7c) > 0.4f)) {
        if (!(aiRF(m, car + 0x98) == 0.0f)) {
            float b = aiRF(m, car + 0x98);
            aiWF(m, car + 0x9c, b + -0.1f);
            if (0.0f > aiRF(m, car + 0x9c)) aiWF(m, car + 0x9c, 0.0f);
            return;
        }
        aiWF(m, car + 0x9c, 0.0f);
        aiWF(m, car + 0xa0, 0.0f);
        /* the original also tests +0x104, +0xa8 and +0x7c here and discards the results */
        float x = aiRF(m, car + 0x94);
        if (x > 0.0f) aiWF(m, car + 0x90, x + 0.1f);
        else aiWF(m, car + 0x90, 0.1f);
        if (aiRF(m, car + 0x90) > 1.0f) aiWF(m, car + 0x90, 1.0f);
        return;
    }
    if (aiRF(m, car + 0x7c) > aiRF(m, car + 0x88)) {
        if (0.3f > aiRF(m, car + 0x7c)) {
            aiWF(m, car + 0x88, 3.0f);
            aiW32(m, car + 0x118, (uint32_t)aiRS16(m, aiR32(m, car + 4) + 0x28));
        } else if (!(aiRF(m, car + 0x98) > 0.0f)) {
            aiWF(m, car + 0x9c, 0.0f);
            aiWF(m, car + 0x90, 0.0f);
        }
        aiW32(m, car + 0x9c, aiR32(m, car + 0x98));
        aiW32(m, car + 0x90, aiR32(m, car + 0x94));
        return;
    }
    if ((uint8_t)flag != 0 && aiRF(m, car + 0x7c) > 0.2f) {
        aiWF(m, car + 0x90, 0.0f);
        float b = aiRF(m, car + 0x98);
        aiWF(m, car + 0x9c, b + 0.1f);
        if (aiRF(m, car + 0x9c) > 1.0f) aiWF(m, car + 0x9c, 0.0f);
        return;
    }
    if (!(aiRF(m, car + 0x88) > aiRF(m, car + 0x7c))) return;
    uint32_t mode = aiR32(m, 0x8c114920u);
    if (mode == 0) {
        aiWF(m, car + 0x9c, 0.0f);
        aiWF(m, car + 0x90, 0.0f);
        return;
    }
    const float k = 0.9f;
    int plain = mode == 1 || (mode == 3 && aiR32(m, 0x8c1a3f40u) == 1);
    int ease = mode == 2 || (mode == 4 && aiR32(m, 0x8c1a3f40u) == 1);
    if (plain) {
        aiWF(m, car + 0x9c, aiRF(m, car + 0x9c) * k);
        aiWF(m, car + 0x90, aiRF(m, car + 0x90) * k);
    } else if (ease) {
        aiWF(m, car + 0x9c, aiRF(m, car + 0x9c) * k);
        float t = -aiRF(m, car + 0x90), v = aiRF(m, car + 0x90);
        t = t + 1.0f;
        float p = 0.1f * t;
        aiWF(m, car + 0x90, v + p);
    }
}

void ai_8c09ef22(AiMem *m, uint32_t car, uint32_t flag){
    if ((uint8_t)flag != 0) {
        if (!(aiRF(m, car + 0x94) == 0.0f)) {
            float t = aiRF(m, car + 0x94);
            aiWF(m, car + 0x90, t + -0.1f);
            if (0.0f > aiRF(m, car + 0x90)) aiWF(m, car + 0x90, 0.0f);
        } else {
            float b = aiRF(m, car + 0x98);
            aiWF(m, car + 0x9c, b + 0.1f);
            if (aiRF(m, car + 0x9c) > 1.0f) aiWF(m, car + 0x9c, 0.0f);
        }
        return;
    }
    if (aiRF(m, car + 0x10) > aiRF(m, car + 0x7c)) {
        aiWF(m, car + 0x9c, 0.0f);
        float t = aiRF(m, car + 0x94);
        aiWF(m, car + 0x90, t + 0.1f);
        if (aiRF(m, car + 0x90) > 1.0f) aiWF(m, car + 0x90, 1.0f);
        return;
    }
    float step = aiRF(m, car + 0x80) > aiRF(m, car + 0x7c) ? 0.05f : -0.05f;
    float t = aiRF(m, car + 0x94);
    aiWF(m, car + 0x90, t + step);
    float v = aiRF(m, car + 0x90);
    if (v > 1.0f) aiWF(m, car + 0x90, 1.0f);
    else if (0.1f > v) aiWF(m, car + 0x90, 0.1f);
}

void ai_8c0a1190(AiMem *m, uint32_t car){
    if (!(aiRF(m, car + 0x94) == 0.0f)) {
        float t = aiRF(m, car + 0x94);
        aiWF(m, car + 0x90, t + -0.2f);
        if (0.0f > aiRF(m, car + 0x90)) aiWF(m, car + 0x90, 0.0f);
    } else if (!(aiRF(m, car + 0x98) == 0.0f)) {
        float b = aiRF(m, car + 0x98);
        aiWF(m, car + 0x9c, b + 0.1f);
        if (aiRF(m, car + 0x9c) > 1.0f) aiWF(m, car + 0x9c, 1.0f);
    } else {
        aiWF(m, car + 0x9c, 0.1f);
    }
}

float ai_8c09efe4(AiMem *m, uint32_t car, uint32_t target){
    uint32_t prev = aiR32(m, car + 4);
    float cx = aiRF(m, car + 0x20), cz = aiRF(m, car + 0x28);
    float dz = aiRF(m, prev + 8) - cz;
    float dx = aiRF(m, prev) - cx;
    float q = dz * dz, p = dx * dx;
    q = q + p;
    float len = aiMsrSqrt(q);
    uint32_t s = nextSeg(m, prev);
    /* the original loops for ever if 'target' is unreachable; stop on a memory fault */
    uint32_t faults = m->faults;
    for (uint32_t guard = 0; s != target && m->faults == faults && guard < 0x10000u; guard++) {
        dx = aiRF(m, s) - aiRF(m, prev);
        dz = aiRF(m, s + 8) - aiRF(m, prev + 8);
        q = dz * dz; p = dx * dx; q = q + p;
        len = len + aiMsrSqrt(q);
        prev = s;
        s = nextSeg(m, s);
    }
    dx = aiRF(m, s) - aiRF(m, prev);
    dz = aiRF(m, s + 8) - aiRF(m, prev + 8);
    q = dz * dz; p = dx * dx; q = q + p;
    len = len + aiMsrSqrt(q);
    return len;
}

uint32_t ai_8c09fca4(AiMem *m, uint32_t car, uint32_t other){
    (void)car; /* the original's tests on +0x7c, +0x128 and +0x38 have no effect */
    return (uint32_t)aiMsrFtrc(aiRF(m, other + 0xec));
}

void ai_8c09fcf8(AiMem *m, uint32_t car, uint32_t other, float f4, float f5){
    if (!(aiRF(m, car + 0x7c) > aiRF(m, other + 0x7c))) return;
    uint32_t target = aiR32(m, car + 0x0c);
    float v = aiRF(m, car + 0x7c);
    if (v > aiRF(m, target + 0x7c)) {
        float d = aiRF(m, target + 0x38) - aiRF(m, car + 0x38);
        if (0.0f > d) d = d + aiRF(m, LAP_LEN);
        float a = v - aiRF(m, target + 0x7c);
        float b = v - aiRF(m, other + 0x7c);
        float tOld = d / a;
        float tNew = f4 / b;
        if (!(tOld > tNew)) return;
    } else if (!(aiRF(m, target + 0x7c) > v)) {
        return;
    }
    aiW32(m, car + 0x0c, other);
    aiWF(m, car + 0xe4, f5);
    aiWF(m, car + 0xe8, f4);
}

uint32_t ai_8c09fd66(AiMem *m, uint32_t car, uint32_t other){
    uint32_t s = aiR32(m, car + 4);
    for (int i = 0; i < 10; i++) s = nextSeg(m, s);
    float room, edge;
    if (aiRF(m, other + 0x3c) > aiRF(m, car + 0x3c)) {
        uint32_t c = aiR32(m, car + 4);
        float lo = aiRF(m, c + 0x10);
        room = aiRF(m, c + 0x14) - lo;
        room = room - aiRF(m, s + 0x14);
        edge = aiRF(m, s + 0x10);
    } else {
        uint32_t c = aiR32(m, car + 4);
        float hi = aiRF(m, c + 0x18);
        room = aiRF(m, c + 0x10) - hi;
        room = room - aiRF(m, s + 0x10);
        edge = aiRF(m, s + 0x18);
    }
    room = room + edge;
    return room > 1.0f ? 1u : 0u;
}
