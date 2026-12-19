/* camera_3ds.c: see camera_3ds.h. Compiled only for the 3DS build. */
#ifdef __3DS__
#include "camera_3ds.h"
#include "render_lens.h"
#include "camera_race.h"
#include "camera_flyby.h"
#include "camera_tv.h"
#include "diag.h"
#include "render_interp.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

circlePosition camCstick(bool live)
{
	circlePosition p = {0, 0};
	if (live && irrstSharedMem) hidCstickRead(&p);
	return p;
}

/* The race lens' half-tangents are scaled by this: 1 for the race cameras, else the flyby's or a trackside lens. */
static float lensScale = 1.0f;

void camRaceProjection(C3D_Mtx *projection, float nearZ, float farZ, bool logIt)
{
	const float fovY = 2.0f * atanf(camRaceTanY() * lensScale), aspect = camRaceAspect();
	Mtx_PerspTilt(projection, fovY, aspect, nearZ, farZ, false);   /* right-handed, as every world view */
	if (!logIt) return;
	/* Read back from the matrix the world is drawn with, not from the numbers asked for. The top screen is turned a
	 * quarter: r[0].y maps the picture's height, r[1].x (negated) its width. */
	const float tanY = 1.0f / projection->r[0].y, tanX = -1.0f / projection->r[1].x;
	diagLog("CAMERA lens tan_x=%.6f tan_y=%.6f aspect=%.4f", tanX, tanY, tanX / tanY);
}

static bool probing(void);

static FlybyRoute flybyRoute;
static Flyby flyby;
static bool flybyAvailable;

/* The records carry state, so a restart goes back to what the race load read, without reading the card again. */
static CamTvSet tvSet, tvAsLoaded;
static CamTv tv;
static const CamObj *tvBlock;   /* the player's camera block, once a camera step has run */
static char tvPath[160], tvCircuit[32];
static float tvResultsDebt;

static void tvLoad(bool fromCard)
{
	const char *why = NULL;
	if (fromCard) {
		camTvRead(&tvSet, tvPath, tvCircuit, &why);
		tvAsLoaded = tvSet;
	} else tvSet = tvAsLoaded;
	camTvReset(&tv);
	tvBlock = NULL;
	tvResultsDebt = 0.0f;
	if (!fromCard) return;
	if (why) diagLog("TV cameras off: %s", why);
	else diagLog("TV cameras ready: %lu", (unsigned long)tvSet.count);
}

void camTvTick(CamChase *chase, CamObj cams[CAM_PLAYERS], const CamChaseIn *in, const unsigned char *car,
               uint8_t *viewports)
{
	float position[3], velocity[3];
	memcpy(position, car + 0x30, sizeof position);
	memcpy(velocity, car + 0x40, sizeof velocity);
	const CamTvCar tvCar = {position, velocity};
	const bool was = tvBlock && tvBlock->update == CAM_UPDATE_TV;
	const int32_t prevCur = tv.track.cur;
	camTvStep(&tv, &tvSet, chase, cams, in, &tvCar, viewports);
	tvBlock = &cams[in->player];
	const bool on = tvBlock->update == CAM_UPDATE_TV;
	if (on != was || (on && tv.track.cur != prevCur)) renderInterpCutCam();
	if (on && !was) diagLog("TV cameras take over");
	if (on && probing()) fprintf(stderr, "CAMPROBE tv camera=%ld fov=%.3f eye_x=%.4f eye_z=%.4f\n",
	                             (long)tv.track.cur, tvBlock->fov, tvBlock->eye[0], tvBlock->eye[2]);
}

bool camTvResultsStep(bool onResults, float frameSeconds)
{
	if (!onResults || !tvSet.count) {
		tvResultsDebt = 0.0f;
		return false;
	}
	tvResultsDebt += frameSeconds > 0.1f ? 0.1f : frameSeconds;
	if (tvResultsDebt < 1.0f / 30.0f) return false;
	tvResultsDebt -= 1.0f / 30.0f;
	return true;
}

static void flybyLog(void)
{
	diagLog("FLYBY start cameras=%d,%d,%d", flyby.cams[0], flyby.cams[1], flyby.cams[2]);
	if (probing()) fputs("CAMPROBE flyby start\n", stderr);
}

