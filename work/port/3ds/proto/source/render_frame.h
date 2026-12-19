#ifndef MSR_RENDER_FRAME_H
#define MSR_RENDER_FRAME_H
/* The race frame on the top screen: GPU context, render target, shader, projections, command-list cache tracking and
 * the order of the passes (rear mirror into its texture; sky, course or city, player car, opponents, world effects,
 * city transparency, road decals, the mirror picture; then the caller's citro2d work). It draws a frame from one
 * RenderFrame description; render_city and render_car own what is drawn, camera_3ds the mirror target and
 * effects_world the world effects.
 *
 * Per frame: renderFramePrepare, renderFrameBegin, renderFrameLastTimes, renderFrameDraw, [citro2d dashboard then
 * renderFrameAfterCitro2d], renderFrameEnd.
 *
 * World data are the original's right-handed coordinates, and the original draws screen right = forward x up. Every
 * view and projection is therefore right-handed (last argument false); true draws the world mirrored. Culled passes
 * keep counter-clockwise faces (GPU_CULL_BACK_CCW), the source's CW cull. Checked by host/mirror_check.py.
 *
 * Wide mode is off by default. Settings can override sdmc:/3ds/msr3ds/wide.txt ('1' for 800x240) until exit. The
 * screen is the same size, so fields of view, culling, the mirror's place and the 400x240 overlay coordinates do not
 * change; only the horizontal sample count does (twice the pixels to fill and 750 KiB more video memory). The menus
 * stay 400x240. Checked by host/wide_check.py; not seen on a console. */
#include "camera.h"
#include "render_car.h"
#include "render_load.h"
#include "render_pace.h"
#include "render_state.h"
#include "vehicle_groundprobe.h"

/* Original main-view near plane: 0.1f (0x3dcccccd, fn/8c01cc20.c:651 & fn/8c092b26.c). The top render target
 * uses 24-bit depth (GPU_RB_DEPTH24_STENCIL8); the rear mirror uses 16-bit depth and keeps 0.5f in camera_3ds.c. */
#define RENDER_NEAR 0.1f
#define RENDER_FAR 900.0f
/* With the original's city selection (render_city.h) the far plane reaches past all city leaves (up to 2,463 m,
 * E13 section 2) and all 18 areas' Horizon models (up to 8,208 m in FINANCIAL / 8,088 m in PACIFIC). Without it,
 * RENDER_FAR also limits what is submitted. */
#define RENDER_SELECT_FAR 10000.0f

/* render_exp.txt: the switches (render_state.h) and the perf-lab request. */
typedef struct {
	RenderExp exp;
	bool lab;
	unsigned labTicks;
	char path[160];          /* the file read; empty: there is none */
	bool paceSet, noblend;   /* "pace=off|30|60|auto", "noblend" */
	bool noworker;           /* "noworker": the renderer's jobs stay on the main thread (render_worker.h) */
	bool novram;             /* "novram": textures stay in main memory (render_vram.h) */
	bool select;             /* "select": the original's city visibility and draw distance (render_city.h) */
	bool latesync;          /* "latesync": C3D_FrameBegin(0), the vblank wait just before C3D_FrameEnd; counts real missed vblanks. Default off: only a console A/B can judge it */
	bool noselect;           /* "noselect": no selection even when the pack has the Horizon (the console A/B) */
	PaceMode pace;
} RenderExpFile;

/* One frame, filled by raceSession. */
typedef struct {
	C3D_FVec eye, at, up;    /* camera; up has w = 0 */
	bool drawScene;          /* false: the QA vehicle-only view while driving */
	bool inspectCity;        /* city inspection camera: no cars, no course */
	bool cityDriving;        /* false: the built-in course is drawn */
	bool carReady;           /* the car mesh is loaded */
	bool vehicleView;        /* qa_vehicle_view.txt */
	bool checkWheels;        /* render tests compare the wheel matrices */
	bool dashboard;          /* the caller draws with citro2d in this frame */
	unsigned nightLift;      /* 0 original, 1 or 2 for the LCD. Applied to RGB only. */
	int cityCutoutRef;       /* the scene's punch-through reference, -1 for the default */
	RenderExp exp;
	RenderCars cars;
	bool hideOwnCar;         /* attached views: the player's own car is prepared but not drawn */
	/* The city selection (render_city.h): a camera that is none of the original's, and a trackside one. */
	bool freeCamera, tvCamera;
	const CamObj *mirror;    /* the rear-mirror camera of this frame, NULL: none */
	/* World effects (effects_world.h): what the road decals are laid from. */
	const VehicleGroundGrid *ground;
	const VehicleSim *simPlayer;      /* NULL without the vehicle simulation */
	const RaceCars *simOpponents;     /* NULL without opponents */
	float posedHalfX, posedHalfZ;     /* QA campose posed car hull half-extents (stj27_grid_v2 shadow) */
	float drawDrop;          /* height of the simulation above the drawn world (mirror camera, decals) */
	int fogLevel;            /* the event's Fog 0..2 */
} RenderFrame;

/* Session counters, for the end-of-session reports. */
typedef struct {
	unsigned cacheCommandFrames, cacheHeapFrames;
	bool cacheRangesReady;
	float commandBufferPeak;
} FrameStats;

