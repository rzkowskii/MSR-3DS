#ifndef EVENT_EXHIBITION_H
#define EVENT_EXHIBITION_H
/* EXHIBITION on the garage car page (handler 0x8c0c6c5a; qa/evidence/E27-exhibition.md): an AI-only
 * demonstration race between two cars of the browsed type on the circuit of a random demo. It has no event kind,
 * no result and no save (the demo path, _DAT_8c1a3f40 == 1, bypasses them). Pure C11, no 3DS dependency. */
#include <stdbool.h>
#include <stdint.h>
#include "quick_race.h"

#define EXH_OPPONENTS 2                 /* the handler fills STREETRACE_1 and STREETRACE_2 and sets the count to 2 */
#define EXH_DEMO_NAME "TESTING"         /* the demo entry the handler rewrites, found by exact (strcmp) name */

/* Index of the demo named exactly "TESTING" in pack->demos[] (0x8c0c6c76..0x8c0c6ca6), or -1 (the original prints
 * "Cannot find demo TESTING"). "TESTING_2" and "TESTING_3" do not match. */
int exhFindTesting(const MenusPack *pack);

/* Circuit draw (0x8c0c6cf2..0x8c0c6d04): one step of the LCG 0x8c02fc08, then rand % (demoCount - 1) with the signed
 * remainder helper 0x8c02fb40 (r1 % r0; r0 == 0 gives 0). The LAST demo is never drawn; the draw may land on TESTING
 * itself, on TESTING_2 or on TESTING_3. Returns the demo index. */
int exhPickDemo(const MenusPack *pack, uint32_t *randState);

/* Builds the exhibition (0x8c0c6c5a). browsedCar is the car on the page (0x8c189340), 0..pack->carCount-1.
 * Both cars are the browsed car (car record +0x08, 0x8c0c6d86) and wear its colour entries 0 and 1 (car record
 * +0x120 + i*12, 0x8c0c6da2), not the paint chosen on the page. Timeout, results, save and weather follow the
 * WATCH DEMO plan (E24). Returns false and leaves *out zeroed when the pack has no TESTING demo, the car is out of
 * range, or the drawn demo has no circuit. The original, with no TESTING demo, starts a bogus demo index instead. */
bool exhBuild(const MenusPack *pack, int browsedCar, uint32_t *randState, QrDemoPlan *out);

/* The forced clock of a demo (0x8c012290, not in QrDemoPlan): the retail race set-up draws the minute of the forced hour
 * (0x8c0122be: DAT_8c109e0c = rand % 60, on every race start) and, for every demo that is not the Quick Race WATCH DEMO
 * (_DAT_8c186120 != 0x10), the hour (0x8c012378: _DAT_8c1a3f44 = rand % 24 + 1; 0x8c011cfc then takes it % 24). */
typedef struct { int minute; int hour; } ExhDemoClock;

/* exhBuild that also returns the two draws the original makes between the circuit draw and the followed-car draw
 * (qa/evidence/E72-exhibition-draw-order.md, X1 Batch 12): the LCG order of an EXHIBITION is 4 steps, circuit
 * (0x8c0c6cf2), minute (0x8c0122be), hour (0x8c012378), followed car (0x8c01254e, rand % TESTING's opponent count 2).
 * clock may be NULL (exhBuild). Nothing in the port reads the clock yet; the draws are still taken so the followed car
 * is the original's 4th value, not the 2nd. */
bool exhBuildClock(const MenusPack *pack, int browsedCar, uint32_t *randState, QrDemoPlan *out, ExhDemoClock *clock);

#endif
