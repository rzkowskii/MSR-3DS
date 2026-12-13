/* Port of the opponent roster cluster from the SH-4 disassembly of MSR.BIN (load 0x8c010000). */
#include "ai_roster.h"

#define G      0x8c186044u
#define CARS   (G + 0xbc04u)
#define NCARS  (G + 0x1ca70u)
#define OPPS   (G + 0x143c4u)
#define NOPPS  (G + 0x1ca84u)
#define RACES  (G + 0x163ccu)
#define SETUP  (G + 0x2d60u)
#define DREC   (G + 0x1caa0u)
#define NHUMAN (G + 0xb8u)
#define NTOTAL (G + 0xb4u)

static float fk(uint32_t u){float f;memcpy(&f,&u,4);return f;}

uint32_t ai_8c098a70(AiMem *m, uint32_t a, uint32_t b){
    for (;;) {
        int32_t x = aiRS8(m, a++), y = aiRS8(m, b++);
        if (x != y || y == 0 || m->faults) return (uint32_t)(x - y);
    }
}
uint32_t ai_8c099ba0(AiMem *m, uint32_t s){
    uint32_t n = 0;
    while (aiR8(m, s + n)) n++;
    return n;
}
uint32_t ai_8c02fcb0(AiMem *m, uint32_t dst, uint32_t src){
    uint32_t i = 0; uint8_t c;
    do { c = aiR8(m, src + i); aiW8(m, dst + i, c); i++; } while (c && !m->faults);
    return dst;
}
uint32_t ai_8c095a28(AiMem *m, uint32_t a, uint32_t b){
    const uint32_t ctype = 0x8c10747cu;
    uint32_t n = 0;
    if (!aiR8(m, a) && !aiR8(m, b)) return 0;
    for (;;) {
        int32_t x = aiRS8(m, a), y = aiRS8(m, b);
        if (x != y) {
            uint8_t fx = aiR8(m, ctype + (uint8_t)x);
            if ((fx & 3) && (aiR8(m, ctype + (uint8_t)y) & 3)) {
                int32_t ux = (aiR8(m, ctype + (uint8_t)x) & 2) ? x - 32 : x;
                int32_t uy = (aiR8(m, ctype + (uint8_t)y) & 2) ? y - 32 : y;
                if (ux != uy) n++;
            } else n++;
        }
        a++;
        if (aiR8(m, a)) { b++; continue; }   /* may run past the end of the other string */
        b++;
        if (!aiR8(m, b) || m->faults) break;
    }
    return n;
}

uint32_t ai_8c0133c2(AiMem *m, uint32_t name){
    for (int32_t i = 0; i < aiRS32(m, NOPPS); i++)
        if (ai_8c098a70(m, name, aiR32(m, OPPS + (uint32_t)i * 20u)) == 0) return (uint32_t)i;
    return 0;
}
uint32_t ai_8c01340e(AiMem *m, uint32_t name){return OPPS + ai_8c0133c2(m, name) * 20u;}

uint32_t ai_8c013d70(AiMem *m, uint32_t name){
    for (uint32_t off = 8; off <= 12; off += 4)           /* Ident, then Style */
        for (int32_t i = 0; i < aiRS32(m, NCARS); i++)
            if (ai_8c098a70(m, name, aiR32(m, CARS + (uint32_t)i * 0x1bcu + off)) == 0) return (uint32_t)i;
    return 0;
}

void ai_8c013518(AiMem *m, uint32_t car, uint32_t colour, uint32_t out8){
    uint32_t base = CARS + car * 0x1bcu + 0x120u;
    for (uint32_t o = 0; o < 0x9c; o += 12) {
        uint32_t s = aiR32(m, base + o);
        if (s && ai_8c095a28(m, s, colour) == 0) {
            uint32_t c1 = aiR32(m, base + o + 8), c0 = aiR32(m, base + o + 4);
            aiW32(m, out8, c0); aiW32(m, out8 + 4, c1);
            return;
        }
    }
    aiW32(m, out8, 0xff00ff00u); aiW32(m, out8 + 4, 0x285a1914u);
}