void camFlybyOpen(const char *flybyPath, const char *camerasPath, const char *circuit, bool flybyAllowed)
{
	snprintf(tvPath, sizeof tvPath, "%s", camerasPath);
	snprintf(tvCircuit, sizeof tvCircuit, "%s", circuit);
	tvLoad(true);
	const char *why = "not a player's race";
	flybyAvailable = flybyAllowed && flybyRead(&flybyRoute, flybyPath, circuit, &why);
	flyby.active = false;
	if (lensScale != 1.0f) {   /* the last race was left during its flyby */
		lensScale = 1.0f;
		renderFrameRelens(false);
	}
	if (!flybyAvailable) {
		diagLog("FLYBY off: %s", why);
		return;
	}
	tv.random = flyby.random = (uint32_t)svcGetSystemTick();   /* the original's generator, seeded by what ran before */
	flybyStart(&flyby, &flybyRoute);
	flybyLog();
}

void camFlybyRestart(void)
{
	tvLoad(false);
	if (!flybyAvailable) return;
	flybyStart(&flyby, &flybyRoute);
	renderInterpCutCam();
	flybyLog();
}

bool camFlybyTick(float step, bool aHeld)
{
	if (!flyby.active) return false;
	const int shot = flyby.shot;
	if (flybyTick(&flyby, step, aHeld)) {
		if (flyby.shot != shot) {
			renderInterpCutCam();
			diagLog("FLYBY shot=%d tick=%lu", flyby.shot + 1, (unsigned long)flyby.ticks);
		}
		return true;
	}
	renderInterpCutCam();
	diagLog("FLYBY end ticks=%lu skipped=%d", (unsigned long)flyby.ticks, aHeld);
	if (probing()) fprintf(stderr, "CAMPROBE flyby end ticks=%lu skipped=%d\n", (unsigned long)flyby.ticks, aHeld);
	return false;
}

bool camFlybyActive(void)
{
	return flyby.active;
}

int camFlybyShot(void)
{
	return flyby.active ? flyby.shot : -1;
}

const char *camFlybyCity(void)
{
	return flybyAvailable ? flybyRoute.city : "";
}

const char *camFlybyArea(void)
{
	return flybyAvailable ? flybyRoute.area : "";
}

int32_t camFlybyCityGmt(void)
{
	return flybyAvailable ? flybyRoute.cityGmt : 0;
}

float camFlybyDrawDistance(void)
{
	return flybyAvailable ? flybyRoute.drawDistance : 0.0f;
}

bool camTvActive(void)
{
	return tvBlock && tvBlock->update == CAM_UPDATE_TV && tvBlock->fov > 0.0f;
}

float camDetailZoom(void)
{
	if (flyby.active) return 640.0f;   /* camera_flyby.h */
	if (tvBlock && tvBlock->update == CAM_UPDATE_TV && tvBlock->fov > 0.0f) return tvBlock->fov;
	return 320.0f;
}

void camFlybyScene(RenderFrame *scene)
{
	const bool trackside = tvBlock && tvBlock->update == CAM_UPDATE_TV && tvBlock->fov > 0.0f;
	const float lens = flyby.active ? FLYBY_LENS_SCALE : trackside ? CAM_TV_LENS_SCALE(tvBlock->fov) : 1.0f;
	scene->cars.zoom = trackside ? tvBlock->fov : 0.0f;   /* T1: how far cars are drawn (car_sight.h) */
	scene->tvCamera = trackside;                          /* T1: the city selection (render_city.h) */
	scene->freeCamera = flyby.active;
	if (lens != lensScale) {
		lensScale = lens;
		renderFrameRelens(!trackside);   /* a trackside camera zooms every step: do not log each */
	}
	if (!flyby.active) return;
	scene->eye = FVec3_New(flyby.eye[0], flyby.eye[1], flyby.eye[2]);
	scene->at = FVec3_New(flyby.at[0], flyby.at[1], flyby.at[2]);
	scene->carReady = false;
	scene->hideOwnCar = true;
	scene->mirror = NULL;
	scene->simPlayer = NULL;
	scene->simOpponents = NULL;
	if (probing()) fprintf(stderr, "CAMPROBE flyshot shot=%d tick=%lu eye_x=%.4f eye_z=%.4f cars=%d\n", flyby.shot + 1,
	                       (unsigned long)flyby.ticks, scene->eye.x, scene->eye.z, renderFrameShowsCars(scene));
}

