#ifndef MSR_RENDER_INTERP_H
#define MSR_RENDER_INTERP_H
/* Frames drawn between the 30 Hz ticks (queue P9, P14). The last two tick states of the player's car and wheels, the
 * opponents and the race cameras are kept, and a frame is drawn at a blend of them. Advancing the blend phase by half
 * a tick (0.5 on the tick frame, 1.0 on the mid-tick frame at 60 Hz) keeps smooth 0.5-tick steps while showing every
 * tick's pad response on the tick frame itself — no later than the 30 Hz path. Physics, timers, rules, audio, effects
 * and the HUD stay on ticks and never read from here. Pure C (tools/test_render_interp.c).
 *
 * At the latest tick (mid-tick frame at 60 Hz, or blending off) the draw state IS the live state: the same car records
 * and sims, and bit-for-bit copies of the pose and cameras. Nothing is blended across a restart, pause or suspend (the
 * caller says so with renderInterpHold), a jump too large to be driving, or a camera cut; each cut is flagged in
 * RenderDrawState.carCut / camCut on the first drawn frame after the cut.
 *
 * Per race: renderInterpHold once, renderInterpTick after every tick, renderInterpFrame once per drawn frame. */
#include "camera.h"
#include "race.h"
#include "race_cars.h"

#define RENDER_INTERP_CAR_JUMP 4.5f   /* metres in one tick (135 m/s): above every car's top speed; a placement/reset */
#define RENDER_INTERP_CAM_JUMP 20.0f  /* metres in one tick: a camera cut */
#define RENDER_INTERP_RAMP 0.125f     /* blending ramps out over 8 frames on demotion to 30 Hz */
#define RENDER_INTERP_SNAP (1.0f / 64.0f) /* a phase this close to a tick is that tick */

/* Bit flags for RenderDrawState.carCut and RenderDrawState.camCut (queue P14). */
enum {
	RENDER_INTERP_CUT_NONE = 0,
	RENDER_INTERP_CUT_HOLD = 1u << 0,          /* renderInterpHold moved the pose (restart, reset, or suspend) */
	RENDER_INTERP_CUT_CAR_JUMP = 1u << 1,      /* car moved > RENDER_INTERP_CAR_JUMP in one tick or sim changed */
	RENDER_INTERP_CUT_CAM_INIT = 1u << 2,      /* retail camera moved from uninitialised (0,0,0) to live */
	RENDER_INTERP_CUT_CAM_VIEW = 1u << 3,      /* camera view preset changed */
	RENDER_INTERP_CUT_CAM_MODE = 1u << 4,      /* camera mode or update handler (chase <-> attached <-> TV) changed */
	RENDER_INTERP_CUT_CAM_LOOKBACK = 1u << 5,  /* look-back toggled */
	RENDER_INTERP_CUT_CAM_JUMP = 1u << 6,      /* camera eye jumped > RENDER_INTERP_CAM_JUMP in one tick */
	RENDER_INTERP_CUT_CAM_EXTERNAL = 1u << 7   /* explicit camera cut (flyby shot/end or trackside TV switch) */
};

/* The caller's live objects, as of the last tick. */
typedef struct {
	const Race *race;
	const VehicleSim *player;        /* NULL without the simulation */
	const RaceCars *opponents;       /* NULL without opponents; car 0 is the player */
	const CamObj *cam, *mirror;      /* NULL without the retail camera */
	int view;                        /* the camera view of that tick; a change is a cut */
	float travel, steer;             /* wheel travel and angle of the yaw-only draw */
	const float *opponentTravel;     /* RACE_CARS_MAX entries, or NULL */
} RenderTickState;

/* What to draw. Valid until the next call. */
typedef struct {
	Race race;                       /* x, y, z and yaw blended; the rest as the last tick */
	const VehicleSim *player;        /* the live sim, or a copy of it with a blended car record */
	const RaceCars *opponents;       /* the same; only count and car[] are filled in a copy */
	CamObj cam, mirror;              /* eye and target blended */
	float travel, steer;
	float opponentTravel[RACE_CARS_MAX];
	float blend;                     /* 1: the latest tick exactly; 0: the one before it */
	unsigned carCut, camCut;         /* RENDER_INTERP_CUT_* bits flagged on the first frame of a cut */
} RenderDrawState;

/* History becomes "now": nothing is blended with what was before. */
void renderInterpHold(const RenderTickState *now);
void renderInterpTick(const RenderTickState *now);
/* Signal an external camera cut (flyby shot/end or trackside TV camera switch) so the next frame does not blend. */
void renderInterpCutCam(void);
/* phase: the part of a tick that has passed since the last one (0..1). wanted: frames come faster than ticks. */
const RenderDrawState *renderInterpFrame(const RenderTickState *now, float phase, bool wanted);
/* For the host check: how many ticks were recorded since the program started, and where the player stood at the last. */
unsigned renderInterpTicks(float position[3]);
/* Cut masks and blend factor of the frame most recently returned by renderInterpFrame. */
void renderInterpLastCuts(unsigned *carCut, unsigned *camCut, float *blend);
/* Latest tick's front-left wheel steer angle (for the host P14 pad-to-picture latency counter). */
float renderInterpTickSteer(void);

#endif
