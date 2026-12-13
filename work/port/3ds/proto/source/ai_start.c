/* Race-start passes of the CARS init 0x8c03b3e2, see ai_start.h. */
#include "ai_start.h"

void ai_8c07e890(AiMem *m){
    for (int32_t i = 0; i < aiRS32(m, 0x8c1860f8u) && !m->faults; i++) {
        uint32_t D = 0x8c1a2ae4u + (uint32_t)i * 0x28cu;
        aiW32(m, 0x8c1a3a2cu + 4u * (uint32_t)i, (uint32_t)i);   /* G+0x1d9e8 */
        aiW32(m, D + 0x1f4u, (uint32_t)i);
        aiW32(m, D + 0x1fcu, (uint32_t)i);
        aiW32(m, D + 0x200u, aiR32(m, 0x8c545718u));              /* clock, via 0x8c0982a0 */
        aiW32(m, D + 0x204u, 0xffffffffu);
        aiW32(m, D + 0x208u, 0xffffffffu);
        aiW32(m, D + 0x20cu, 0);
        aiW32(m, D + 0x210u, 0);
    }
}

/* Cars on both sides of the start line: those in the first half of the lap get one lap more. */
void ai_8c09de00(AiMem *m){
    int32_t n = aiRS32(m, 0x8c1860f8u);
    float lo = aiRF(m, 0x8c5481fcu + 0x38u), hi = lo;
    for (int32_t i = 1; i < n && !m->faults; i++) {
        float s = aiRF(m, 0x8c5481fcu + (uint32_t)i * 0x144u + 0x38u);
        if (s > hi) hi = s;
        if (lo > s) lo = s;
    }
    float half = aiRF(m, 0x8c548a2cu) / 2.0f;
    if (!(hi - lo > half)) return;
    for (int32_t i = 0; i < n && !m->faults; i++) {
        uint32_t A = 0x8c5481fcu + (uint32_t)i * 0x144u;
        if (half > aiRF(m, A + 0x38u)) aiW8(m, A + 0x128u, aiR8(m, A + 0x128u) + 1u);
    }
}