static bool probing(void)
{
	static int on = -1;
	if (on < 0) on = getenv("MSR_HOST_CAMLOG") != NULL;   /* no environment on the console */
	return on;
}

void camProbeTick(const CamChase *chase, bool go)
{
	static unsigned tick;
	if (probing()) fprintf(stderr, "CAMPROBE tick n=%u view=%d go=%d off_y=%.5f\n", ++tick, (int)chase->view[0], go,
	                       chase->eyeOff[0][1]);
}

void camProbeFrame(const ControlsFrame *pad, const unsigned char *carRecord, float carX, float carY, float carZ,
                   float carYaw, float speed, C3D_FVec eye, C3D_FVec at, bool ownCarDrawn)
{
	static unsigned frame;
	if (!probing() || frame++ % 2u) return;
	float pedal;
	memcpy(&pedal, carRecord + 0x324, sizeof pedal);   /* pedal A of the simulated car */
	/* the view's direction against the car's heading, and the eye's place round the car */
	float turn = atan2f(at.x - eye.x, at.z - eye.z) - carYaw;
	turn = remainderf(turn, 6.28318531f);
	fprintf(stderr, "CAMPROBE frame view=%d accel=%.3f car_pedal=%.3f speed=%.3f look_yaw=%.3f look_back=%d turn=%.3f "
	        "dist=%.3f height=%.3f own_car=%d\n", camRaceView(), pad->accel, pedal, speed, pad->lookYaw, pad->lookBack, turn,
	        hypotf(eye.x - carX, eye.z - carZ), eye.y - carY, ownCarDrawn);
}

/* Top-screen rectangle: the original's 192x64 at line 32 of 480, scaled to 240 lines, centred. */
#define MIRROR_W CAM_MIRROR_SCREEN_W
#define MIRROR_H CAM_MIRROR_SCREEN_H
#define MIRROR_TOP CAM_MIRROR_SCREEN_TOP

typedef struct { float x, y, z; s16 u, v; u8 rgba[4]; } MirrorVertex;

static struct {
	C3D_Tex texture;
	C3D_RenderTarget *target;
	MirrorVertex *quad;
	int uProjection, uModelView, uUvScale;
	bool drawn, logged, profileOn, lowDetail;
} mirror;

void camMirrorSetProfile(bool on, bool lowDetail)
{
	mirror.profileOn = on;
	mirror.lowDetail = lowDetail;
}

bool camMirrorLowDetail(void)
{
	return mirror.lowDetail;
}

bool camMirrorOn(void)
{
	return mirror.target != NULL;
}

void camMirrorClose(void)
{
	if (mirror.target) {
		C3D_RenderTargetDelete(mirror.target);
		C3D_TexDelete(&mirror.texture);
		mirror.target = NULL;
	}
	if (mirror.quad) {
		linearFree(mirror.quad);
		mirror.quad = NULL;
	}
	mirror.drawn = mirror.logged = false;
}