/* record bytes +0x28 Topless, +0x29 Hard, +0x2a Soft; styles 0 / 1 / 2 */
uint32_t ai_8c0352d0(AiMem *m, uint32_t car, uint32_t wet, uint32_t night){
    uint32_t r = CARS + car * 0x1bcu;
    if (wet) {
        if (aiR8(m, r + 0x29)) return 1;
        if (aiR8(m, r + 0x2a)) return 2;
        return 0;
    }
    if (night) {
        if (aiR8(m, r + 0x2a)) return 2;
        if (aiR8(m, r + 0x28)) return 0;
        return aiR8(m, r + 0x29) ? 1 : 0;
    }
    if (aiR8(m, r + 0x28)) return 0;
    if (aiR8(m, r + 0x2a)) return 2;
    return aiR8(m, r + 0x29) ? 1 : 0;
}
uint32_t ai_8c035368(AiMem *m, uint32_t style, uint32_t car){
    uint32_t r = CARS + car * 0x1bcu;
    if (style == 0 && aiR8(m, r + 0x28)) return style;
    if (style == 2 && aiR8(m, r + 0x2a)) return style;
    if (style == 1 && aiR8(m, r + 0x29)) return style;
    if (aiR8(m, r + 0x28)) return 0;
    if (aiR8(m, r + 0x2a)) return 2;
    if (aiR8(m, r + 0x29)) return 1;
    return style;   /* retail reports "no roof style" (0x8c0110b4) here */
}
uint32_t ai_8c035240(AiMem *m, uint32_t garage, uint32_t car){
    uint32_t wet = aiR32(m, G + 0x1def0u), night = aiR32(m, G + 0x1deecu);
    uint32_t style;
    if (garage && car != 0xffffffffu) {
        uint32_t sel = wet ? 2u : night ? 1u : 0u;
        uint32_t g = garage + (car << 6);
        style = aiR32(m, g + 8 + sel * 4);
        car = aiR32(m, g + 4);
    } else {
        /* car == -1 is reported through 0x8c0110b4 in retail */
        style = ai_8c0352d0(m, car, wet, night);
    }
    uint32_t ov = aiR32(m, 0x8c112134u);
    if (ov != 0xffffffffu) style = ov == 0 ? 0u : ov == 1 ? 2u : ov == 2 ? 1u : style;
    return ai_8c035368(m, style, car);
}

void ai_8c015bcc(AiMem *m, uint32_t race){
    uint32_t e = RACES + race * 0x28u;
    uint32_t p = aiR32(m, e + 0x20);
    for (int32_t j = 0; j < (int32_t)aiR8(m, e + 5); j++, p += 4)
        aiW32(m, p, ai_8c01340e(m, aiR32(m, p)));
}

/* The "%d" conversion of sscanf 0x8c02fc40, for the formats this loop uses, as observed in the
 * oracle: an empty input writes nothing; any other input writes a value, 0 when no digit follows
 * the blanks and sign; a magnitude above 32 bits saturates. */
static int scanD(AiMem *m, uint32_t *s, uint32_t *out){
    uint32_t p = *s, v = 0; int neg = 0, nd = 0, over = 0;
    uint8_t c = aiR8(m, p);
    if (!c) return 0;
    while (c == ' ' || (c >= 9 && c <= 13)) c = aiR8(m, ++p);
    if (c == '-' || c == '+') { neg = c == '-'; c = aiR8(m, ++p); }
    while (c >= '0' && c <= '9') {
        uint32_t d = (uint32_t)(c - '0');
        if (v > (0xffffffffu - d) / 10u) over = 1;
        v = v * 10u + d; nd++; c = aiR8(m, ++p);
    }
    *s = p;
    *out = over ? (neg ? 0x80000000u : 0x7fffffffu) : neg ? 0u - v : v;
    return nd != 0;
}

