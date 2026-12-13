#ifndef MSR_AIMEM_H
#define MSR_AIMEM_H
/* Retail address space for the ported AI code. Every pointer the AI code stores stays a retail
 * (SH-4) address; this table maps retail ranges onto host buffers. The oracle harness maps the
 * same ranges, so a port is compared with the original byte for byte.
 *
 * Port convention: retail function 0x8cXXXXXX is `ai_8cXXXXXX(AiMem *m, <r4..r7 as uint32_t>,
 * <fr4.. as float>)`, returning r0 (uint32_t) or fr0 (float). Stack objects the original passes
 * by address are C locals, or live in a scratch region if a callee needs a retail address. */
#include <stdint.h>
#include <string.h>

#define AIMEM_MAX 48
#define AIMEM_HINTS 256
typedef struct { uint32_t addr, len; uint8_t *p; } AiRegion;
typedef struct {
    int n, last;
    uint32_t faultAddr; /* first unmapped access, 0 = none */
    uint32_t faults;
    AiRegion r[AIMEM_MAX];
    /* Port only: the region that last held an address of this slot (the AI makes about 20,000 accesses a tick; a
     * linear search for each was most of its cost). Checked against the region's bounds, so never stale. */
    uint8_t hint[AIMEM_HINTS];
} AiMem;

void aiMemInit(AiMem *m);
/* Returns 0, or -1 when the table is full or the range overlaps a mapped one. */
int aiMemMap(AiMem *m, uint32_t addr, uint32_t len, void *host);
/* Host pointer for [addr, addr+len). An unmapped access records the fault and returns a zeroed
 * dummy buffer (len <= 64). */
uint8_t *aiPtr(AiMem *m, uint32_t addr, uint32_t len);

static inline unsigned aiHint(uint32_t addr){return ((addr >> 8) ^ (addr >> 17)) & (AIMEM_HINTS - 1u);}
/* aiPtr with the hit path inline, for the accessors below. */
static inline uint8_t *aiAt(AiMem *m, uint32_t addr, uint32_t len){
    const AiRegion *r = &m->r[m->hint[aiHint(addr)]];
    uint32_t o = addr - r->addr;
    if (o < r->len && len <= r->len - o) return r->p + o;
    return aiPtr(m, addr, len);
}

static inline uint32_t aiR32(AiMem *m, uint32_t a){uint32_t v; memcpy(&v, aiAt(m,a,4), 4); return v;}
static inline uint16_t aiR16(AiMem *m, uint32_t a){uint16_t v; memcpy(&v, aiAt(m,a,2), 2); return v;}
static inline uint8_t  aiR8 (AiMem *m, uint32_t a){return *aiAt(m,a,1);}
static inline int32_t  aiRS32(AiMem *m, uint32_t a){return (int32_t)aiR32(m,a);}
static inline int32_t  aiRS16(AiMem *m, uint32_t a){return (int16_t)aiR16(m,a);}
static inline int32_t  aiRS8 (AiMem *m, uint32_t a){return (int8_t)aiR8(m,a);}
static inline float    aiRF (AiMem *m, uint32_t a){float v; memcpy(&v, aiAt(m,a,4), 4); return v;}
static inline void aiW32(AiMem *m, uint32_t a, uint32_t v){memcpy(aiAt(m,a,4), &v, 4);}
static inline void aiW16(AiMem *m, uint32_t a, uint32_t v){uint16_t x=(uint16_t)v; memcpy(aiAt(m,a,2), &x, 2);}
static inline void aiW8 (AiMem *m, uint32_t a, uint32_t v){*aiAt(m,a,1)=(uint8_t)v;}
static inline void aiWF (AiMem *m, uint32_t a, float v){memcpy(aiAt(m,a,4), &v, 4);}
/* FPSCR.DN = 1: a denormal operand counts as signed zero. Apply where the oracle needs it. */
static inline float aiDn(float x){uint32_t u; memcpy(&u,&x,4); if(!(u&0x7f800000u))u&=0x80000000u; memcpy(&x,&u,4); return x;}
#endif
