/* Port of 0x8c0a3d30..0x8c0a3f07 and 0x8c0a3a2c..0x8c0a3c4b (SH-4 disassembly of MSR.BIN).
 * Build with -ffp-contract=off (FMAC = rounded multiply then rounded add). */
#include "aibrain_init.h"
#include "aidriver_math.h"
#include "aidriver_track.h"
#include <string.h>

static float RF(const uint8_t *p, uint32_t o){float f;memcpy(&f,p+o,4);return f;}
static void WF(uint8_t *p, uint32_t o, float f){memcpy(p+o,&f,4);}
static int32_t RI(const uint8_t *p, uint32_t o){int32_t v;memcpy(&v,p+o,4);return v;}
static void WI(uint8_t *p, uint32_t o, int32_t v){memcpy(p+o,&v,4);}
static uint32_t RU(const uint8_t *p, uint32_t o){uint32_t v;memcpy(&v,p+o,4);return v;}
static void WU(uint8_t *p, uint32_t o, uint32_t v){memcpy(p+o,&v,4);}
static uint16_t RH(const uint8_t *p, uint32_t o){uint16_t v;memcpy(&v,p+o,2);return v;}
static float K(uint32_t u){float f;memcpy(&f,&u,4);return f;}
static float fmac(float fr0,float m,float n){float p=fr0*m;return n+p;}

static uint8_t *Gp(AiBrainWorld *b, uint32_t a){return b->g + (a - AIG_BASE);}
static const uint8_t *SEG(AiInitWorld *w, uint32_t addr){return aiPathAt(w->path, addr);}

/* 0x8c0a3a2c */
void aiBrainPlaceOnLine(AiInitWorld *w, int32_t i){
    AiBrainWorld *b = w->b;
    uint8_t *A = b->blocks + (uint32_t)i * AIB_BLOCK;
    int32_t idx = (int8_t)A[0x121];
    WI(Gp(b, AIG_CONTACT), 4u * (uint32_t)idx, 0);
    WI(Gp(b, AIG_CONTACT0), 4u * (uint32_t)idx, 0);
    int32_t laneSel = RI(w->cars[i], 0x41c);          /* car k = (A - 0x8c5481fc) / 0x144 */
    uint32_t base = RU(Gp(b, AIG_SEGBASE), 0);
    WU(A, 4, base);
    float x = RF(A, 0x20), z = RF(A, 0x28);
    const uint8_t *s0 = SEG(w, base);
    float dz = RF(s0, 8) - z, dx = RF(s0, 0) - x;
    float best = fmac(dx, dx, dz * dz);
    for (int32_t k = 0; !(k > RI(Gp(b, AIG_SEGCOUNT), 0) - 1); k++) {
        uint32_t sa = RU(Gp(b, AIG_SEGBASE), 0) + (uint32_t)k * 68u;
        const uint8_t *s = SEG(w, sa);
        float ex = RF(s, 0) - RF(A, 0x20), ez = RF(s, 8) - RF(A, 0x28);
        float d2 = fmac(ex, ex, ez * ez);
        float dh = RF(s, 0x1c) - RF(A, 0x78);
        if (dh > K(0x45000000u)) dh = dh - K(0x45800000u);
        else if (K(0xc5000000u) > dh) dh = dh + K(0x45800000u);
        float adh = (0.0f > dh) ? -dh : dh;
        if (best > d2 && K(0x44800000u) > adh) { best = d2; WU(A, 4, sa); }
    }
    float cur = aiPathCrossing(SEG(w, RU(A, 4)), RF(A, 0x20), RF(A, 0x28));
    base = RU(Gp(b, AIG_SEGBASE), 0);
    if (cur > 0.0f) {
        uint32_t sa = RU(A, 4);
        uint32_t last = base + (uint32_t)(RI(Gp(b, AIG_SEGCOUNT), 0) - 1) * 68u;
        uint32_t nx;
        if (RU(SEG(w, sa), 0x20) != 0 && !(sa >= base && !(sa > last))) nx = RU(SEG(w, RU(SEG(w, sa), 0x20)), 0);
        else nx = (sa == last) ? base : sa + 68u;
        WU(A, 4, nx);
        cur = aiPathCrossing(SEG(w, nx), RF(A, 0x20), RF(A, 0x28));
    }
    uint32_t prev;
    if (RU(A, 4) == RU(Gp(b, AIG_SEGBASE), 0)) prev = RU(Gp(b, AIG_SEGBASE), 0) + (uint32_t)(RI(Gp(b, AIG_SEGCOUNT), 0) - 1) * 68u;
    else prev = RU(A, 4) - 68u;
    WU(A, 0x108, RU(A, 4) + 44u + 4u * (uint32_t)(int8_t)A[0x121]);
    WU(A, 0x108, RU(A, 0x108) + 4u * (uint32_t)laneSel);
    float pc = aiPathCrossing(SEG(w, prev), RF(A, 0x20), RF(A, 0x28));
    WU(A, 8, prev);
    if (w->hooks.lineSetup) w->hooks.lineSetup(w->hooks.ctx, A);
    if (w->hooks.target) w->hooks.target(w->hooks.ctx, A, 0, pc, cur);
    aiBrainLapCount(b, i, 0.0f);
    if (w->hooks.after) w->hooks.after(w->hooks.ctx, A);
    WF(A, 0xd8, RF(A, 0x3c));
    WU(A, 0xdc, RU(Gp(b, 0x8c548a38u), 0));
}

