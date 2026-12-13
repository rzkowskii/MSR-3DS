/* Runtime world of the original AI, see ai_brain.h. */
#include "ai_brain.h"
#include "ai_branch.h"
#include "ai_rejoin.h"
#include "ai_roster.h"
#include "ai_setup.h"
#include "ai_speed.h"
#include "ai_start.h"
#include "ai_steer.h"

const AiBrainRange aiBrainRanges[AIB_RT_REGIONS] = {
    {0x8c0f7340u, 0x360},   /* .data: steer slew, recovery speed, boost constants */
    {0x8c10747cu, 0x104},   /* .data: ctype table, FLT_MAX 0x8c10757c */
    {0x8c1076bcu, 0x18},    /* .data: rain grip factors */
    {0x8c112134u, 0x158},   /* .data; 0x8c112288 = grip the speed profile was last made with */
    {0x8c114680u, 0x4a0},   /* .data: cap, AI tunables 0x8c114880..0x8c114b20 */
    {0x8c186044u, 0x400},   /* race state G head: counts, types, chapter G+0x3b0 */
    {0x8c188da4u, 0x19c},   /* setup entries, G+0x2ee0 */
    {0x8c191c48u, 0x87c0},  /* car definitions, 0x1bc each */
    {0x8c1a1f78u, 0x1f4},   /* chapter records, 25 x 20 (+16 AI performance scale) */
    {0x8c1a2a00u, 0x1600},  /* driver records, order list, spread, G+0x1defc */
    {0x8c1ac200u, 0x200},   /* race flags */
    {0x8c51f780u, 0x1e50},  /* car records 0x8c51f79c, focus pointer 0x8c5215cc */
    {0x8c522f60u, 0x8},     /* tick gate 0x8c522f64 */
    {0x8c53b370u, 0x180},   /* chunk root, start flags, route handle */
    {0x8c53bb00u, 0x40},    /* race time, rubber band parameters */
    {0x8c545700u, 0x60},    /* clock, maths errno */
    {0x8c547e00u, 0xd00},   /* junction table, AI blocks 0x8c5481fc, AI globals */
    {0x8c54d398u, 0x18},    /* per-car float set by 0x8c0ae9a2 */
    {0x8c54d4a0u, 0x20},    /* near-human flags */
    {AIB_IDENT_AT, AIB_RT_CARS * AIB_IDENT_LEN},  /* port only: the Ident strings (heap in retail) */
};

#define ALIGN16(x) (((x) + 15u) & ~15u)

size_t aiBrainStorageSize(void){
    size_t n = 0;
    for (int i = 0; i < AIB_RT_REGIONS; i++) n += ALIGN16(aiBrainRanges[i].len);
    return n;
}

void *aiBrainAt(AiBrain *b, uint32_t addr, uint32_t len){
    for (int i = 0; i < b->mem.n; i++) {
        const AiRegion *r = &b->mem.r[i];
        uint32_t o = addr - r->addr;
        if (o < r->len && len <= r->len - o) return r->p + o;
    }
    return 0;
}

static uint32_t le32(const uint8_t *p){return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}

int aiBrainOpen(AiBrain *b, void *store, const void *pack, size_t packSize){
    memset(b, 0, sizeof *b);
    aiMemInit(&b->mem);
    b->store = (uint8_t *)store; b->routeSlot = b->wallSlot = -1; b->fr15 = 1.0f;
    memset(store, 0, aiBrainStorageSize());
    size_t off = 0;
    for (int i = 0; i < AIB_RT_REGIONS; i++) {
        if (aiMemMap(&b->mem, aiBrainRanges[i].addr, aiBrainRanges[i].len, b->store + off)) return -2;
        off += ALIGN16(aiBrainRanges[i].len);
    }
    const uint8_t *p = (const uint8_t *)pack;
    if (packSize < 12 || memcmp(p, "MSRAIDT1", 8)) return -1;
    uint32_t n = le32(p + 8);
    size_t at = 12;
    for (uint32_t i = 0; i < n; i++) {
        if (packSize - at < 8) return -1;
        uint32_t addr = le32(p + at), len = le32(p + at + 4);
        at += 8;
        if (len > packSize - at) return -1;
        void *dst = aiBrainAt(b, addr, len);
        if (!dst) return -1;
        memcpy(dst, p + at, len);
        at += len;
    }
    return 0;
}

uint8_t *aiBrainCar(AiBrain *b, int i){return (uint8_t *)aiBrainAt(b, 0x8c51f79cu + (uint32_t)i * 0x508u, 0x508);}
uint8_t *aiBrainBlock(AiBrain *b, int i){return (uint8_t *)aiBrainAt(b, 0x8c5481fcu + (uint32_t)i * 0x144u, 0x144);}
uint8_t *aiBrainDriver(AiBrain *b, int i){return (uint8_t *)aiBrainAt(b, 0x8c1a2ae4u + (uint32_t)i * 0x28cu, 0x28c);}
uint8_t *aiBrainCarSpec(AiBrain *b, int car){return (uint8_t *)aiBrainAt(b, 0x8c191c48u + (uint32_t)car * 0x1bcu, 0x1bc);}

