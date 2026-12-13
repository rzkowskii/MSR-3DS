#ifndef MSR_AI_BRAIN_H
#define MSR_AI_BRAIN_H
/* Runtime world of the original opponent AI: one set of native buffers mapped through AiMem at
 * the retail address ranges. All retail state (AI blocks, driver records, globals, car records)
 * lives in these buffers; nothing is mirrored. .data tunables come from a pack file made from
 * the owner's MSR.BIN by tools/make_ai_data.py (no retail table is compiled in). See
 * notes/glue.md. Not re-entrant per AiBrain; the proto maths errno word is global. */
#include <stddef.h>
#include <stdint.h>
#include "aimem.h"

#define AIB_RT_CARS 6
#define AIB_RT_REGIONS 20
#define AIB_IDENT_AT   0x8c7f0000u  /* port-only region for the cars' Ident strings */
#define AIB_IDENT_LEN  64
#define AIB_ROUTE_NO_SPEEDS (-4)    /* aiBrainSetRoute: no speed records, targets are NOT computed */

typedef struct { uint32_t addr, len; } AiBrainRange;
/* The fixed ranges, in ascending order; storage is the concatenation, each 16-byte aligned. */
extern const AiBrainRange aiBrainRanges[AIB_RT_REGIONS];

typedef struct {
    AiMem mem;
    uint8_t *store;
    int routeSlot, wallSlot;   /* indices in mem.r, -1 = not mapped */
    float fr15;                /* live fr15 of the retail main loop (1.0) */
    int32_t speedRecords;      /* records processed by 0x8c076864 */
    uint32_t speedWarn;        /* AI_SPEED_* bits (ai_speed.h); log them */
} AiBrain;

/* Bytes of storage aiBrainOpen needs. */
size_t aiBrainStorageSize(void);
/* store: aiBrainStorageSize() bytes, 4-byte aligned. pack: ai_data.bin. Zeroes all state and
 * loads the .data ranges. Returns 0, -1 bad pack, -2 mapping failed. */
int aiBrainOpen(AiBrain *b, void *store, const void *pack, size_t packSize);
/* Host pointer for a retail address range, or NULL (records no fault). */
void *aiBrainAt(AiBrain *b, uint32_t addr, uint32_t len);
uint8_t *aiBrainCar(AiBrain *b, int i);       /* car record, 0x508 bytes */
uint8_t *aiBrainBlock(AiBrain *b, int i);     /* AI block, 0x144 bytes */
uint8_t *aiBrainDriver(AiBrain *b, int i);    /* driver record, 0x28c bytes */
uint8_t *aiBrainCarSpec(AiBrain *b, int car); /* car definition, 0x1bc bytes; +0x20 rating */

/* One route slot of an area .DYR/.NTR without its leading size word: the kind-0x22 container
 * (containerSize = that size word) followed by the speed records up to the next slot
 * (slotSize - containerSize bytes). 4-byte aligned, writable, linked in place.
 * addr: the 32-bit address its records use ((uint32_t)(uintptr_t)slot on the 3DS).
 * Call aiBrainRaceSetup first (the load reads the car count, D+0, the Ident of every car, area
 * and rain). Runs the retail loader 0x8c0a6544 (which also runs 0x8c0a3c4c) and then
 * 0x8c076864, which fills the per-segment target speeds. Returns an AI_ROUTE_* code, or
 * AIB_ROUTE_NO_SPEEDS when the slot has no records (never the case on disc for a slot with a
 * main line): then every target speed is 0 and the AI would not brake. A restart in place does
 * not call this again.
 * It also rewrites the AI load factors of the vehicle step (0x8c0ae9a2): float 0x8c114af0
 * (aiGripBase) and 0x8c114af4 (aiGripPedal). Physics must read both through aiBrainAt after this
 * call; the defaults in proto/source/vehicle_mainstep.h are the unloaded image values. */
int aiBrainSetRoute(AiBrain *b, uint8_t *slot, uint32_t containerSize, uint32_t slotSize, uint32_t addr);
/* Wall grid in the retail layout (see notes/geom.md); NULL disables the wall ray. */
int aiBrainSetWalls(AiBrain *b, uint8_t *blob, uint32_t size, uint32_t addr);