/* 0x8c0a3d30 */
void aiBrainInitCar(AiInitWorld *w, int32_t i){
    AiBrainWorld *b = w->b;
    uint8_t *car = w->cars[i];
    if (RH(Gp(b, AIG_GATE), 0) == 0) return;
    uint8_t *A = b->blocks + (uint32_t)i * AIB_BLOCK;
    uint32_t keep = RU(A, 4);
    memset(A, 0, AIB_BLOCK);                           /* 0x8c099afc */
    WU(A, 4, keep); WU(A, 8, keep);
    A[0x121] = (uint8_t)i;
    WI(A, 0x140, 0);
    A[0x120] = RI(car, 0x418) == 0 ? 1 : 0;
    WU(A, 0x10c, RU(car, 0x2bc));
    float h = aiMsrRadTo4096(aiMsrAtan2(-RF(car, 0x28), RF(car, 0x20)));
    float half = K(0x45000000u), full = K(0x45800000u);
    h = h + half;
    if (h > half) h = h - full;
    else if (K(0xc5000000u) > h) h = h + full;
    float t = K(0x45a00000u) - h;                     /* 5120 - h */
    WF(A, 0x78, t);
    WF(A, 0x78, aiMsrFmod(t, full));
    WF(A, 0xac, 0.0f);
    WU(Gp(b, AIG_K_A28), 0, 0x3dcccccdu);             /* 0.1 */
    WU(Gp(b, AIG_K_A24), 0, 0x3c23d70au);             /* 0.01 */
    WU(A, 0xb4, RU(Gp(b, AIG_K_A28), 0));
    A[0x12d] = 1;
    float one = 1.0f, five = K(0x40a00000u);
    WF(A, 0xf0, five);
    WU(A, 0xf8, 0x41a00000u);                         /* 20 */
    WU(A, 0xfc, 0x41000000u);                         /* 8 */
    WF(A, 0x100, one);
    WU(A, 0x20, RU(car, 0x30)); WU(A, 0x24, RU(car, 0x34)); WU(A, 0x28, RU(car, 0x38));
    aiBrainPlaceOnLine(w, i);
    WU(A, 0x48, RU(SEG(w, RU(A, 4)), 0x14));
    WU(A, 0x4c, RU(SEG(w, RU(A, 4)), 0x18));
    WF(A, 0x104, one);
    WF(A, 0xdc, five);
    WF(A, 0x18, one);
    WU(A, 0x7c, RU(A, 0x10));
    WU(A, 0x84, RU(A, 0x10));
    WU(A, 0x88, 0x40400000u);                         /* 3 */
    int16_t si; memcpy(&si, SEG(w, RU(A, 4)) + 0x28, 2);
    WI(A, 0x118, si);
    WU(A, 0xf4, 0x40800000u);                         /* 4 */
    WU(A, 0x138, 0x420c0000u);                        /* 35 */
    WU(A, 0x13c, 0x461c4000u);                        /* 10000 */
    uint32_t aAddr = b->blocksAddr + (uint32_t)i * AIB_BLOCK;
    WU(Gp(b, AIG_LIST_PROG + 4u), 4u * (uint32_t)i, aAddr);
    WU(Gp(b, AIG_LIST_RANK + 4u), 4u * (uint32_t)i, aAddr);
}