/* Maps (or remaps) one caller-owned buffer into slot *slot. */
static int mapExternal(AiBrain *b, int *slot, uint32_t addr, uint32_t len, void *host){
    AiMem *m = &b->mem;
    if (!len || !host) return -1;
    for (int i = 0; i < m->n; i++)
        if (i != *slot && addr < m->r[i].addr + m->r[i].len && m->r[i].addr < addr + len) return -1;
    if (*slot < 0) {
        if (aiMemMap(m, addr, len, host)) return -1;
        *slot = m->n - 1;
    } else {
        m->r[*slot].addr = addr; m->r[*slot].len = len; m->r[*slot].p = (uint8_t *)host;
    }
    return 0;
}

int aiBrainSetRoute(AiBrain *b, uint8_t *slot, uint32_t containerSize, uint32_t slotSize, uint32_t addr){
    AiMem *m = &b->mem;
    b->speedRecords = 0; b->speedWarn = 0;
    if (containerSize < 12 || slotSize < containerSize || aiRS32(m, 0x8c1860f8u) < 1) return AI_ROUTE_BAD;
    if (mapExternal(b, &b->routeSlot, addr, slotSize, slot)) return AI_ROUTE_BAD;
    aiW32(m, 0x8c53b4e4u, addr);
    int rc = ai_8c0a6544(m);
    if (rc != AI_ROUTE_OK) return rc;
    /* 0x8c076960: the loader, then the speed records after the container */
    if (slotSize - containerSize >= 4) b->speedRecords = ai_8c076864(m, addr + containerSize - 4, &b->speedWarn);
    if (m->faults) return AI_ROUTE_FAULT;
    return b->speedRecords > 0 ? AI_ROUTE_OK : AIB_ROUTE_NO_SPEEDS;
}

int aiBrainSetWalls(AiBrain *b, uint8_t *blob, uint32_t size, uint32_t addr){
    if (!blob) { aiW32(&b->mem, 0x8c114894u, 1); return 0; }
    if (mapExternal(b, &b->wallSlot, addr, size, blob)) return -1;
    aiW32(&b->mem, 0x8c114894u, 0);
    aiW32(&b->mem, 0x8c114898u, addr);
    return 0;
}

int aiBrainRaceSetup(AiBrain *b, const AiBrainRace *race){
    AiMem *m = &b->mem;
    if (race->carCount < 1 || race->carCount > AIB_RT_CARS || race->playerCar < 0 || race->playerCar >= race->carCount) return -1;
    for (int i = 0; i < race->carCount; i++) {
        if (race->car[i].carDef < 0 || !aiBrainCarSpec(b, race->car[i].carDef)) return -1;
        const char *id = race->car[i].ident;
        if (!id || !id[0] || !memchr(id, 0, AIB_IDENT_LEN / 2)) return -1;
    }
    if (race->areaRow < 0 || race->areaRow > 8 || race->rain < 0) return -1;
    aiW32(m, 0x8c1860f8u, (uint32_t)race->carCount);      /* G+0xb4 */
    aiW32(m, 0x8c1860fcu, (uint32_t)race->humanCount);    /* G+0xb8 */
    aiW32(m, 0x8c18611cu, (uint32_t)race->raceType);      /* G+0xd8 */
    aiW32(m, 0x8c186120u, (uint32_t)race->career);        /* G+0xdc */
    aiW32(m, 0x8c186124u, (uint32_t)race->subType);       /* G+0xe0 */
    aiW32(m, 0x8c1a3f28u, (uint32_t)race->areaRow);       /* G+0x1dee4 */
    aiW32(m, 0x8c1a3f34u, (uint32_t)race->rain);          /* G+0x1def0 */
    aiW32(m, 0x8c1a3f40u, race->fixedGrip != 0);          /* G+0x1defc */
    aiWF(m, 0x8c545718u, race->clock);
    if (race->chapter >= 0 && race->chapter < 25) {
        aiW32(m, 0x8c1863f4u, (uint32_t)race->chapter);   /* G+0x3b0 */
        aiWF(m, 0x8c1a1f78u + (uint32_t)race->chapter * 20u + 16u, race->chapterScale);
    }
    for (int i = 0; i < race->carCount; i++) {
        uint32_t D = 0x8c1a2ae4u + (uint32_t)i * 0x28cu, car = 0x8c51f79cu + (uint32_t)i * 0x508u;
        memset(aiBrainDriver(b, i), 0, 0x28c);
        aiW32(m, D + 0x00, (uint32_t)race->car[i].carDef);
        aiW32(m, D + 0x04, race->car[i].control != 0);
        aiW32(m, D + 0x08, 0xffffffffu);
        aiW32(m, D + 0x14, 1);
        aiWF(m, D + 0x2c, race->car[i].startDelay);
        aiWF(m, 0x8c191c48u + (uint32_t)race->car[i].carDef * 0x1bcu + 0x20u, race->car[i].rating);
        aiW32(m, car + 0x414, (uint32_t)i);
        aiW32(m, car + 0x418, (uint32_t)race->car[i].control);
        uint32_t id = AIB_IDENT_AT + (uint32_t)i * AIB_IDENT_LEN;
        uint8_t *s = aiPtr(m, id, AIB_IDENT_LEN);
        memset(s, 0, AIB_IDENT_LEN);
        memcpy(s, race->car[i].ident, strlen(race->car[i].ident));
        aiW32(m, 0x8c191c48u + (uint32_t)race->car[i].carDef * 0x1bcu + 8u, id);
    }
    aiW32(m, 0x8c5215ccu, 0x8c51f79cu + (uint32_t)race->playerCar * 0x508u);
    return 0;
}

