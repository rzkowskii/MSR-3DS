#include "aimem.h"

static uint8_t dummy[64];

void aiMemInit(AiMem *m){memset(m, 0, sizeof *m);}

int aiMemMap(AiMem *m, uint32_t addr, uint32_t len, void *host){
    if (m->n >= AIMEM_MAX || !len || !host) return -1;
    for (int i = 0; i < m->n; i++)
        if (addr < m->r[i].addr + m->r[i].len && m->r[i].addr < addr + len) return -1;
    m->r[m->n].addr = addr; m->r[m->n].len = len; m->r[m->n].p = (uint8_t *)host; m->n++;
    return 0;
}

uint8_t *aiPtr(AiMem *m, uint32_t addr, uint32_t len){
    unsigned h = aiHint(addr);
    const AiRegion *r = &m->r[m->hint[h]];
    uint32_t o = addr - r->addr;
    if (o < r->len && len <= r->len - o) return r->p + o;
    for (int i = 0; i < m->n; i++) {
        r = &m->r[i]; o = addr - r->addr;
        if (o < r->len && len <= r->len - o) { m->hint[h] = (uint8_t)i; return r->p + o; }
    }
    if (!m->faults++) m->faultAddr = addr;
    memset(dummy, 0, sizeof dummy);
    return dummy;
}