void camMirrorOpen(bool allowed, int uProjection, int uModelView, int uUvScale)
{
	camMirrorClose();
	if (!allowed) return;
	bool want = mirror.profileOn;
	FILE *f = fopen("sdmc:/3ds/msr3ds/mirror.txt", "rb");
	if (f) {
		const int first = fgetc(f);
		fclose(f);
		if (first == '1') want = true;
		else if (first == '0') want = false;
	}
	if (!want) return;
	mirror.uProjection = uProjection;
	mirror.uModelView = uModelView;
	mirror.uUvScale = uUvScale;
	mirror.quad = linearAlloc(6 * sizeof *mirror.quad);
	if (mirror.quad && C3D_TexInitVRAM(&mirror.texture, 128, 32, GPU_RGBA8)) {
		C3D_TexSetFilter(&mirror.texture, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&mirror.texture, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		mirror.target = C3D_RenderTargetCreateFromTex(&mirror.texture, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH16);
		if (!mirror.target) C3D_TexDelete(&mirror.texture);
	}
	if (!mirror.target) {
		camMirrorClose();
		diagLog("MIRROR unavailable: no memory for the target");
		return;
	}
	const float x0 = (400 - MIRROR_W) / 2, x1 = x0 + MIRROR_W, y1 = 240 - MIRROR_TOP, y0 = y1 - MIRROR_H;
	/* u runs right to left: the world is drawn the right way round into the texture and shown reversed. */
	const MirrorVertex corner[4] = {
		{x0, y0, 0.5f, 1, 0, {255, 255, 255, 255}}, {x1, y0, 0.5f, 0, 0, {255, 255, 255, 255}},
		{x1, y1, 0.5f, 0, 1, {255, 255, 255, 255}}, {x0, y1, 0.5f, 1, 1, {255, 255, 255, 255}},
	};
	static const u8 order[6] = {0, 1, 2, 0, 2, 3};
	for (unsigned i = 0; i < 6; i++) mirror.quad[i] = corner[order[i]];
	GSPGPU_FlushDataCache(mirror.quad, 6 * sizeof *mirror.quad);
	diagLog("MIRROR on target=128x32 screen=%dx%d top=%d", MIRROR_W, MIRROR_H, MIRROR_TOP);
}

void camMirrorPrepare(CamMirrorView *out, const CamObj *cam, float drop)
{
	float e[3], a[3];
	camRaceMirrorPose(cam, drop, e, a);
	out->eye = FVec3_New(e[0], e[1], e[2]);
	out->at = FVec3_New(a[0], a[1], a[2]);
	out->eye.w = out->at.w = 1.0f;
	Mtx_LookAt(&out->view, out->eye, out->at, FVec3_New(0.0f, 1.0f, 0.0f), false);
	const float fov = 2.0f * atanf(CAM_MIRROR_TAN_Y);
	Mtx_Persp(&out->lens, fov, CAM_MIRROR_ASPECT, 0.5f, 900.0f, false);
	Mtx_Persp(&out->sky, fov, CAM_MIRROR_ASPECT, 0.5f, 10000.0f, false);
}

void camMirrorDraw(const CamMirrorView *cam, u32 clearColour, bool flushRanges, CamMirrorWorld world, void *user)
{
	mirror.drawn = false;
	if (!mirror.target || !cam) return;
	C3D_RenderTargetClear(mirror.target, C3D_CLEAR_ALL, clearColour, 0);
	if (!C3D_FrameDrawOn(mirror.target)) return;
	world(&cam->view, &cam->lens, &cam->sky, cam->eye, user);
	/* The picture is sampled later in this frame. */
	C3D_FrameSplit(flushRanges ? GX_CMDLIST_FLUSH : 0);
	mirror.drawn = true;
	if (!mirror.logged) {
		mirror.logged = true;
		diagLog("MIRROR drawn eye=(%.2f,%.2f,%.2f) target=(%.2f,%.2f,%.2f)",
		        cam->eye.x, cam->eye.y, cam->eye.z, cam->at.x, cam->at.y, cam->at.z);
	}
}

void camMirrorDepthClear(bool flushRanges)
{
	if (!mirror.target) return;
	C3D_FrameSplit(flushRanges ? GX_CMDLIST_FLUSH : 0);
	C3D_RenderTargetClear(mirror.target, C3D_CLEAR_DEPTH, 0, 0);
	C3D_FrameDrawOn(mirror.target);
}

void camMirrorShow(void)
{
	if (!mirror.drawn) return;
	C3D_Mtx screen, identity;
	Mtx_OrthoTilt(&screen, 0.0f, 400.0f, 0.0f, 240.0f, 0.0f, 1.0f, true);
	Mtx_Identity(&identity);
	renderSetProjection(mirror.uProjection, &screen);
	renderSetModelView(mirror.uModelView, &identity);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, mirror.uUvScale, 1.0f, 1.0f, 1.0f, 1.0f);
	C3D_BufInfo buffers;
	BufInfo_Init(&buffers);
	BufInfo_Add(&buffers, mirror.quad, sizeof *mirror.quad, 3, 0x210);
	C3D_SetBufInfo(&buffers);
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
	C3D_TexBind(0, &mirror.texture);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, mirror.uUvScale, 1.0f / 64, 1.0f / 64, 1.0f / 64, 1.0f / 64);
}
#endif