int aiBrainRaceStart(AiBrain *b){
    AiMem *m = &b->mem;
    if (b->routeSlot < 0 || !aiR16(m, 0x8c548a44u)) return -1;
    /* CARS init 0x8c03b3e2, AI part. Not run (no AI state): 0x8c0a6cd0, 0x8c0ad2a8, 0x8c078750. */
    aiW32(m, 0x8c522f64u, 0);
    ai_8c07e890(m);
    ai_8c07f1dc(m);
    int32_t n = aiRS32(m, 0x8c1860f8u);
    for (int32_t i = 0; i < n; i++) {
        aiW32(m, 0x8c522f64u, aiR32(m, 0x8c522f64u) + 1);
        ai_8c0a3d30(m, (uint32_t)i);
    }
    ai_8c09de00(m);
    if (aiR16(m, 0x8c548a44u) && aiR32(m, 0x8c522f64u)) {
        ai_8c0a4346(m);
        ai_8c0a336e(m);
    }
    return m->faults ? -1 : 0;
}

/* 0x8c03bad4 gates */
static int tickGated(AiMem *m){return aiR32(m, 0x8c53b388u) || aiR32(m, 0x8c53b380u);}

uint32_t aiBrainTickBegin(AiBrain *b, const AiBrainClock *clk){
    AiMem *m = &b->mem;
    aiW32(m, 0x8c53b384u, (uint32_t)clk->started);
    aiW32(m, 0x8c53bb00u, (uint32_t)clk->raceTimeMs);
    aiWF(m, 0x8c545718u, clk->clock);
    if (tickGated(m)) return m->faultAddr;
    if (aiR32(m, 0x8c522f64u)) ai_8c0a4f6c(m, b->fr15);
    /* the profile is made again when 0x8c1ac244 (FRONTEND.INI [GAME VARS] GenerateSpeeds, 0 on the disc;
     * qa/evidence/E4-residuals.md) is set or the grip word changed */
    if (aiR32(m, 0x8c1ac244u) != 0 || !(aiRF(m, 0x8c114a60u) == aiRF(m, 0x8c112288u))) {
        ai_8c0ae62c(m);
        aiW32(m, 0x8c112288u, aiR32(m, 0x8c114a60u));
    }
    return m->faultAddr;
}

uint32_t aiBrainCarOutput(AiBrain *b, int i){
    AiMem *m = &b->mem;
    if (tickGated(m) || i < 0 || i >= AIB_RT_CARS || i >= aiRS32(m, 0x8c1860f8u)) return m->faultAddr;
    uint32_t car = 0x8c51f79cu + (uint32_t)i * 0x508u;
    aiW16(m, car + 0x344, 0);        /* contact flags: physics sets them again */
    if (aiR32(m, car + 0x418) != 0) return m->faultAddr;
    if (aiR32(m, 0x8c1a3f3cu /* G+0x1def8 */) == 0 || aiR32(m, 0x8c1a2ae4u + (uint32_t)i * 0x28cu + 0x220) != 0)
        ai_8c0a5538(m, car, (uint32_t)i);
    return m->faultAddr;
}

uint32_t aiBrainTickOrder(AiBrain *b){
    AiMem *m = &b->mem;
    if (tickGated(m)) return m->faultAddr;
    ai_8c07e900(m);
    ai_8c07ebec(m);
    return m->faultAddr;
}

uint32_t aiBrainPreTick(AiBrain *b, const AiBrainClock *clk){
    aiBrainTickBegin(b, clk);
    for (int i = 0; i < AIB_RT_CARS; i++) aiBrainCarOutput(b, i);
    return aiBrainTickOrder(b);
}

uint32_t aiBrainPostTick(AiBrain *b){
    AiMem *m = &b->mem;
    if (tickGated(m) || !aiR16(m, 0x8c548a44u)) return m->faultAddr;
    int32_t n = aiRS32(m, 0x8c1860f8u);
    for (int32_t i = 0; i < n && i < AIB_RT_CARS; i++)
        if (aiR16(m, 0x8c51f79cu + (uint32_t)i * 0x508u + 0x344) != 0) ai_8c0a50d0(m, (uint32_t)i);
    return m->faultAddr;
}

uint32_t aiBrainHandToAi(AiBrain *b, int i){
    ai_8c0a5752(&b->mem, (uint32_t)i);
    return b->mem.faultAddr;
}
