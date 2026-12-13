#ifndef MSR_AIBRAIN_H
#define MSR_AIBRAIN_H
/* Opponent AI brain, verified leaves of the per-tick tree 0x8c0a4f6c and its init.
 * Records keep their retail byte layout so the port can be compared byte for byte:
 *   AI block A      0x144 bytes  (retail 0x8c5481fc + i*0x144)
 *   racer record D  0x28c bytes  (retail 0x8c1a2ae4 + i*0x28c = G+0x1caa0, G = 0x8c186044)
 *   AI globals      0x110 bytes  (retail 0x8c548994..0x8c548aa3, see AIG_* below)
 * List words in the globals hold retail-form block addresses (blocksAddr + i*0x144), exactly
 * as the original stores pointers; the port maps them back through blocksAddr. */
#include <stdint.h>

#define AIB_BLOCK 0x144
#define AIB_REC   0x28c
#define AIB_MAXC  6
#define AIG_BASE  0x8c548994u
#define AIG_SIZE  0x110
/* retail addresses inside the AI globals image */
#define AIG_LIST_PROG  0x8c548994u /* u32[1..n] blocks sorted by A+0x38 only (1-based)     */
#define AIG_LIST_RANK  0x8c5489b0u /* u32[1..n] blocks sorted by lap A+0x128, then A+0x38 */
#define AIG_SEGCOUNT   0x8c5489ccu /* main-line segment count                              */
#define AIG_SEGBASE    0x8c5489d0u /* main-line segment base                               */
#define AIG_K_A24      0x8c548a24u
#define AIG_K_A28      0x8c548a28u /* copied to A+0xb4 by 0x8c0a4fec                       */
#define AIG_LAPLEN     0x8c548a2cu /* lap length (float)                                   */
#define AIG_GATE       0x8c548a44u /* u16: brain enabled                                    */
#define AIG_CONTACT    0x8c548a4cu /* s32[6] contact counters (cleared when unchanged)      */
#define AIG_CONTACT0   0x8c548a64u /* s32[6] previous values                                */

typedef struct {
    uint8_t *blocks;       /* carCount AI blocks */
    uint32_t blocksAddr;   /* retail-form address of blocks[0] for list words */
    uint8_t *rec;          /* racer records (carCount * AIB_REC) */
    int32_t carCount;      /* 0x8c1860f8 */
    int32_t startWord;     /* 0x8c53b384, read through 0x8c073ea0 (race started) */
    int32_t word53b388;    /* 0x8c53b388 (lap counting suppressed when nonzero) */
    int32_t debugOverlay;  /* 0x8c114b08; -1 in the image (0x8c0aeae4 then does nothing) */
    uint8_t g[AIG_SIZE];   /* AI globals image */
} AiBrainWorld;

/* 0x8c0a336e (+ swap helpers 0x8c0a333a / 0x8c0a3354): race position sort; writes A+0x129
 * (position by lap and progress) and A+0x12a (position by progress only). */
void aiBrainSortPositions(AiBrainWorld *w);
/* 0x8c0a34bc(A, newProgress): lap counter A+0x128 from the progress jump across the seam.
 * Called by the tracker before it stores newProgress to A+0x38. */
void aiBrainLapCount(AiBrainWorld *w, int32_t i, float newProgress);
/* 0x8c0a4f00: per-tick pedal fix-ups (A+0x14 = 1 when A+0x12e; A+0x90 == -10000 -> 0). */
void aiBrainPedalFixups(AiBrainWorld *w);
/* 0x8c0a5010: contact counter debounce (counter cleared when unchanged since last tick). */
void aiBrainContactDebounce(AiBrainWorld *w);
/* 0x8c0a50ae(i): clear contact counter i and its previous value. */
void aiBrainContactClear(AiBrainWorld *w, int32_t i);
/* 0x8c0a4fec(A): recovery reset (state 2, steer 0, stuck timer 0, A+0xb4 = *0x8c548a28). */
void aiBrainRecoveryReset(AiBrainWorld *w, int32_t i);
/* 0x8c0a3c4c: AI tunables init (race start). */
void aiBrainTunablesInit(AiBrainWorld *w);
/* 0x8c0aeae4: debug overlay; a no-op while debugOverlay == -1 (the image value). Returns 0
 * when it did nothing, -1 when the overlay is on (not ported). */
int32_t aiBrainDebugOverlay(AiBrainWorld *w);

/* raw accessors for the globals image */
static inline uint8_t *aiBrainG(AiBrainWorld *w, uint32_t retailAddr){return w->g + (retailAddr - AIG_BASE);}
#endif
