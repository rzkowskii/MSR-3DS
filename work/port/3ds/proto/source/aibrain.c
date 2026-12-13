/* Opponent AI brain leaves, ported from the SH-4 disassembly of MSR.BIN (load 0x8c010000).
 * See aibrain.h for the memory model. Build with -ffp-contract=off. */
#include "aibrain.h"
#include <string.h>

static float RF(const uint8_t *p, uint32_t o){float f;memcpy(&f,p+o,4);return f;}
static void WF(uint8_t *p, uint32_t o, float f){memcpy(p+o,&f,4);}
static int32_t RI(const uint8_t *p, uint32_t o){int32_t v;memcpy(&v,p+o,4);return v;}
static void WI(uint8_t *p, uint32_t o, int32_t v){memcpy(p+o,&v,4);}
static uint32_t RU(const uint8_t *p, uint32_t o){uint32_t v;memcpy(&v,p+o,4);return v;}
static void WU(uint8_t *p, uint32_t o, uint32_t v){memcpy(p+o,&v,4);}
static float K(uint32_t u){float f;memcpy(&f,&u,4);return f;}

static uint8_t *G(AiBrainWorld *w, uint32_t a){return w->g + (a - AIG_BASE);}
static uint8_t *A(AiBrainWorld *w, int32_t i){return w->blocks + (uint32_t)i * AIB_BLOCK;}
/* list word -> block pointer (retail stores the block address) */
static uint8_t *LB(AiBrainWorld *w, uint32_t list, int32_t k){
    uint32_t addr = RU(G(w, list), 4u * (uint32_t)k);
    return w->blocks + (addr - w->blocksAddr);
}
static void swapList(AiBrainWorld *w, uint32_t list, int32_t k){   /* 0x8c0a333a / 0x8c0a3354 */
    uint8_t *l = G(w, list);
    uint32_t a = RU(l, 4u * (uint32_t)k), b = RU(l, 4u * (uint32_t)(k + 1));
    WU(l, 4u * (uint32_t)k, b); WU(l, 4u * (uint32_t)(k + 1), a);
}

/* 0x8c0a336e */
void aiBrainSortPositions(AiBrainWorld *w){
    int32_t cnt = 0;
    if (w->carCount - 1 > 0) {
        do {
            for (int32_t k = 1; k < w->carCount; k++) {
                uint8_t *a = LB(w, AIG_LIST_RANK, k), *b = LB(w, AIG_LIST_RANK, k + 1);
                int32_t car = (int8_t)a[0x121];
                if (RI(w->rec + (int32_t)(car * AIB_REC), 0x224) != 0) { cnt++; continue; }
                int8_t la = (int8_t)a[0x128], lb = (int8_t)b[0x128];
                if (la < lb) { swapList(w, AIG_LIST_RANK, k); cnt = 0; }
                else if (la == lb) {
                    if (RF(b, 0x38) > RF(a, 0x38)) { swapList(w, AIG_LIST_RANK, k); cnt = 0; }
                    else cnt++;
                } else cnt++;
            }
        } while (cnt < w->carCount - 1);
    }
    cnt = 0;
    if (w->carCount - 1 > 0) {
        do {
            for (int32_t k = 1; k < w->carCount; k++) {
                uint8_t *a = LB(w, AIG_LIST_PROG, k), *b = LB(w, AIG_LIST_PROG, k + 1);
                if (RF(b, 0x38) > RF(a, 0x38)) { swapList(w, AIG_LIST_PROG, k); cnt = 0; }
                else cnt++;
            }
        } while (cnt < w->carCount - 1);
    }
    for (int32_t k = 1; k <= w->carCount; k++) {
        LB(w, AIG_LIST_RANK, k)[0x129] = (uint8_t)k;
        LB(w, AIG_LIST_PROG, k)[0x12a] = (uint8_t)k;
    }
}