void ai_8c0161f2(AiMem *m, uint32_t *stale){
    uint32_t chapterCar = 0;
    for (int32_t i = 0; i < aiRS32(m, NOPPS); i++) {
        uint32_t r = OPPS + (uint32_t)i * 20u;
        if (ai_8c099ba0(m, aiR32(m, r + 4)) == 0) {   /* "N_M": car of table entry N */
            uint32_t s = aiR32(m, r);
            if (scanD(m, &s, &chapterCar) && aiR8(m, s) == '_') { uint32_t second; s++; scanD(m, &s, &second); }
            uint32_t car = aiR32(m, G + 0x1c128u + ((chapterCar - 1u) << 4) + 8);
            aiW32(m, r + 4, aiR32(m, CARS + car * 0x1bcu + 8));
        }
        uint32_t col = aiR32(m, r + 12), s = col;
        scanD(m, &s, stale);
        if (*stale < 13u && ai_8c099ba0(m, col) <= 2u) {
            uint32_t car = ai_8c013d70(m, aiR32(m, r + 4));
            col = aiR32(m, CARS + car * 0x1bcu + 0x120u + *stale * 12u);
        }
        aiW32(m, r + 12, col);
    }
}

void ai_8c01c5fa(AiMem *m, uint32_t entry){
    aiW32(m, NTOTAL, aiR8(m, entry + 5) + aiR32(m, NHUMAN));
    for (int32_t k = 0; k < (int32_t)aiR8(m, entry + 5); k++) {
        uint32_t s = SETUP + (uint32_t)(k + 1) * 0x40u;
#define OPP aiR32(m, aiR32(m, entry + 0x20) + (uint32_t)k * 4u)
        aiW32(m, s, ai_8c013d70(m, aiR32(m, OPP + 4)));
        aiW32(m, s + 0x04, 0);
        aiW32(m, s + 0x14, 1);
        aiW32(m, s + 0x18, 1);
        aiW32(m, s + 0x1c, 1);
        aiW32(m, s + 0x20, 0);
        aiW32(m, s + 0x08, 0xffffffffu);
        aiW32(m, s + 0x24, ai_8c035240(m, 0, ai_8c013d70(m, aiR32(m, OPP + 4))));
        uint32_t col = aiR32(m, OPP + 12);
        ai_8c013518(m, aiR32(m, s), col, s + 0x0c);
        ai_8c02fcb0(m, s + 0x34, aiR32(m, OPP + 16));
#undef OPP
    }
}

void ai_8c012302(AiMem *m){
    aiW32(m, G + 0x1defcu, 0);
    aiWF(m, G + 0x1df34u, 0.0f);
    for (uint32_t i = 0; i < 6; i++) {
        uint32_t d = DREC + i * 0x28cu;
        for (uint32_t o = 0; o < 0x28c; o += 4) aiW32(m, d + o, 0);   /* memset 0x8c099afc */
        aiW32(m, d + 8, 0xffffffffu);
    }
}

static void copyRecord(AiMem *m, int32_t i, int opponent){
    static const uint8_t same[] = {0x00,0x04,0x0c,0x10,0x14,0x28,0x18,0x1c,0x20};
    uint32_t s = SETUP + (uint32_t)i * 0x40u, d = DREC + (uint32_t)i * 0x28cu;
    for (unsigned k = 0; k < sizeof same; k++) aiW32(m, d + same[k], aiR32(m, s + same[k]));
    aiW32(m, d + 0x30, aiR32(m, s + 0x2c));
    aiW32(m, d + 0x24, aiR32(m, s + 0x24));
    aiW32(m, d + 0x2c, aiR32(m, s + 0x30));
    aiW32(m, d + 0x08, opponent ? 0xffffffffu : aiR32(m, s + 0x08));
    ai_8c02fcb0(m, d + 0x34, s + 0x34);
}
void ai_8c012808(AiMem *m){
    for (int32_t i = 0; i == 0 ? aiRS32(m, NHUMAN) > 0 : i < aiRS32(m, NHUMAN); i++) copyRecord(m, i, 0);
    if (aiRS32(m, NHUMAN) > 1) return;
    for (int32_t i = 1; i < aiRS32(m, NTOTAL); i++) copyRecord(m, i, 1);
}

