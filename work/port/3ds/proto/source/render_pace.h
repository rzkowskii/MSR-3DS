#ifndef MSR_RENDER_PACE_H
#define MSR_RENDER_PACE_H
/* How many vblanks one presented frame of a race lasts (queue P8). Pure C (tools/test_render_pace.c); render_frame.c
 * does the waiting and measures the cost.
 *
 * The original shows one 30 Hz tick every two vblanks. The port starts there (a steady 30) and goes to one vblank only
 * after every frame of a long run fitted well inside one vblank; a few frames over it put the lock back. A lock that
 * did not hold makes the next promotion wait twice as long. State lives for one race, so each circuit finds its own. */
#include <stdbool.h>

typedef enum {
	PACE_OFF,   /* no waiting beyond the SDK's own vblank sync: measurements (render tests, perf lab) and host runs */
	PACE_30,    /* two vblanks */
	PACE_60,    /* one vblank */
	PACE_AUTO   /* two until one holds */
} PaceMode;

#define PACE_UP_MS 14.0f       /* a frame this cheap counts towards one vblank (16.7 ms) */
#define PACE_DOWN_MS 16.0f     /* a frame this dear misses one vblank */
#define PACE_GAP_MS 100.0f     /* longer: a load, a suspend or an SD stall, not the scene */
#define PACE_UP_FRAMES 90u     /* cheap frames in a row before the first promotion (3 s at 30) */
#define PACE_UP_FRAMES_MAX 1440u
#define PACE_MISS_WEIGHT 10u   /* a miss adds this, any other frame takes 1 away ... */
#define PACE_MISS_LIMIT 30u    /* ... and this much puts the lock back: three misses within about 20 frames */
#define PACE_HELD_FRAMES 1800u /* one vblank held this long (30 s): the next promotion waits the short time again */

typedef struct {
	PaceMode mode;
	unsigned interval;         /* vblanks per presented frame: 1 or 2 */
	unsigned good, need, miss, held;
	unsigned ups, downs;
} RenderPace;

void paceInit(RenderPace *p, PaceMode mode);
/* The cost of one finished frame: the larger of its CPU and GPU time, waits excluded. Returns true when the interval
 * changed. */
bool paceSample(RenderPace *p, float costMs);
/* True when frames are to be drawn between ticks: presented faster than the tick. */
static inline bool paceBlends(const RenderPace *p) { return p->mode != PACE_OFF && p->interval == 1u; }
/* "off", "30", "60" or "auto"; anything else leaves *mode alone and returns false. */
bool paceParse(const char *word, PaceMode *mode);
const char *paceName(PaceMode mode);

#endif
