/* render_interp.c: see render_interp.h. Car record offsets as in car_pose.h; the wheel spin angle at +0x20 grows by
 * +0x24 each step and wraps by 20 pi (vehicle_tyre.c), so the difference of two ticks is never ambiguous. */
#include "render_interp.h"
#include "car_pose.h"
#include <math.h>
#include <string.h>

#define SPIN_WRAP 62.8318558f
#define TURN 6.28318530718f
/* Offsets in one wheel record: hub height, steering angle, spin angle. */
enum { WHEEL_HEIGHT = 0x08, WHEEL_STEER = 0x1c, WHEEL_SPIN = 0x20 };

typedef struct {
	const VehicleSim *sim;           /* NULL: no car in this slot */
	float m[16];
	float wheel[4][3];               /* height, steer, spin */
} CarSample;

typedef struct {
	bool present;
	float eye[3], at[3];
	int32_t mode, lookBack;
	uint32_t update;
} CamSample;

typedef struct {
	float x, y, z, yaw, travel, steer, opponentTravel[RACE_CARS_MAX];
	int view;
	CarSample car[RACE_CARS_MAX];    /* 0: the player */
	CamSample cam, mirror;
} Sample;

static Sample before, latest;
static bool haveSample;              /* at least one hold or tick has populated latest */
static bool pair;                    /* before and latest are two ticks of one drive */
static float weight;                 /* 0..1: how far blending is active */
static unsigned ticks;
static unsigned pendingCarCut, pendingCamCut;   /* latched cuts, consumed by the next renderInterpFrame */
static unsigned tickCamCut;                     /* camera cut active across the current before..latest pair */
static bool externalCamCut;                     /* external cut signalled since the last tick */
static RenderDrawState draw;
static VehicleSim shadow[RACE_CARS_MAX];
static RaceCars shadowCars;

static float rdf(const uint8_t *p) { float v; memcpy(&v, p, sizeof v); return v; }
static void wrf(uint8_t *p, float v) { memcpy(p, &v, sizeof v); }
static float mix(float a, float b, float t) { return a + (b - a) * t; }

static bool jumped(const float a[3], const float b[3], float limit)
{
	const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];
	return !(x * x + y * y + z * z <= limit * limit);
}

static bool camValid(const CamObj *cam)
{
	return cam && (cam->eye[0] != 0.0f || cam->eye[1] != 0.0f || cam->eye[2] != 0.0f ||
	               cam->target[0] != 0.0f || cam->target[1] != 0.0f || cam->target[2] != 0.0f);
}

static const VehicleSim *carOf(const RenderTickState *now, int i)
{
	if (!i) return now->player;
	if (!now->player || !now->opponents || i >= now->opponents->count || !now->opponents->car[i].live) return NULL;
	return now->opponents->car[i].sim;
}

static void sampleCam(CamSample *out, const CamObj *cam)
{
	out->present = camValid(cam);
	if (!out->present) {
		memset(out, 0, sizeof *out);
		return;
	}
	memcpy(out->eye, cam->eye, sizeof out->eye);
	memcpy(out->at, cam->target, sizeof out->at);
	out->mode = cam->mode;
	out->lookBack = cam->lookBack;
	out->update = cam->update;
}

static void sample(Sample *out, const RenderTickState *now)
{
	out->x = now->race->x;
	out->y = now->race->y;
	out->z = now->race->z;
	out->yaw = now->race->yaw;
	out->travel = now->travel;
	out->steer = now->steer;
	out->view = now->view;
	for (int i = 0; i < RACE_CARS_MAX; i++) {
		CarSample *c = &out->car[i];
		out->opponentTravel[i] = now->opponentTravel ? now->opponentTravel[i] : 0.0f;
		c->sim = carOf(now, i);
		if (!c->sim) continue;
		memcpy(c->m, c->sim->car, sizeof c->m);
		for (int k = 0; k < 4; k++) {
			const uint8_t *w = c->sim->car + CAR_POSE_WHEEL0 + CAR_POSE_WHEEL_STRIDE * k;
			c->wheel[k][0] = rdf(w + WHEEL_HEIGHT);
			c->wheel[k][1] = rdf(w + WHEEL_STEER);
			c->wheel[k][2] = rdf(w + WHEEL_SPIN);
		}
	}
	sampleCam(&out->cam, now->cam);
	sampleCam(&out->mirror, now->mirror);
}