static inline bool renderFrameShowsCars(const RenderFrame *frame)
{
	return !frame->inspectCity && frame->carReady && !frame->exp.opaqueonly;
}

void renderFrameReset(void);
bool renderFrameWantsWide(void);
bool renderFrameWideSupported(void);
/* C3D_Init and the top-screen target. */
bool renderFrameOpenGpu(const char **error);
bool renderFrameLoadShader(const char **error);
/* Projections (camera_3ds.h), the rear-mirror target and the base state of the race. */
void renderFrameSetup(bool mirrorAllowed);
/* Reads packPath, else sdPath. Without either file everything is off. */
void renderExpLoad(RenderExpFile *out,const char *packPath,const char *sdPath);
/* True when a render_exp.txt was read and it holds more than "hznofog", "nohorizon" or "skynodepth" (QA poses accept those alone: the Horizon's fog
 * is what the pose is asked to test, and the pose log names the switch). */
bool renderExpChangesScene(const RenderExpFile *f);
/* Presentation of one race (render_pace.h). measuring: render tests, perf lab and captures run unlocked.
 * render_exp.txt overrides, and on the host MSR_HOST_PACE overrides both. */
void renderFramePaceStart(bool measuring,const RenderExpFile *exp);
/* Duration represented by this pad sample. Ignore long gaps as for the simulation clock. */
unsigned renderFrameInputVblanks(void);
/* Frames come faster than ticks: draw between them (render_interp.h). */
bool renderFrameBlends(void);
/* Only the dashboard can hold. Touch, a page transition or a resume forces a refresh. */
bool renderFrameRefreshBottom(bool dirty);
/* The time the 30 Hz tick clock advances for the frame about to be built. Under a lock this is the number of vblanks
 * the last frame lasted, two to a tick as in the original, so that clock jitter cannot give 0 and 2 ticks in turn.
 * Without a lock, or for dt = 0, it is dt. */
float renderFrameStepTime(float dt,float tickStep);
/* The staged GPU bring-up test (gpuprobe.h) and its result prompt. */
RaceLoadStatus renderFrameGpuProbe(const char *markerPath,RaceLoadControl *load);
/* False once a cache write-back of a vertex or texture range has failed; loaders clear it. */
bool *renderFrameCacheRanges(void);

/* Perf lab: the far plane (0 = RENDER_FAR). Call renderFrameInvalidate too. */
void renderFrameSetFar(float farPlane);
/* The race lens changed (camera_3ds.h, flyby and trackside cameras): rebuild the race and sky projections. */
void renderFrameRelens(bool logIt);
/* QA camera sweep: vertical field of view of the race and sky projections. */
void renderFrameSetFov(float degrees);
/* QA camera pose: the same two projections from a vertical angle in radians and a width/height ratio of the tangents. */
void renderFrameSetLens(float fovY,float aspect);
/* QA only (qa_campose tiles=2x2): draw the next frames as tile 0..3 of an 800x480 picture, -1 = normal. A no-op in the console build. */
void renderFrameQaTile(int tile);
/* The next frame flushes the whole heap and rebuilds the visible lists (suspend, projection change). */
void renderFrameInvalidate(void);
/* This race's far plane; valid once the city is loaded. */
float renderFrameFar(void);
/* Free linear memory before loading the other cars. This pass reserves space
 * for the upcoming dashboard, map and effect textures. */
void renderFramePrimeTextures(const RenderExpFile *exp);
/* Finish the move after the targets and the dashboard exist, outside a frame. */
void renderFramePlaceTextures(const RenderExpFile *exp);

/* CPU work before the frame opens: camera matrix, car poses and lighting; the city's visibility and transparent order
 * start here on the worker (render_worker.h) and are waited for in renderFrameDraw. */
void renderFramePrepare(const RenderFrame *frame);
/* nonBlocking: the frame is only worth drawing if the GPU is free now. False: no frame this time. */
bool renderFrameBegin(const RenderFrame *frame,bool nonBlocking);
/* Last completed GPU and SDK processing times, or false and zeros.
 * commandMs is the same frame's recording time excluding waits, or -1 if unpaced or unavailable. */
bool renderFrameLastTimes(unsigned frameNo,float *queueMs,float *cpuMs,float *commandMs);
void renderFrameDraw(const RenderFrame *frame,RenderCarSubmit *submit);
C3D_RenderTarget *renderFrameTarget(void);
/* Flushes citro2d's batch and restores the state the 3D passes expect. */
void renderFrameAfterCitro2d(void);
void renderFrameEnd(void);
/* QA first-frame log of the prepared frame (see renderCarProbeFirstFrame). */
const char *renderFrameProbeFirstFrame(const RenderFrame *frame,fpos *origin,bool *posed);

FrameStats renderFrameStats(void);
bool renderFrameGpuOpen(void);
/* Drains the queue and ends Citro3D. Free the scene's buffers after this. */
void renderFrameCloseGpu(void);
void renderFrameFreeShader(void);

/* Opt-in test readback of a screen into a PPM file. */
bool captureFramebuffer(gfxScreen_t screen,const char *path);

#endif
