#ifndef MSR_RENDER_PACE_H
#define MSR_RENDER_PACE_H
/* How many vblanks one presented frame of a race lasts (queue P8). Pure C (tools/test_render_pace.c); render_frame.c
 * does the waiting and measures the cost.
 *
 * The original shows one 30 Hz tick every two vblanks. The port starts there (a steady 30) and goes to one vblank only
 * after a run of on-time frames with spare time on average. A few misses put the lock back. A lock that
 * did not hold makes the next promotion wait twice as long. State lives for one race, so each circuit finds its own. */
#include <stdbool.h>

typedef enum {
	PACE_OFF,   /* no waiting beyond the SDK's own vblank sync: measurements (render tests, perf lab) and host runs */
	PACE_30,    /* two vblanks */
	PACE_60,    /* one vblank */
	PACE_AUTO   /* two until one holds */
} PaceMode;

#define PACE_UP_MS 14.5f       /* maximum mean per window, retaining 2.2 ms at 59.83 Hz */
#define PACE_FAST_MS 12.0f     /* at least 4.7 ms spare on every frame */
#define PACE_FAST_FRAMES 12u   /* first promotion only, 0.4 s at 30 Hz */
#define PACE_WINDOW 30u        /* one second at the two-vblank lock */
#define PACE_DOWN_MS 16.0f     /* a frame this dear misses one vblank */
#define PACE_GAP_MS 100.0f     /* longer: a load, a suspend or an SD stall, not the scene */
#define PACE_UP_FRAMES (3u * PACE_WINDOW)
#define PACE_UP_FRAMES_MAX 1440u
#define PACE_MISS_WEIGHT 10u   /* a miss adds this, any other frame takes 1 away ... */
#define PACE_MISS_LIMIT 30u    /* ... and this much puts the lock back: three misses within about 20 frames */
#define PACE_HELD_FRAMES 1800u /* one vblank held this long (30 s): the next promotion waits the short time again */

typedef struct {
	PaceMode mode;
	unsigned interval;         /* vblanks per presented frame: 1 or 2 */
	unsigned good, need, miss, held, light;
	unsigned ups, downs;
	float windowMs;
} RenderPace;

/* Touch input and the top HUD stay at presentation rate. The bottom display holds its
 * last picture between updates. Vblank arithmetic also works across counter wrap. */
typedef struct {
	unsigned last;
	bool valid;
} DashPace;

static inline PaceMode paceDefault(bool measuring, bool newModel)
{
	return measuring ? PACE_OFF : newModel ? PACE_AUTO : PACE_30;
}

/* Use half the top presentation rate while driving. Keep the original model's
 * cap even under a developer override, and leave measurement runs untouched. */
static inline unsigned paceDashPeriod(unsigned minimum, unsigned interval)
{
	return minimum && 2u * interval > minimum ? 2u * interval : minimum;
}

static inline bool paceDashboard(DashPace *d, unsigned now, unsigned period, bool dirty)
{
	if (!dirty && d->valid && now - d->last < period) return false;
	d->valid = true;
	d->last = now;
	return true;
}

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