static unsigned camCutReason(const CamSample *a, const CamSample *b, int viewA, int viewB, bool ext)
{
	unsigned cut = ext ? RENDER_INTERP_CUT_CAM_EXTERNAL : RENDER_INTERP_CUT_NONE;
	if (a->present != b->present) cut |= RENDER_INTERP_CUT_CAM_INIT;
	if (!a->present || !b->present) return cut;
	if (viewA != viewB) cut |= RENDER_INTERP_CUT_CAM_VIEW;
	if (a->mode != b->mode || a->update != b->update) cut |= RENDER_INTERP_CUT_CAM_MODE;
	if (a->lookBack != b->lookBack) cut |= RENDER_INTERP_CUT_CAM_LOOKBACK;
	if (jumped(a->eye, b->eye, RENDER_INTERP_CAM_JUMP)) cut |= RENDER_INTERP_CUT_CAM_JUMP;
	return cut;
}

void renderInterpHold(const RenderTickState *now)
{
	Sample next;
	sample(&next, now);
	if (haveSample) {
		const float oldCar[3] = {latest.x, latest.y, latest.z}, newCar[3] = {next.x, next.y, next.z};
		if (jumped(oldCar, newCar, 0.05f) || latest.car[0].sim != next.car[0].sim)
			pendingCarCut |= RENDER_INTERP_CUT_HOLD;
		unsigned cc = camCutReason(&latest.cam, &next.cam, latest.view, next.view, externalCamCut);
		if (!cc && latest.cam.present && next.cam.present && jumped(latest.cam.eye, next.cam.eye, 0.05f))
			cc = RENDER_INTERP_CUT_HOLD;
		if (cc) pendingCamCut |= cc | RENDER_INTERP_CUT_HOLD;
		else if (jumped(oldCar, newCar, 0.05f)) pendingCamCut |= RENDER_INTERP_CUT_HOLD;
	}
	latest = next;
	before = latest;
	haveSample = true;
	pair = false;
	tickCamCut = 0;
	externalCamCut = false;
}

void renderInterpTick(const RenderTickState *now)
{
	before = latest;
	sample(&latest, now);
	if (haveSample) {
		const float oldCar[3] = {before.x, before.y, before.z}, newCar[3] = {latest.x, latest.y, latest.z};
		const bool simJump = before.car[0].sim != latest.car[0].sim ||
		    (latest.car[0].sim && jumped(before.car[0].m + 12, latest.car[0].m + 12, RENDER_INTERP_CAR_JUMP));
		if (jumped(oldCar, newCar, RENDER_INTERP_CAR_JUMP) || simJump)
			pendingCarCut |= RENDER_INTERP_CUT_CAR_JUMP;
		tickCamCut = camCutReason(&before.cam, &latest.cam, before.view, latest.view, externalCamCut);
		pendingCamCut |= tickCamCut;
	} else {
		tickCamCut = 0;
	}
	externalCamCut = false;
	haveSample = true;
	pair = true;
	ticks++;
}

void renderInterpCutCam(void)
{
	externalCamCut = true;
	pendingCamCut |= RENDER_INTERP_CUT_CAM_EXTERNAL;
}

unsigned renderInterpTicks(float position[3])
{
	position[0] = latest.x;
	position[1] = latest.y;
	position[2] = latest.z;
	return ticks;
}

void renderInterpLastCuts(unsigned *carCut, unsigned *camCut, float *blend)
{
	if (carCut) *carCut = draw.carCut;
	if (camCut) *camCut = draw.camCut;
	if (blend) *blend = draw.blend;
}

float renderInterpTickSteer(void)
{
	return latest.car[0].sim ? latest.car[0].wheel[0][1] : latest.steer;
}

/* A copy of the sim whose car record is the blend; the live sim when this car must not be blended. */
static const VehicleSim *blendCar(int i, const VehicleSim *live, float t)
{
	const CarSample *a = &before.car[i], *b = &latest.car[i];
	if (!live || a->sim != live || b->sim != live || jumped(a->m + 12, b->m + 12, RENDER_INTERP_CAR_JUMP)) return live;
	VehicleSim *out = &shadow[i];
	memcpy(out, live, sizeof *out);
	float m[16];
	memcpy(m, b->m, sizeof m);
	for (int row = 0; row < 3; row++) {
		float *r = m + 4 * row;
		for (int k = 0; k < 3; k++) r[k] = mix(a->m[4 * row + k], b->m[4 * row + k], t);
		const float length = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
		if (length > 0.0f) for (int k = 0; k < 3; k++) r[k] /= length;
	}
	for (int k = 12; k < 15; k++) m[k] = mix(a->m[k], b->m[k], t);
	/* At the earlier tick the matrix is that tick's, not its renormalised neighbour. */
	if (t <= 0.0f) for (int k = 0; k < 15; k++) if ((k & 3) != 3) m[k] = a->m[k];
	memcpy(out->car, m, sizeof m);
	for (int k = 0; k < 4; k++) {
		uint8_t *w = out->car + CAR_POSE_WHEEL0 + CAR_POSE_WHEEL_STRIDE * k;
		wrf(w + WHEEL_HEIGHT, mix(a->wheel[k][0], b->wheel[k][0], t));
		wrf(w + WHEEL_STEER, mix(a->wheel[k][1], b->wheel[k][1], t));
		wrf(w + WHEEL_SPIN, t <= 0.0f ? a->wheel[k][2] :
		    a->wheel[k][2] + remainderf(b->wheel[k][2] - a->wheel[k][2], SPIN_WRAP) * t);
	}
	return out;
}