/* 0x8c0a34bc(A, fr4 = new progress) */
void aiBrainLapCount(AiBrainWorld *w, int32_t i, float np){
    uint8_t *a = A(w, i);
    if (w->startWord == 0) return;          /* 0x8c073ea0 */
    if (w->word53b388 != 0) return;
    float two = 1.0f; two = two + two;
    float cur = RF(a, 0x38);
    float L = RF(G(w, AIG_LAPLEN), 0);
    float ten = K(0x41200000u), mten = K(0xc1200000u);
    if (np > cur) {
        float d = np - cur, half = L / two;
        if (!(d > half)) return;
        if (a[0x120] != 0 || np == 0.0f) { a[0x128] = (uint8_t)(a[0x128] + 1); return; }
        if (!(ten > RF(a, 0x38))) return;
        L = L + mten;
        if (np > L) a[0x128] = (uint8_t)(a[0x128] + 1);
    } else {
        float half = L / two, d = cur - np;
        if (!(d > half)) return;
        if (a[0x120] != 0 || np == 0.0f) { a[0x128] = (uint8_t)(a[0x128] - 1); return; }
        L = L + mten;
        if (!(RF(a, 0x38) > L)) return;
        if (ten > np) a[0x128] = (uint8_t)(a[0x128] - 1);
    }
}

/* 0x8c0a4f00. The trailing 0x8c098888 call (segment index = (A+4 - base) / 0x44) has an
 * unused result and no side effect, so it is not modelled. */
void aiBrainPedalFixups(AiBrainWorld *w){
    float off = K(0xc61c4000u), zero = 0.0f, one = 1.0f;   /* -10000.0 @0x8c0a4fc8 */
    for (int32_t i = 0; i < w->carCount; i++) {
        uint8_t *a = A(w, i);
        if (a[0x12e] != 0) WF(a, 0x14, one);
        if (RF(a, 0x90) == off) { WF(a, 0x90, zero); WF(a, 0x14, one); }
    }
}

/* 0x8c0a5010 */
void aiBrainContactDebounce(AiBrainWorld *w){
    uint8_t *cur = G(w, AIG_CONTACT), *prev = G(w, AIG_CONTACT0);
    for (uint32_t o = 0; o < 0x18; o += 4) {
        if (RI(prev, o) == RI(cur, o)) WI(cur, o, 0);
        WI(prev, o, RI(cur, o));
    }
}

/* 0x8c0a50ae(i) */
void aiBrainContactClear(AiBrainWorld *w, int32_t i){
    WI(G(w, AIG_CONTACT), 4u * (uint32_t)i, 0);
    WI(G(w, AIG_CONTACT0), 4u * (uint32_t)i, 0);
}

/* 0x8c0a4fec(A) */
void aiBrainRecoveryReset(AiBrainWorld *w, int32_t i){
    uint8_t *a = A(w, i);
    a[0x133] = 0; a[0x12c] = 2; a[0x12d] = 0;
    WF(a, 0xa4, 0.0f); WF(a, 0x110, 0.0f);
    WU(a, 0xb4, RU(G(w, AIG_K_A28), 0));
}

/* 0x8c0a3c4c */
void aiBrainTunablesInit(AiBrainWorld *w){
    *G(w, 0x8c548a98u) = 0;
    WI(G(w, 0x8c548a48u), 0, 0);
    WU(G(w, 0x8c548a94u), 0, 0x3f333333u);   /* 0.7 */
    WF(G(w, 0x8c548a30u), 0, 1.0f);
    WF(G(w, 0x8c548a34u), 0, 0.0f);
    WU(G(w, 0x8c548a38u), 0, 0x40a00000u);   /* 5.0 */
    *G(w, 0x8c548a40u) = 30;
    WF(G(w, 0x8c548a7cu), 0, 0.0f);
    WF(G(w, 0x8c548a88u), 0, 1.0f);
    WU(G(w, 0x8c548a84u), 0, 0x42480000u);   /* 50.0 */
    WU(G(w, 0x8c548a80u), 0, 0x43020000u);   /* 130.0 */
    WU(G(w, 0x8c548a8cu), 0, 0x41500000u);   /* 13.0 */
    WU(G(w, 0x8c548a90u), 0, 0x41a00000u);   /* 20.0 */
    WU(G(w, 0x8c548a3cu), 0, 0x3a83126fu);   /* 0.001 */
    WI(G(w, 0x8c548a9cu), 0, RI(G(w, 0x8c548a9cu), 0) + 1);
}

/* 0x8c0aeae4 */
int32_t aiBrainDebugOverlay(AiBrainWorld *w){
    return w->debugOverlay == -1 ? 0 : -1;
}
