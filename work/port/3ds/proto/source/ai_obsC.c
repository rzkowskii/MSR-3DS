/* Obstacle scan 0x8c09e800 (0x8c09e800..0x8c09e978, caller 0x8c09f130). Float operation order
 * follows the disassembly. */
#include "ai_obsC.h"
#include "ai_geom.h"
#include "ai_obsA.h"
#include "ai_obsB.h"

#define CARS     0x8c51f79cu
#define CAR_SIZE 0x508u

/* Probe from car position + 2*dir, along dir, length 2. The hit distance is never used. */
static int probe(AiMem *m, uint32_t car, const float dir[3]){
    float origin[3], hit = 0.0f, t;
    t = 2.0f * dir[0]; origin[0] = aiRF(m, car + 0x20) + t;
    origin[1] = aiRF(m, car + 0x24);
    t = 2.0f * dir[2]; origin[2] = aiRF(m, car + 0x28) + t;
    return aiGeomRay(m, origin, dir, &hit, 2.0f);
}

void ai_8c09e800(AiMem *m, uint32_t car){
    int32_t state = aiRS8(m, car + 0x12c);
    if (state == 2) {
        /* row 2 (+0x20) of the car record selected by the signed byte car+0x121 */
        float dir[3];
        for (int i = 0; i < 3; i++) {
            uint32_t rec = CARS + (uint32_t)(aiRS8(m, car + 0x121) * (int32_t)CAR_SIZE);
            dir[i] = aiRF(m, rec + 0x20 + 4u * (uint32_t)i);
        }
        if (!probe(m, car, dir)) {                          /* nothing ahead */
            if (aiR32(m, car + 0x114) == 0xffffffffu) ai_8c09e794(m, car);
            return;
        }
        dir[0] = dir[0] * -1.0f;                            /* y is not flipped */
        dir[2] = dir[2] * -1.0f;
        if (!probe(m, car, dir)) { ai_8c0a1190(m, car); return; }
        if (0.3f > aiRF(m, car + 0x7c)) ai_8c09e794(m, car);
        else ai_8c0a1190(m, car);
    } else if (state == 3) {
        if (aiR32(m, car + 0x114) != 0) ai_8c0a1190(m, car);
        else ai_8c09e794(m, car);
    } else if (state == 4) {
        if (0.3f > aiRF(m, car + 0x7c)) ai_8c09e794(m, car);
        else ai_8c0a1190(m, car);
    } else if (state == 11) {
        ai_8c09e794(m, car);
    }
}