static void blendCam(CamObj *out, const CamSample *a, const CamSample *b, float t, unsigned cutMask)
{
	if (cutMask || camCutReason(a, b, before.view, latest.view, false))
		return;
	for (int k = 0; k < 3; k++) {
		out->eye[k] = mix(a->eye[k], b->eye[k], t);
		out->target[k] = mix(a->at[k], b->at[k], t);
	}
}

const RenderDrawState *renderInterpFrame(const RenderTickState *now, float phase, bool wanted)
{
	/* Lead by half a tick (one 60 Hz vblank) so the tick frame draws 0.5 and the mid-tick frame draws 1.0:
	 * uniform 0.5-tick steps at 60 Hz and zero extra pad-to-picture delay compared to 30 Hz. */
	const float lead = phase + 0.5f;
	const float since = !(lead > RENDER_INTERP_SNAP) ? 0.0f : lead >= 1.0f - RENDER_INTERP_SNAP ? 1.0f : lead;
	/* Turning blending on immediately at 1.0 never steps backwards or above 1.0x speed (since >= 0.5).
	 * Turning it off snaps cleanly when since == 1.0 (t is already 1.0), else eases out over 8 frames. */
	if (wanted) weight = 1.0f;
	else if (!pair || since >= 1.0f) weight = 0.0f;
	else weight = fmaxf(weight - RENDER_INTERP_RAMP, 0.0f);
	const float t = 1.0f - weight * (1.0f - since);

	draw.race = *now->race;
	draw.player = now->player;
	draw.opponents = now->opponents;
	if (now->cam) draw.cam = *now->cam; else memset(&draw.cam, 0, sizeof draw.cam);
	if (now->mirror) draw.mirror = *now->mirror; else memset(&draw.mirror, 0, sizeof draw.mirror);
	draw.travel = now->travel;
	draw.steer = now->steer;
	for (int i = 0; i < RACE_CARS_MAX; i++)
		draw.opponentTravel[i] = now->opponentTravel ? now->opponentTravel[i] : 0.0f;
	draw.blend = 1.0f;
	draw.carCut = pendingCarCut;
	draw.camCut = pendingCamCut;
	pendingCarCut = 0;
	pendingCamCut = 0;
	if (!pair || !(t < 1.0f)) return &draw;
	draw.blend = t;

	const float from[3] = {before.x, before.y, before.z}, to[3] = {latest.x, latest.y, latest.z};
	if (!jumped(from, to, RENDER_INTERP_CAR_JUMP)) {
		draw.race.x = mix(before.x, latest.x, t);
		draw.race.y = mix(before.y, latest.y, t);
		draw.race.z = mix(before.z, latest.z, t);
		draw.race.yaw = t <= 0.0f ? before.yaw : before.yaw + remainderf(latest.yaw - before.yaw, TURN) * t;
		draw.travel = mix(before.travel, latest.travel, t);
		draw.steer = mix(before.steer, latest.steer, t);
	}
	draw.player = blendCar(0, now->player, t);
	if (now->opponents) {
		shadowCars.count = now->opponents->count;
		for (int i = 0; i < now->opponents->count && i < RACE_CARS_MAX; i++) {
			shadowCars.car[i] = now->opponents->car[i];
			if (!i) shadowCars.car[i].sim = (VehicleSim *)draw.player;
			else if (shadowCars.car[i].live) {
				shadowCars.car[i].sim = (VehicleSim *)blendCar(i, now->opponents->car[i].sim, t);
				draw.opponentTravel[i] = mix(before.opponentTravel[i], latest.opponentTravel[i], t);
			}
		}
		draw.opponents = &shadowCars;
	}
	blendCam(&draw.cam, &before.cam, &latest.cam, t, tickCamCut);
	blendCam(&draw.mirror, &before.mirror, &latest.mirror, t, 0);
	return &draw;
}
