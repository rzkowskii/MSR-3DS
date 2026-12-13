#ifndef MSR_AI_STEER_H
#define MSR_AI_STEER_H
/* Steering-target cluster of the opponent AI (MSR.BIN USA Rev A), on the AiMem retail address
 * space. See notes/steer.md for globals and memory ranges. Build with -ffp-contract=off.
 * Link with aimem.c, ai_avoid.c (0x8c0a30c8), ai_geom.c (0x8c0a412e) and
 * proto/source/{aidriver_track,aidriver_math,aidriver_path,route_guard,aibrain}.c. */
#include "aimem.h"

/* 0x8c0a3f08: side of point (px,pz) relative to the line (x0,z0)-(x1,z1); returns
 * (int16)ftrc(cross) > 0. */
uint32_t ai_8c0a3f08(AiMem *m, float x0, float z0, float x1, float z1, float px, float pz);
/* 0x8c0a358c(A, r5 = mode, fr4 = cross of previous segment, fr5 = cross of current segment):
 * progress, target point/heading, signed lateral offset, corner trigger of state A+0x12e = 2.
 * mode is read but has no effect (dead test at the end of the original). */
void ai_8c0a358c(AiMem *m, uint32_t A, uint32_t mode, float prev, float cur);
/* 0x8c09fc36(A): A+0xec = 2 + 2*sin(folded heading error A+0xd0 - A+0x78). */
void ai_8c09fc36(AiMem *m, uint32_t A);
/* 0x8c0a417a(A) (0x8c0a433c is its epilogue): junction handler, always writes A+4. */
void ai_8c0a417a(AiMem *m, uint32_t A);
/* 0x8c0a4346(): per-tick segment tracker (proto aiTrackerStep) composed with the real callees
 * 0x8c0a417a, 0x8c0a358c, 0x8c0a34bc (proto aiBrainLapCount) and 0x8c09fc36. All segments
 * (main line and branches) must lie in the one AiMem region that holds *0x8c5489d0. */
void ai_8c0a4346(AiMem *m);
#endif
