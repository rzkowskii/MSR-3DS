#ifndef MSR_AIDRIVER_PATH_H
#define MSR_AIDRIVER_PATH_H
/* AI race-line ("AI spline") of one route, as the retail loader 0x8c0a6544 leaves it in memory.
 *
 * Disc source: the area route file (GAME/AREAS/<AREA>.DYR or .NTR, Pak-compressed), one container
 * chunk (kind 0x22) per route slot; inside it a kind-0x24 chunk holds kind-0x25 items. An item's
 * payload (item+8) starts with s16 +4 branch group and s16 +6 branch index; index 0 is the main
 * line, otherwise a branch. Then u32 count and count 68-byte segments. The loader transforms the
 * segments in place; the AI code then reads them through the pointer at 0x8c5489d0.
 *
 * Segment (68 bytes), after loading:
 *   +0x00 float x   +0x04 float y   +0x08 float z
 *   +0x0c float cumulative distance from segment 0 (x/z)       (written by the loader)
 *   +0x10 float (from disc, 0.0 in St James slot 18)           (lane value base, unverified)
 *   +0x14 float (from disc; segment 0 multiplied by 1.0)       (positive lateral road half-width: 0x8c0a57b8, 0x8c0a2a90; qa/evidence/E4-residuals.md)
 *   +0x18 float (from disc, negated)                           (negative lateral road half-width: 0x8c0a57b8, 0x8c0a2a90; qa/evidence/E4-residuals.md)
 *   +0x1c float heading to the next segment, 4096 per turn, [0,4096)  (written by the loader)
 *   +0x20 u32 branch/junction pointer (0 on the main line unless a branch joins; 0x8c0a5cae)
 *   +0x24 u32 pointer to the previous segment (segment 0 -> last)       (0x8c0a64ba)
 *   +0x28 s16 index   +0x2a s8 corner flag (0x8c0a59c8)   +0x2b pad
 *   +0x2c..+0x43 six s32 per-car lane words (from disc)
 * Pointers are stored as 32-bit addresses. An AiPath maps them onto a host buffer (the arena,
 * usually the whole route container) through arenaAddr, the address the arena has in the
 * original memory map; on the 3DS pass (uint32_t)arena so the mapping is the identity. */
#include <stddef.h>
#include <stdint.h>

#define AI_SEG_SIZE 68

typedef struct {
    uint8_t *arena;     /* host buffer holding the segments */
    uint32_t arenaAddr; /* 32-bit address of arena[0] as stored in the records */
    uint8_t *base;      /* 0x8c5489d0 (host pointer to segment 0) */
    int32_t count;      /* 0x8c5489cc */
    float lapLength;    /* 0x8c548a2c (not written when count < 2) */
} AiPath;

/* Main-line part of 0x8c0a6544 (headings, distances, widths, indices), then 0x8c0a64ba
 * (clears +0x20, sets +0x24 links), then the main-line corner pass of 0x8c0a59c8.
 * seg must hold count 68-byte records in disc layout and be 4-byte aligned.
 * Branch items (0x8c0a5cae and the branch pass of 0x8c0a59c8) are NOT ported. */
void aiPathLoadMain(AiPath *path, uint8_t *arena, uint32_t arenaAddr, uint32_t segOffset, int32_t count);
static inline uint8_t *aiPathAt(const AiPath *p, uint32_t addr) { return addr ? p->arena + (addr - p->arenaAddr) : (uint8_t *)0; }
static inline uint32_t aiPathAddr(const AiPath *p, const uint8_t *q) { return q ? p->arenaAddr + (uint32_t)(q - p->arena) : 0u; }

/* Chunk-tree walk of 0x8c07385a / 0x8c0735e8 / 0x8c07365e / 0x8c0736de over the route container
 * at arena+containerOffset (the kind-0x22 chunk the handle 0x8c53b4e4 points to). Loads every
 * main-line item (s16 +6 == 0) like 0x8c0a6544 does and returns the number of branch items seen
 * (left untouched: their linking, 0x8c0a5cae, is not ported). arenaBytes is the actual accessible
 * buffer size, and path must be separate from that buffer. Returns -1 and leaves both untouched
 * if the required chunks are missing or a traversed link or item extent is invalid. */
int32_t aiPathLoadContainer(AiPath *path, uint8_t *arena, size_t arenaBytes, uint32_t arenaAddr, uint32_t containerOffset);

/* 0x8c09fc18: wrap an angle difference to [-2048, 2048] once. */
float aiAngleWrap(float d);

/* Helpers used by the AI code on the loaded segments. */
static inline float aiSegF(const uint8_t *s, int off) { float f; __builtin_memcpy(&f, s + off, 4); return f; }
static inline void aiSegSetF(uint8_t *s, int off, float f) { __builtin_memcpy(s + off, &f, 4); }
static inline uint32_t aiSegU(const uint8_t *s, int off) { uint32_t u; __builtin_memcpy(&u, s + off, 4); return u; }
static inline void aiSegSetU(uint8_t *s, int off, uint32_t u) { __builtin_memcpy(s + off, &u, 4); }
#endif
