/* Port of 0x8c07e900 (race order and gaps), from the decode in qa/vehicle-dynamics-scout.md,
 * checked against the oracle by tools/check_aidriver_rank.py. */
#include "aidriver_rank.h"
#include <string.h>

static float RF(const uint8_t *p, int o) { float f; memcpy(&f, p + o, 4); return f; }
static void WF(uint8_t *p, int o, float f) { memcpy(p + o, &f, 4); }
static int32_t RI(const uint8_t *p, int o) { int32_t v; memcpy(&v, p + o, 4); return v; }
static void WI(uint8_t *p, int o, int32_t v) { memcpy(p + o, &v, 4); }
#define CT(w, i) ((w)->blocks + (int32_t)(i) * 0x144)
#define REC(w, i) ((w)->drivers + (int32_t)(i) * AI_DRIVER_RECORD_SIZE)

void aiRaceOrderUpdate(AiRankWorld *w) {
    int32_t n = w->carCount;
    for (int32_t i = 0; i < n; i++) {
        int8_t rank = (int8_t)CT(w, i)[0x129];
        w->order[rank - 1] = i;
    }
    for (int32_t k = 0; k < n; k++) {
        int32_t car = w->order[k];
        uint8_t *r = REC(w, car) + 0x1f4;
        if (RI(r, 0) != k) {
            WF(r, 12, w->clock);
            WI(r, 8, RI(r, 0));
            WI(r, 0, k);
        }
        WI(r, 16, (k == 0) ? -1 : w->order[k - 1]);
        WI(r, 20, (k == w->carCount - 1) ? -1 : w->order[k + 1]);
        int32_t ah = RI(r, 16);
        if (ah != -1) {
            float d = RF(CT(w, ah), 0x38) - RF(CT(w, car), 0x38);
            WF(r, 24, d);
            if (d == 0.0f) WF(r, 24, 0.01f);
        } else WF(r, 24, 0.0f);
        int32_t bh = RI(r, 20);
        if (bh != -1) {
            float d = RF(CT(w, car), 0x38) - RF(CT(w, bh), 0x38);
            WF(r, 28, d);
            if (d == 0.0f) WF(r, 28, 0.01f);
        } else WF(r, 28, 0.0f);
        if (0.0f > RF(r, 24)) WF(r, 24, RF(r, 24) + w->lapLength);
        if (0.0f > RF(r, 28)) WF(r, 28, RF(r, 28) + w->lapLength);
    }
    float s = RF(CT(w, w->order[0]), 0x38) - RF(CT(w, w->order[w->carCount - 1]), 0x38);
    if (0.0f > s) s = s + w->lapLength;
    w->spread = s;
}