typedef struct {
    int carCount;              /* 1..6 (G+0xb4) */
    int humanCount;            /* G+0xb8 */
    int raceType;              /* G+0xd8 (3 one on one, 5 street race, ...) */
    int subType;               /* G+0xe0 */
    int career;                /* G+0xdc: launch context; 8 = chapter race */
    int chapter;               /* G+0x3b0, 0..24 */
    float chapterScale;        /* chapter AIPerformanceScale, used when career == 8 */
    int playerCar;             /* index of the car the camera follows (rubber band focus) */
    int areaRow;               /* G+0x1dee4 (0x8c1a3f28): grip table 0x8c0f75a8 row 0..8 = LOCATIONS.INI [AREA] order
                                  (0x8c016bac -> 0x8c013114 -> 0x8c01bbc4; qa/evidence/E4-residuals.md) */
    int rain;                  /* G+0x1def0 (0x8c1a3f34): race stage INI Rain= 0..5 or Quick Race rain 0x8c18e4bc
                                  (0x8c016bac -> 0x8c01bbc4; qa/evidence/E4-residuals.md) */
    int fixedGrip;             /* G+0x1defc (0x8c1a3f40): demo flag (self-running race: grip 0.025, no extra AI load).
                                  Never set while the player races (0x8c012290, 0x8c059594; qa/evidence/E4-residuals.md) */
    float clock;               /* 0x8c545718 at race start */
    struct {
        int control;           /* car+0x418: 0 AI, 1 human, 2 ghost */
        int carDef;            /* D+0x00: car definition index (0..77) */
        float rating;          /* car definition +0x20 (CARS.INI value the band uses) */
        float startDelay;      /* D+0x2c */
        const char *ident;     /* CARS.INI Ident of carDef, at most 31 characters */
    } car[AIB_RT_CARS];
} AiBrainRace;

/* Writes the race globals, the driver record fields and the focus pointer. Call before
 * aiBrainSetRoute / aiBrainRaceStart. Car records are the caller's (aiBrainCar). */
int aiBrainRaceSetup(AiBrain *b, const AiBrainRace *race);
/* After the route is loaded and the car records hold their grid pose, in the order of the CARS
 * init 0x8c03b3e2: 0x8c07e890 (ranks), 0x8c07f1dc (rubber band parameters, ends in 0x8c0af07c),
 * 0x8c0a3d30 for every car (counting up the tick gate), 0x8c09de00 (lap counts at the line),
 * then one tracker and position sort pass 0x8c0a4346 + 0x8c0a336e. */
int aiBrainRaceStart(AiBrain *b);

typedef struct {
    int started;               /* 0x8c53b384: race running (countdown over) */
    int32_t raceTimeMs;        /* 0x8c53bb00 */
    float clock;               /* 0x8c545718: seconds, stamps rank changes */
} AiBrainClock;

/* One tick of the CARS update 0x8c03bad4, AI part, before physics:
 * 0x8c0a4f6c; the speed profile again (0x8c0ae62c) if the grip changed; per car: clear u16
 * +0x344, 0x8c0a5538 for an AI car; 0x8c07e900; 0x8c07ebec.
 * Car records must hold the current physics state. Returns 0, or the first unmapped address. */
uint32_t aiBrainPreTick(AiBrain *b, const AiBrainClock *clk);
/* The same in the three parts of the original's frame, for a caller that steps each car's physics between its AI
 * output and the next car's (ai_race.c): the brain tick and speed profile; per car, clear +0x344 and run 0x8c0a5538
 * for an AI car; then 0x8c07e900 and 0x8c07ebec. aiBrainPreTick runs all three. */
uint32_t aiBrainTickBegin(AiBrain *b, const AiBrainClock *clk);
uint32_t aiBrainCarOutput(AiBrain *b, int i);
uint32_t aiBrainTickOrder(AiBrain *b);
/* After physics and contacts: 0x8c0a50d0 for every car whose u16 +0x344 is nonzero. */
uint32_t aiBrainPostTick(AiBrain *b);
/* 0x8c0a5752: race finished or timed out, the AI drives car i from now on. */
uint32_t aiBrainHandToAi(AiBrain *b, int i);
#endif