void ai_8c0af07c(AiMem *m){
    float n = (float)aiRS32(m, NTOTAL);
    aiWF(m, 0x8c114b10u, n * fk(0x3f19999au));
    float one = 1.0f;
    aiWF(m, 0x8c114b0cu, aiRF(m, 0x8c0f7698u) + one);
}

void ai_8c07f1dc(AiMem *m){
    const uint32_t P = 0x8c53bb04u;
    float p3, p4, p5, p6, p9, p10, p11, p12, p13;
    aiWF(m, P + 0x00, fk(0x3c23d70au));
    aiWF(m, P + 0x08, 1.0f);
    if (aiR32(m, NHUMAN) != 1) {
        p3 = 0.8f; p4 = fk(0x3ecccccdu); p5 = 0.0f; p6 = 50.0f; p9 = 1.0f; p10 = fk(0x3f99999au);
        p11 = 0.0f; p12 = 50.0f; p13 = fk(0x3e4ccccdu);
    } else {
        uint32_t type = aiR32(m, G + 0xd8u);
        if (type == 3) {
            aiWF(m, P + 0x08, 1.0f);
            p9 = 1.0f; p10 = fk(0x3fa66666u); p11 = 25.0f; p12 = 150.0f; p13 = 0.0f;
            p3 = 1.0f; p4 = 1.0f; p5 = 50.0f; p6 = 100.0f;
            if (aiR32(m, 0x8c1ac1ccu + 0x184u) && aiR32(m, 0x8c1ac1ccu + 0x108u)) {
                aiWF(m, P + 0x00, fk(0x3dcccccdu));
                p4 = fk(0x3e4ccccdu); p5 = 0.0f;
            }
        } else if (type == 5) {
            aiWF(m, P + 0x00, fk(0x3c23d70au));
            p3 = 1.0f; p4 = 0.8f; p5 = 10.0f; p6 = 160.0f; p9 = 1.0f; p10 = fk(0x3fe66666u);
            p11 = 10.0f; p12 = 100.0f; p13 = 0.0f;
        } else {
            p3 = 1.0f; p4 = 1.0f; p5 = 0.0f; p6 = 50.0f; p9 = 1.0f; p10 = 1.0f;
            p11 = 0.0f; p12 = 50.0f; p13 = fk(0x3e4ccccdu);
        }
    }
    if (aiR32(m, G + 0xdcu) == 8)    /* career race: chapter AIPerformanceScale */
        aiW32(m, P + 0x08, aiR32(m, G + 0x1bf34u + aiR32(m, G + 0x3b0u) * 20u + 16u));
    aiWF(m, P + 0x04, 1.0f);
    aiWF(m, P + 0x24, p9);  aiWF(m, P + 0x28, p10); aiWF(m, P + 0x2c, p11);
    aiWF(m, P + 0x30, p12); aiWF(m, P + 0x34, p13); aiWF(m, P + 0x38, 20.0f);
    aiWF(m, P + 0x0c, p3);  aiWF(m, P + 0x10, p4);  aiWF(m, P + 0x14, p5);
    aiWF(m, P + 0x18, p6);  aiWF(m, P + 0x1c, p13); aiWF(m, P + 0x20, 20.0f);
    for (int32_t i = 0; i < aiRS32(m, NTOTAL); i++) {
        aiWF(m, DREC + (uint32_t)i * 0x28cu + 0x44, 1.0f);
        aiWF(m, DREC + (uint32_t)i * 0x28cu + 0x48, 1.0f);
    }
    ai_8c0af07c(m);
}
