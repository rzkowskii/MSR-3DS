/* render_frame.c: see render_frame.h. */
#ifdef __3DS__
#include "render_vram.h"
#include "render_lens.h"
#include "render_frame.h"
#include "handheld.h"
#include "camera_3ds.h"
#include "camera_race.h"
#include "car_pose.h"
#include "effects_world.h"
#include "effects_draw.h"
#include "fog_race.h"
#include "gpuprobe.h"
#include "idle_shader.h"
#include "render_city.h"
#include "render_course.h"
#include "render_exp.h"
#include "render_interp.h"
#include "render_worker.h"
#include "vshader_shbin.h"
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLEAR_COLOR 0x86B6D0FF
/* World-space 1.5x Sky dome reaches 2250 m from origin (4478 m from WESTMINSTER's far edge); 10000 m never clips. */
#define SKY_FAR 10000.0f
#define WIDE_FILE "sdmc:/3ds/msr3ds/wide.txt"

#define DISPLAY_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static C3D_RenderTarget *target;
static DVLB_s *vshader_dvlb;
static shaderProgram_s program;
static bool gpuReady, shaderReady;
static RenderState rs;
static C3D_Mtx skyProjection, horizonProjection;
#ifndef QA_TILE_SIGN_H
#define QA_TILE_SIGN_H 1.0f   /* chosen on the host by the stitch test: which clip sign is the right half */
#define QA_TILE_SIGN_V 1.0f
#endif
static float activeFar = RENDER_FAR;
static C3D_FVec opponentPlanes[DRAW_CLIP_PLANES];
/* Command-list-only submission is safe while every CPU-written range was written back by hand. */
static bool cacheRangesReady, needsHeapFlush;
static FrameStats stats;
/* The prepared frame. */
static C3D_Mtx view;
static float eyeScale;
static bool tryCommandListOnly, commandListOnly, scissored;
static bool wide;                        /* this race's target is 800x240 */
static float effectsHalfW = 400.0f;      /* D14 5:3 canvas half-width (800/2) for effects focalX; 320 for 4:3 qa_campose */
/* Presentation (render_pace.h). The cost of a frame is the CPU time outside FrameBegin and FrameEnd, which wait, or
 * the GPU's time for it, whichever is larger. */
static RenderPace pace;
static DashPace dashPace;
static unsigned dashPeriod;
static bool paceNoBlend;
static u32 openVblank;
static unsigned lastVblanks;
static u64 openTick, closedTick;
static bool lateSync, lateHeld;   /* "latesync": the vblank wait moves to just before C3D_FrameEnd (render_exp.txt) */
static float drawCpuMs;
/* Host P14 probe state (inert on the console, where getenv is NULL). */
static struct {
	unsigned frames, latSamples;
	int prevFlyShot, prevDx;
	bool prevFreeCam, prevTvCam, edgePending, edgeTickSeen;
	u32 edgeScanVb, edgeTickVb;
	float prevWheelSteer, edgeBaseSteer;
} p14Probe;
/* Queue the rear view first. After its ticket the main thread can draw it while the worker
 * owns the main camera lists. Only the main thread writes either GPU buffer. */
static CamMirrorView rear;
static bool rearShown;
static unsigned rearTicket;

static void selectMirror(void *unused)
{
	(void)unused;
	renderCityPrepareMirror(&rear.view,&rear.lens,rear.eye);
}

static struct { C3D_Mtx projection, view; C3D_FVec eye, at; float eyeScale; bool drawScene, twoSided, frontOrder; CityViewer who; } selection;
static unsigned selectionTicket;
static const char *workerNote;   /* logged with the first frame */

static void selectCity(void *unused)
{
	(void)unused;
	renderCityPrepare(&selection.projection,&selection.view,selection.eye,selection.at,selection.eyeScale,
	                  selection.drawScene,selection.twoSided,selection.frontOrder,&selection.who);
}

static float tickMs(u64 ticks)
{
	return (float)((double)ticks*1000.0/SYSCLOCK_ARM11);
}

void renderFramePaceStart(bool measuring,const RenderExpFile *exp)
{
	bool newModel=false;
	if (R_FAILED(APT_CheckNew3DS(&newModel))) newModel=false;
	PaceMode mode=paceDefault(measuring,newModel);
	if (exp->paceSet) mode=exp->pace;
	const char *host=getenv("MSR_HOST_PACE");   /* host harness; the console has no environment */
	if (host && *host) paceParse(host,&mode);
	paceInit(&pace,mode);
	dashPace=(DashPace){0};
	dashPeriod=measuring || mode==PACE_OFF ? 0u : newModel ? 2u : 4u;
	lateSync=exp->latesync;
	lateHeld=false;
	paceNoBlend=exp->noblend;
	openVblank=C3D_FrameCounter(0);
	lastVblanks=0;
	closedTick=0;
	memset(&p14Probe,0,sizeof p14Probe);
	p14Probe.prevFlyShot=-1;
	const bool second=!exp->noworker && renderWorkerStart();
	workerNote=second ? "core2" : exp->noworker ? "main (render_exp.txt noworker)" : "main (no second core)";
	if (mode!=PACE_OFF)
		diagLog("PACE start mode=%s interval=%u blend=%u model=%s bottom_vblanks=%u",
		        paceName(mode),pace.interval,(unsigned)!paceNoBlend,newModel ? "new" : "original",paceDashPeriod(dashPeriod,pace.interval));
}

bool renderFrameRefreshBottom(bool dirty)
{
	return paceDashboard(&dashPace,C3D_FrameCounter(0),paceDashPeriod(dashPeriod,pace.interval),dirty);
}

unsigned renderFrameInputVblanks(void)
{
	if (pace.mode==PACE_OFF) return 1;
	/* First frame or resync after HOME: use the target interval. */
	return lastVblanks && lastVblanks<=6 ? lastVblanks : pace.interval;
}

bool renderFrameBlends(void)
{
	return paceBlends(&pace) && !paceNoBlend;
}

float renderFrameStepTime(float dt,float tickStep)
{
	if (pace.mode==PACE_OFF || !(dt>0.0f) || !lastVblanks || lastVblanks>6 || fabsf(tickStep*30.0f-1.0f)>0.01f) return dt;
	return tickStep*0.5f*(float)lastVblanks;
}

/* Hold the lock and count what the last frame lasted. Normally right after the frame opens; with "latesync" just
 * before C3D_FrameEnd, so that the wait is for the frame's own submit and vblanks missed while it was recorded count. */
static void paceHold(bool nonBlocking,float cost)
{
	/* The SDK's own sync has passed one vblank (SYNCDRAW); with latesync the wait is all here. */
	if (lateSync && !nonBlocking) C3D_FrameSync();   /* the vblank SYNCDRAW would have waited for at the open */
	if (pace.mode!=PACE_OFF)
		while (!nonBlocking && C3D_FrameCounter(0)-openVblank<pace.interval) C3D_FrameSync();
	const u32 now=C3D_FrameCounter(0);
	lastVblanks=now-openVblank;
	openVblank=now;
	diagPace(lastVblanks,pace.mode==PACE_OFF ? 0u : pace.interval,cost);
}

static float paceCost;
static bool paceNonBlocking;

/* After the frame is open: judge the last one. */
static void paceOpen(u64 asked,bool nonBlocking)
{
	float cost=0.0f;
	if (pace.mode!=PACE_OFF) {
		if (closedTick) {
			cost=fmaxf(tickMs(asked-closedTick)+drawCpuMs,C3D_GetDrawingTime());
			if (paceSample(&pace,cost))
				diagLog("PACE interval=%u ups=%u downs=%u work_ms=%.1f next_after=%u",
				        pace.interval,pace.ups,pace.downs,(double)cost,pace.need);
		}
		if (lateSync) openTick=svcGetSystemTick();
	}
	paceCost=cost;
	paceNonBlocking=nonBlocking;
	if (lateSync) {lateHeld=true;return;}
	paceHold(nonBlocking,cost);
	if (pace.mode!=PACE_OFF) openTick=svcGetSystemTick();   /* after the wait, as it always was */
}

void renderFrameReset(void)
{
	wide=false;
	effectsHalfW=400.0f;
	activeFar=RENDER_FAR;
	target=NULL;
	vshader_dvlb=NULL;
	gpuReady=shaderReady=false;
	cacheRangesReady=true;
	needsHeapFlush=true;
	stats=(FrameStats){0};
	tryCommandListOnly=commandListOnly=scissored=false;
	paceInit(&pace,PACE_OFF);
	paceNoBlend=false;
	lastVblanks=0;
	closedTick=0;
}

/* Keep wide.txt as the launch default, including older playtest setups. */
bool renderFrameWantsWide(void)
{
	const HandheldPrefs *prefs=handheldSession();
	if (prefs->screenSet) return prefs->wide;
	FILE *f=fopen(WIDE_FILE,"rb");
	if (!f) return false;
	const int first=fgetc(f);
	fclose(f);
	return first=='1';
}

/* libctru cannot select wide mode on an original 2DS. Fail closed if
 * the model service is unavailable, even after a menu selection. */
bool renderFrameWideSupported(void)
{
	u8 model=CFG_MODEL_2DS;
	if (R_SUCCEEDED(cfguInit())) {
		if (R_FAILED(CFGU_GetSystemModel(&model))) model=CFG_MODEL_2DS;
		cfguExit();
	}
	return model!=CFG_MODEL_2DS;
}

static bool wideRequested(void)
{
	if (!renderFrameWantsWide()) return false;
	if (renderFrameWideSupported()) return true;
	diagLog("RENDER WIDE refused: this console is an Old 2DS, or its model cannot be read");
	return false;
}

/* Switched as late as possible, so that nothing drawn 400 wide before the first frame is shown as wide. */
static void wideShow(void)
{
	if (wide && !gfxIsWide()) gfxSetWide(true);
}

bool renderFrameOpenGpu(const char **error)
{
	/* AZ: 4x the default 256 KiB. WESTMINSTER_25 (563 city batches, 4898 transparent draws) overflowed the default
	 * buffer on the first race frame (GPUCMD_Add svcBreak). The buffer is linear memory (~7 MB free after load). */
	gpuReady = C3D_Init(C3D_DEFAULT_CMDBUF_SIZE*4);
	if (!gpuReady) {
		*error = "Could not initialize Citro3D";
		return false;
	}
	if (!idleShaderPrepare()) {
		*error = "Could not prepare the graphics context for scene transitions";
		return false;
	}

	/* Wide mode doubles the samples across the same screen, so the projections stay as they are. */
	wide = wideRequested();
	if (wide) {
		target = C3D_RenderTargetCreate(240, 800, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
		wide = target != NULL;
		diagLog(wide ? "RENDER WIDE on target=800x240" : "RENDER WIDE unavailable: no video memory for the target");
	}
	if (!wide) target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	if (!target) {
		*error = "Could not allocate a render target";
		return false;
	}
	C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
	return true;
}

bool renderFrameLoadShader(const char **error)
{
	vshader_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
	if (!vshader_dvlb || !vshader_dvlb->numDVLE) {
		*error = "Could not parse the vertex shader";
		return false;
	}
	shaderReady = R_SUCCEEDED(shaderProgramInit(&program));
	if (!shaderReady || R_FAILED(shaderProgramSetVsh(&program, &vshader_dvlb->DVLE[0]))) {
		*error = "Could not initialize the vertex shader";
		return false;
	}
	rs.locProjection = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
	rs.locModelView  = shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
	rs.locUvScale = shaderInstanceGetUniformLocation(program.vertexShader,"uvScale");
	if (rs.locProjection < 0 || rs.locModelView < 0 || rs.locUvScale<0) {
		*error = "Could not find the vertex shader uniforms";
		return false;
	}
	diagMark("load-first-race-shader-bind");
	C3D_BindProgram(&program);
	diagMark("load-race-vertex-attributes");

	AttrInfo_Init(&rs.attrs);
	if (AttrInfo_AddLoader(&rs.attrs, 0, GPU_FLOAT, 3) < 0 ||
	    AttrInfo_AddLoader(&rs.attrs, 1, GPU_SHORT, 2) < 0 ||
	    AttrInfo_AddLoader(&rs.attrs, 2, GPU_UNSIGNED_BYTE, 4) < 0) {
		*error = "Could not register the vertex attributes";
		return false;
	}
	C3D_SetAttrInfo(&rs.attrs);
	return true;
}

float renderFrameFar(void)
{
	return renderCitySelects() ? RENDER_SELECT_FAR : RENDER_FAR;
}

void renderFrameSetup(bool mirrorAllowed)
{
	effectsHalfW=400.0f;
	activeFar=renderFrameFar();
	camRaceProjection(&rs.projection,RENDER_NEAR,renderFrameFar(),true);
	camMirrorOpen(mirrorAllowed,rs.locProjection,rs.locModelView,rs.locUvScale);
	camRaceProjection(&skyProjection,RENDER_NEAR,SKY_FAR,false);
	camRaceProjection(&horizonProjection,1.0f,RENDER_SELECT_FAR,false);
	makeDrawClipPlanes(opponentPlanes,&rs.projection);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}

bool renderExpChangesScene(const RenderExpFile *f)
{
	if (!f->path[0]) return false;
	return f->exp.nocull || f->exp.notex || f->exp.notransp || f->exp.opaqueonly || f->exp.scissor2 || f->exp.frontorder ||
	       f->exp.far>0 || f->lab || f->noblend || f->noworker || f->novram || f->latesync || f->select || f->noselect ||
	       f->paceSet || !(f->exp.hznofog || f->exp.nohorizon || f->exp.skynodepth);
}

void renderExpLoad(RenderExpFile *out,const char *packPath,const char *sdPath)
{
	*out=(RenderExpFile){.labTicks=RENDER_EXP_TICKS_DEFAULT};
	const char *expPaths[2]={packPath,sdPath};
	FILE *expFile=NULL;
	for (int i=0;i<2 && !expFile;i++) {
		expFile=fopen(expPaths[i],"rb");
		if (expFile) snprintf(out->path,sizeof out->path,"%s",expPaths[i]);
	}
	if (expFile) {
		RenderExpWords w;
		renderExpParseFile(&w,expFile);
		fclose(expFile);
		out->exp.nocull=w.nocull;
		out->exp.notex=w.notex;
		out->exp.notransp=w.notransp;
		out->exp.opaqueonly=w.opaqueonly;
		out->exp.scissor2=w.scissor2;
		out->exp.frontorder=w.frontorder;
		out->exp.hznofog=w.hznofog;
		out->exp.nohorizon=w.nohorizon;
		out->exp.skynodepth=w.skynodepth;
		out->exp.far=w.far;
		out->lab=w.lab;
		out->noblend=w.noblend;
		out->noworker=w.noworker;
		out->novram=w.novram;
		out->latesync=w.latesync;
		out->select=w.select;
		out->noselect=w.noselect;
		out->paceSet=w.paceSet;
		out->pace=w.pace;
		out->labTicks=w.labTicks;
		diagLog("RENDER EXPERIMENT nocull=%u notex=%u (render_exp.txt)",(unsigned)out->exp.nocull,(unsigned)out->exp.notex);
		if (out->exp.frontorder) diagLog("RENDER EXPERIMENT frontorder=1");
		if (out->exp.hznofog) diagLog("RENDER EXPERIMENT hznofog=1 (Horizon drawn without table fog; QA only)");
		if (out->exp.nohorizon) diagLog("RENDER EXPERIMENT nohorizon=1 (Horizon not drawn; QA only)");
		if (out->exp.skynodepth) diagLog("RENDER EXPERIMENT skynodepth=1 (Sky writes no depth, the old behaviour; QA only)");
		if (out->select || out->noselect || out->latesync)
			diagLog("RENDER EXPERIMENT select=%u noselect=%u latesync=%u",(unsigned)out->select,(unsigned)out->noselect,(unsigned)out->latesync);
		if (out->exp.notransp || out->exp.opaqueonly || out->exp.scissor2 || out->exp.far>0 || out->lab)
			diagLog("RENDER EXPERIMENT notransp=%u opaqueonly=%u scissor2=%u far=%.0f lab=%u ticks=%u",(unsigned)out->exp.notransp,
			        (unsigned)out->exp.opaqueonly,(unsigned)out->exp.scissor2,(double)out->exp.far,(unsigned)out->lab,out->labTicks);
		if (w.unknown)
			diagLog("RENDER EXPERIMENT unknown_words=%u first=%s",w.unknown,w.firstUnknown);
	}
}

RaceLoadStatus renderFrameGpuProbe(const char *markerPath,RaceLoadControl *load)
{
	diagMark("load-gpu-probe");
	char probeMode[16]={0};
	FILE *probeFile=fopen(markerPath,"rb");
	if (probeFile) {if (!fgets(probeMode,sizeof probeMode,probeFile)) probeMode[0]=0;fclose(probeFile);}
	const GpuProbeEnv probeEnv={target,&rs.attrs,rs.locProjection,rs.locModelView,rs.locUvScale,CLEAR_COLOR,!strncmp(probeMode,"sabotage",8)?probeMode[8]-'0':-1};
	wideShow();
	bool probeOk=gpuProbeRun(&probeEnv);
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	bool probeWait=!strncmp(probeMode,"wait",4);   /* "wait" = hold the result on screen until START (hardware); anything else continues after 2 s */
	printf("GPU probe %s.%s\n",probeOk?"PASSED":"FAILED",probeWait?" Press START to continue.":"");
	diagBeginPhase("load-gpu-probe-prompt");
	for (unsigned f=0;probeWait || f<120;f++) {
		if (!aptMainLoop()) return RACE_LOAD_CANCELLED;
		hidScanInput();
		if (probeWait && (hidKeysDown() & KEY_START)) break;
		gspWaitForVBlank();
		diagProgress();
	}
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	consoleClear();
	/* Restore the state the renderer expects. */
	C3D_SetAttrInfo(&rs.attrs);C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	return RACE_LOAD_OK;
}

bool *renderFrameCacheRanges(void)
{
	return &cacheRangesReady;
}

void renderFrameSetFar(float farPlane)
{
	effectsHalfW=400.0f;
	activeFar=farPlane>0 ? farPlane : renderFrameFar();
	camRaceProjection(&rs.projection,RENDER_NEAR,activeFar,false);
	makeDrawClipPlanes(opponentPlanes,&rs.projection);
}

void renderFrameSetLens(float fovY,float aspect)
{
	effectsHalfW=aspect>1.35f ? 400.0f : 320.0f;
	activeFar=renderFrameFar();
	Mtx_PerspTilt(&rs.projection,fovY,aspect,RENDER_NEAR,activeFar,false);
	Mtx_PerspTilt(&skyProjection,fovY,aspect,RENDER_NEAR,SKY_FAR,false);
	Mtx_PerspTilt(&horizonProjection,fovY,aspect,1.0f,RENDER_SELECT_FAR,false);
}

#ifndef MSR_HW_BUILD
/* QA tiles (header tiles=2x2 of qa_campose): the picture is drawn four times, each time with the clip-space window of one
 * 400x240 quarter of an 800x480 picture. Applied to the copies the draw uploads (render + sky + horizon projections) AFTER
 * the game built them; the selection, culling and LOD already ran in renderFramePrepare on the full frustum. The window is
 * x' = 2x + sx*w, y' = 2y + sy*w on the tilted LCD axes: row 1 is the screen-horizontal axis, row 0 the vertical one. */
static int qaTile=-1;
static C3D_Mtx qaSaved[3];
void renderFrameQaTile(int tile) {qaTile=tile;}
static void qaTileApply(C3D_Mtx *m,int tile)
{
	const float sh=(tile&1) ? QA_TILE_SIGN_H : -QA_TILE_SIGN_H;   /* t1,t3: right half (host/tiles_check.py fixes the signs) */
	const float sv=(tile&2) ? QA_TILE_SIGN_V : -QA_TILE_SIGN_V;   /* t2,t3: bottom half */
	const C3D_FVec w=m->r[3];
	m->r[1]=FVec4_New(2.0f*m->r[1].x+sh*w.x,2.0f*m->r[1].y+sh*w.y,2.0f*m->r[1].z+sh*w.z,2.0f*m->r[1].w+sh*w.w);
	m->r[0]=FVec4_New(2.0f*m->r[0].x+sv*w.x,2.0f*m->r[0].y+sv*w.y,2.0f*m->r[0].z+sv*w.z,2.0f*m->r[0].w+sv*w.w);
}
#else
void renderFrameQaTile(int tile) {(void)tile;}
#endif

void renderFrameRelens(bool logIt)
{
	effectsHalfW=400.0f;
	activeFar=renderFrameFar();
	camRaceProjection(&rs.projection,RENDER_NEAR,activeFar,logIt);
	camRaceProjection(&skyProjection,RENDER_NEAR,SKY_FAR,false);
	camRaceProjection(&horizonProjection,1.0f,RENDER_SELECT_FAR,false);
	makeDrawClipPlanes(opponentPlanes,&rs.projection);
	renderWorkerWait(selectionTicket);
	renderCityInvalidate();   /* the visible lists; the heap is unchanged */
}

void renderFrameSetFov(float degrees)
{
	renderFrameSetLens(C3D_AngleFromDegrees(degrees),C3D_AspectRatioTop);
	effectsHalfW=400.0f;
}

void renderFramePrimeTextures(const RenderExpFile *exp)
{
	if (exp->novram) return;
	/* The main and mirror targets already exist. Leave two MiB, including
	 * the 300 KiB lower screen, the 256 KiB route target and space for
	 * weather and headlight textures. The second pass reuses these moves. */
	renderVramReserve(2u<<20);
	renderCityPlaceSky();
	renderCarPlaceVram();
	renderCityPlaceTextures();
	renderVramReserve(0);
	diagLog("RENDER VRAM early linear_free=%lu vram_free=%lu",(unsigned long)linearSpaceFree(),
	        (unsigned long)vramSpaceFree());
}

/* Sky, player, small high-coverage effects and the city by rank, while video memory lasts. */
void renderFramePlaceTextures(const RenderExpFile *exp)
{
	if (exp->novram) return;
	renderCityPlaceSky();
	renderCarPlaceVram();
	effectsWorldPlaceVram();
	renderCityPlaceTextures();
	renderVramLog();
	renderCarPrepareRear();
}

void renderFrameInvalidate(void)
{
	renderVramRestore();
	needsHeapFlush=true;
	renderWorkerWait(selectionTicket);
	renderCityInvalidate();
}

void renderFramePrepare(const RenderFrame *frame)
{
	if (workerNote) diagLog("RENDER worker=%s",workerNote);
	workerNote=NULL;
	Mtx_LookAt(&view, frame->eye, frame->at, frame->up, false);

	eyeScale=positionScale((fpos){frame->eye.x,frame->eye.y,frame->eye.z});
	selection.projection=rs.projection;
	selection.view=view;
	selection.eye=frame->eye;
	selection.at=frame->at;
	selection.eyeScale=eyeScale;
	selection.drawScene=frame->drawScene;
	selection.twoSided=frame->exp.nocull;
	selection.who=(CityViewer){.freeCamera=frame->freeCamera || frame->inspectCity,.tv=frame->tvCamera,.flyby=frame->freeCamera,
	    .farScale=frame->mirror ? camMirrorBiasScale(camMirrorLowDetail(), 1 + (int)frame->cars.opponentCount) : 1.0f,
	    .car={frame->cars.player.x,frame->cars.player.drawY+frame->drawDrop,frame->cars.player.z}};
	selection.frontOrder=frame->exp.frontorder;
	rearShown=frame->drawScene && !frame->inspectCity && frame->mirror && camMirrorOn();
	if (rearShown) {
		camMirrorPrepare(&rear,frame->mirror,frame->drawDrop);
		rearTicket=renderWorkerRun(selectMirror,NULL);
	}
	selectionTicket=renderWorkerRun(selectCity,NULL);
	renderCarPrepare(&frame->cars,renderFrameShowsCars(frame),&view,frame->eye,eyeScale,opponentPlanes);
}

bool renderFrameBegin(const RenderFrame *frame,bool nonBlocking)
{
	diagStage(DIAG_STAGE_PREP);
	diagMark("frame-begin");
	const u64 asked=pace.mode!=PACE_OFF ? svcGetSystemTick() : 0;
	const bool frameOpened=C3D_FrameBegin(nonBlocking ? C3D_FRAME_NONBLOCK : lateSync ? 0 : C3D_FRAME_SYNCDRAW);
	if (frameOpened) paceOpen(asked,nonBlocking);
	diagStage(DIAG_STAGE_BEGIN_WAIT);
	if (!frameOpened) {
		renderWorkerWait(selectionTicket);   /* nothing is drawn: the lists go back to the main thread now */
		diagFrameBeginFailed();
		return false;
	}
	wideShow();
	renderCarCountFrame();
	return true;
}

bool renderFrameLastTimes(unsigned frameNo,float *queueMs,float *cpuMs,float *commandMs)
{
	const bool priorFrameSample=frameNo && !needsHeapFlush;
	*queueMs=priorFrameSample ? C3D_GetDrawingTime() : 0.0f;
	*cpuMs=priorFrameSample ? C3D_GetProcessingTime() : 0.0f;
	/* Read before FrameEnd overwrites drawCpuMs, also in late-sync mode.
	 * The SDK processing counter can include waits. Never add it to GPU time. */
	*commandMs=priorFrameSample && pace.mode!=PACE_OFF && closedTick ? drawCpuMs : -1.0f;
	return priorFrameSample;
}

/* Lift dark material detail without another draw or an extra colour buffer.
 * For x in [0,1], y = floor + (k-floor)*x, output = y*(2-y)/(k*(2-k)).
 * A small offset before the 8-bit multiply keeps deep road shadows above
 * the LCD black level. Stage 4 normalises white. Leave alpha untouched.
 * In 8-bit units the two settings use floor/gain 6/166 and 10/217.
 * The wider input range keeps more dark paint and paving tones distinct.
 * Stages 0 and 1 belong to the existing material and sky/vehicle passes. */
static void nightCurve(unsigned level)
{
	C3D_TexEnv *scale=C3D_GetTexEnv(2), *curve=C3D_GetTexEnv(3), *finish=C3D_GetTexEnv(4);
	C3D_TexEnvInit(scale);
	C3D_TexEnvInit(curve);
	C3D_TexEnvInit(finish);
	if (!level) return;
	C3D_TexEnvSrc(scale,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_CONSTANT);
	C3D_TexEnvOpRgb(scale,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);
	C3D_TexEnvColor(scale,level==1 ? 0x06a6a6a6u : 0x0ad9d9d9u);
	C3D_TexEnvFunc(scale,C3D_RGB,GPU_MULTIPLY_ADD);
	C3D_TexEnvSrc(curve,C3D_RGB,GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS);
	C3D_TexEnvOpRgb(curve,GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR);
	C3D_TexEnvFunc(curve,C3D_RGB,GPU_MULTIPLY_ADD);
	C3D_TexEnvSrc(finish,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_PREVIOUS);
	C3D_TexEnvColor(finish,level==1 ? 0x1e1e1eu : 0x030303u);
	C3D_TexEnvFunc(finish,C3D_RGB,GPU_MULTIPLY_ADD);
}

/* Rear-mirror pass, called by camera_3ds.c with its own camera: sky, opaque city and opponents.
 * Transparent city surfaces are not drawn in the mirror yet. */
static void drawMirrorWorld(const C3D_Mtx *mirrorView,const C3D_Mtx *lens,const C3D_Mtx *skyLens,C3D_FVec eye,void *user)
{
	const RenderFrame *frame=user;
	/* Read only load-time city flags here: core 2 may still be writing visibleOpaque* in renderCityPrepare. */
	const bool cityReady=renderCityReady(), cityFogged=renderCityFogged();
	const float mirrorFar=fogRaceFarClip()*0.4f;   /* 0x8c01d292: [0x8c109ffc] = 0.4 */
	if (frame->nightLift) nightCurve(frame->nightLift);
	renderCityBindMirrorFog(true);
	renderCityDrawMirror(&rs,mirrorView,lens,skyLens,!frame->exp.skynodepth,commandListOnly);
	if (frame->nightLift) nightCurve(0);
	renderCarDrawMirror(&rs,mirrorView,lens,&frame->cars,eye,frame->fogLevel,frame->exp.nocull,cityFogged,mirrorFar,
	                    &commandListOnly);
	if (cityReady && frame->cityDriving) {
		C3D_SetAttrInfo(&rs.attrs);
		effectsWorldDrawMirror(mirrorView,rs.locModelView,rs.locUvScale,eye,frame->drawDrop,frame->ground,
		                       frame->simPlayer,frame->simOpponents,frame->fogLevel,renderFrameFar(),cityFogged);
	}
	renderCityBindMirrorFog(false);
}

/* Host harness only (no environment on the console): one line per drawn race frame for host/pacing_check.py
 * (MSR_HOST_INTERPLOG) and host/p14_interp_check.py (MSR_HOST_P14LOG). */
static void probeFrame(const RenderFrame *frame)
{
	static int on=-1, p14On=-1;
	static unsigned drawn;
	if (on<0) on=getenv("MSR_HOST_INTERPLOG")!=NULL;
	if (p14On<0) p14On=getenv("MSR_HOST_P14LOG")!=NULL;
	if (!on && !p14On) return;
	float tick[3];
	const unsigned ticks=renderInterpTicks(tick);
	if (on) {
		fprintf(stderr,"INTERPPROBE frame=%u vblanks=%u ticks=%u tick=%.6f,%.6f,%.6f drawn=%.6f,%.6f,%.6f eye=%.6f,%.6f,%.6f\n",
		        ++drawn,lastVblanks,ticks,tick[0],tick[1],tick[2],frame->cars.player.x,frame->cars.player.y,
		        frame->cars.player.z,frame->eye.x,frame->eye.y,frame->eye.z);
	}
	if (!p14On) return;
	unsigned carCut=0, camCut=0;
	float blend=1.0f;
	renderInterpLastCuts(&carCut,&camCut,&blend);
	const int flyShot=camFlybyShot();
	if (p14Probe.frames==0) {
		carCut |= RENDER_INTERP_CUT_HOLD;
		camCut |= RENDER_INTERP_CUT_HOLD;
	} else if (flyShot!=p14Probe.prevFlyShot || frame->freeCamera!=p14Probe.prevFreeCam ||
	           frame->tvCamera!=p14Probe.prevTvCam) {
		camCut |= RENDER_INTERP_CUT_CAM_EXTERNAL;
	}
	circlePosition cpad={0,0};
	hidCircleRead(&cpad);
	const int dx=cpad.dx;
	float wheelSteer=frame->cars.player.steer;
	if (frame->cars.player.record)
		memcpy(&wheelSteer,frame->cars.player.record+CAR_POSE_WHEEL0+0x1c,sizeof wheelSteer);
	const float tickSteer=renderInterpTickSteer();
	const u32 presentVb=openVblank+1u;
	const bool liveDrive=!frame->freeCamera && !frame->tvCamera && frame->cars.player.record!=NULL && ticks>10u;
	if (liveDrive) {
		const bool newEdge=(abs(dx)>=80 && abs(p14Probe.prevDx)<=20) ||
		                   (abs(dx)>=80 && abs(p14Probe.prevDx)>=80 && ((dx>0)!=(p14Probe.prevDx>0)));
		if (newEdge) {
			p14Probe.edgePending=true;
			p14Probe.edgeTickSeen=false;
			p14Probe.edgeScanVb=openVblank;
			p14Probe.edgeTickVb=openVblank;
			p14Probe.edgeBaseSteer=p14Probe.prevWheelSteer;
		}
		if (p14Probe.edgePending && !p14Probe.edgeTickSeen && fabsf(tickSteer-p14Probe.edgeBaseSteer)>1e-4f) {
			p14Probe.edgeTickSeen=true;
			p14Probe.edgeTickVb=openVblank;
		}
		if (p14Probe.edgePending && fabsf(wheelSteer-p14Probe.edgeBaseSteer)>1e-4f) {
			p14Probe.latSamples++;
			const u32 tickToPic=p14Probe.edgeTickSeen ? (openVblank-p14Probe.edgeTickVb) : 0u;
			fprintf(stderr,"P14LAT sample=%u edge_vb=%lu tick_vb=%lu drawn_vb=%lu present_vb=%lu "
			        "scan_to_pic_vb=%lu tick_to_pic_vb=%lu pad_dx=%d wheel_delta=%.6f\n",
			        p14Probe.latSamples,(unsigned long)p14Probe.edgeScanVb,(unsigned long)p14Probe.edgeTickVb,
			        (unsigned long)openVblank,(unsigned long)presentVb,
			        (unsigned long)(presentVb-p14Probe.edgeScanVb),(unsigned long)tickToPic,
			        dx,(double)(wheelSteer-p14Probe.edgeBaseSteer));
			p14Probe.edgePending=false;
		}
	} else {
		p14Probe.edgePending=false;
		p14Probe.edgeTickSeen=false;
	}
	p14Probe.frames++;
	fprintf(stderr,"P14PROBE frame=%u vb=%lu dvb=%u ticks=%u blend=%.3f car_cut=%u cam_cut=%u flyby=%d tv=%d "
	        "car=%.6f,%.6f,%.6f eye=%.6f,%.6f,%.6f pad_dx=%d wheel_steer=%.6f\n",
	        p14Probe.frames,(unsigned long)openVblank,lastVblanks,ticks,(double)blend,carCut,camCut,
	        flyShot+1,(int)frame->tvCamera,
	        frame->cars.player.x,frame->cars.player.y,frame->cars.player.z,
	        frame->eye.x,frame->eye.y,frame->eye.z,dx,(double)wheelSteer);
	p14Probe.prevFlyShot=flyShot;
	p14Probe.prevFreeCam=frame->freeCamera;
	p14Probe.prevTvCam=frame->tvCamera;
	p14Probe.prevDx=dx;
	p14Probe.prevWheelSteer=wheelSteer;
}

void renderFrameDraw(const RenderFrame *frame,RenderCarSubmit *submit)
{
	probeFrame(frame);
#ifndef MSR_HW_BUILD
	if (qaTile>=0) {
		qaSaved[0]=rs.projection;qaSaved[1]=skyProjection;qaSaved[2]=horizonProjection;
		qaTileApply(&rs.projection,qaTile);qaTileApply(&skyProjection,qaTile);qaTileApply(&horizonProjection,qaTile);
	}
#endif
	const bool drawCars=renderFrameShowsCars(frame);
	const bool drawOwnCar=drawCars && !frame->hideOwnCar;
	const bool drawCourse=frame->drawScene && !frame->inspectCity && !frame->cityDriving;
	tryCommandListOnly=cacheRangesReady && !needsHeapFlush && !frame->dashboard;
	commandListOnly=tryCommandListOnly;
	scissored=frame->exp.scissor2;
	/* Into its own target, before the main one is drawn. Original PVR background clear plane is _DAT_8c4b1b14
	 * (active fog RGB in a race, 0 outside: 0x8c02a93e -> 0x8c02b1a2). */
	const u32 clearColor=frame->drawScene ? renderCityClearColor() : 0x000000ffu;
	if (rearShown) renderWorkerWait(rearTicket);
	camMirrorDraw(rearShown ? &rear : NULL,clearColor,commandListOnly,drawMirrorWorld,(void *)frame);
	C3D_RenderTargetClear(target, C3D_CLEAR_ALL, clearColor, 0);
	C3D_FrameDrawOn(target);
	renderCarLightOpponents();   /* after the mirror, which draws the opponents as last lit */
	if (scissored) C3D_SetScissor(GPU_SCISSOR_NORMAL,60,wide?200:100,180,wide?600:300);   /* top screen is 240x400 (wide: 800) in framebuffer order: centre half of each axis */
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs.locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	const unsigned lift=frame->drawScene ? frame->nightLift : 0;
	const bool horizonSharedDepth=frame->drawScene && renderCityHorizonReady() && activeFar>=RENDER_SELECT_FAR;
	if (frame->drawScene) {
		/* One line per change of the Sky draw mode (not per frame). */
		static int lastSkyMode=-1;
		const int mode=!renderCityHorizonReady() ? 0 : (frame->exp.skynodepth ? 1 : (horizonSharedDepth ? 2 : 3));
		if (mode!=lastSkyMode) {
			lastSkyMode=mode;
			diagLog("RENDER SKY mode=%s",mode==0 ? "no-depth (no Horizon)" : mode==1 ? "no-depth-first (skynodepth QA word: order of 225aef4b, Sky before everything, no depth)" :
			        mode==2 ? "depth-shared (city lens, after city opaque)" : "depth-fallback (Horizon lens, before depth clear)");
		}
	}
	if (frame->drawScene && (!horizonSharedDepth || frame->exp.skynodepth)) {
		/* skynodepth restores the order and lens of 225aef4b: Sky first on its own lens, no depth write, even when
		 * the Horizon is drawn on the shared depth later. Without the word the Sky is drawn here only on the fallback path. */
		const bool fallbackHorizon=renderCityHorizonReady() && !horizonSharedDepth;
		const bool oldOrder=frame->exp.skynodepth;
		renderCityDrawSky(&rs,(fallbackHorizon && !oldOrder) ? &horizonProjection : &skyProjection,
		                  frame->eye,frame->at,frame->up,fallbackHorizon && !oldOrder);
		if (fallbackHorizon) {
			/* Fallback when the main far plane is shorter than Horizon (night scenes without cells, noselect, far300..600):
			 * draw Sky and Horizon depth-tested together on the far lens, then flush and clear only depth before the city. */
			renderCityDrawHorizonFallback(&rs,&horizonProjection,&view,&frame->exp);
			C3D_FrameSplit(commandListOnly ? GX_CMDLIST_FLUSH : 0);
			C3D_RenderTargetClear(target,C3D_CLEAR_DEPTH,0,0);
			C3D_FrameDrawOn(target);
			if (scissored) C3D_SetScissor(GPU_SCISSOR_NORMAL,60,wide?200:100,180,wide?600:300);
		}
		diagSub(DIAG_SUB_SKY);
	}
	renderSetProjection(rs.locProjection, &rs.projection);

	setFlatEnv();
	renderSetModelView(rs.locModelView, &view);
	if (drawCourse) renderCourseDrawGround();

	/* The city lists are needed from here. */
	renderWorkerWait(selectionTicket);
	renderCityCountFrame(frame->drawScene);
	const CityInfo cityInfo=renderCityInfo();
	if (lift) nightCurve(lift);
	if (frame->drawScene) renderCityDrawOpaque(&frame->exp,frame->cityCutoutRef,commandListOnly);

	if (drawCourse) renderCourseDrawSign();
	diagSub(DIAG_SUB_CITY);
	if (horizonSharedDepth) {
		/* (skynodepth: the Sky was already drawn first, above.)
		 * Original 0x8c0764f0 -> 0x8c093bb4(0, Sky/Horizon): Sky writes depth in world space so Horizon faces
		 * beyond the 2250 m Sky dome are occluded behind Sky while closer Horizon faces draw in front.
		 * Drawing Sky after City Opaque also rejects city-covered Sky fragments in early-Z. */
		if (!frame->exp.skynodepth) {
			if (lift) nightCurve(0);
			renderCityDrawSky(&rs,&rs.projection,frame->eye,frame->at,frame->up,true);
			if (lift) nightCurve(lift);
		}
		renderCityDrawHorizonOpaque(&rs,&view,&frame->exp);
		diagSub(DIAG_SUB_SKY);
	}
	if (drawOwnCar) renderCarDrawPlayer(&rs,&frame->cars,frame->drawScene,frame->vehicleView,frame->checkWheels,
	                                    frame->exp.nocull,frame->drawScene && cityInfo.fogged,&commandListOnly,submit);
	diagSub(DIAG_SUB_CARS);
	renderCarDrawOpponents(&rs,frame->exp.nocull,frame->drawScene && cityInfo.fogged,&commandListOnly);
	/* A black texel must still add nothing in highlights, lights and smoke. */
	if (lift) nightCurve(0);
	if (frame->drawScene && cityInfo.ready) {
		C3D_SetAttrInfo(&rs.attrs);
		effectsWorldSetLens(effectsHalfW * fabsf(rs.projection.r[1].x), 240.0f * fabsf(rs.projection.r[0].y));
		effectsWorldDrawOpaque(&view,rs.locModelView,rs.locUvScale,frame->eye,renderFrameFar(),cityInfo.fogged);
	}
	if (horizonSharedDepth) renderCityDrawHorizonTransparent(&rs,&view,&frame->exp);
	if (frame->drawScene) renderCityDrawTransparent(&rs,&view,&frame->exp,commandListOnly);
	/* E129: glass and highlights test the completed scene depth. Their bias
	 * must never obscure geometry drawn later, especially lamps and flares. */
	renderCarDrawOpponentEffects(&rs,frame->eye,frame->fogLevel,frame->exp.nocull,&commandListOnly);
	if (frame->drawScene && drawOwnCar)
		renderCarDrawEffects(&rs,&frame->cars,frame->eye,frame->fogLevel,frame->tvCamera,frame->exp.nocull,&commandListOnly);
	if (frame->drawScene && !frame->inspectCity && frame->cityDriving) {
		C3D_SetAttrInfo(&rs.attrs);
		const EffectsPosedCar posed={frame->cars.player.record,frame->posedHalfX,frame->posedHalfZ};
		effectsWorldDrawDecals(&view,rs.locModelView,rs.locUvScale,frame->eye,frame->drawDrop,frame->ground,
		                       frame->simPlayer,frame->simOpponents,frame->simPlayer ? NULL : &posed,
		                       frame->hideOwnCar,frame->fogLevel);
	}
	/* FrameSplit queues the earlier commands. FrameEnd runs them all after
	 * writing back the linear heap, or just the command lists when the
	 * dynamic ranges have been made visible here. Both views are complete. */
	if (commandListOnly) {
		u32 bytes;
		const EffectVertex *fx=effectsDrawRange(&bytes);
		if (bytes) flushRenderRange(&commandListOnly,fx,bytes);
	}
	camMirrorShow();
	diagSub(DIAG_SUB_TRANSPARENT);
#ifndef MSR_HW_BUILD
	if (qaTile>=0) {rs.projection=qaSaved[0];skyProjection=qaSaved[1];horizonProjection=qaSaved[2];}
#endif
}

C3D_RenderTarget *renderFrameTarget(void)
{
	return target;
}

void renderFrameAfterCitro2d(void)
{
	/* citro2d changed the GPU state: flush its batch, then restore what the 3D path expects. */
	C2D_Flush();
	C3D_BindProgram(&program);
	C3D_SetAttrInfo(&rs.attrs);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	for (int stage=1;stage<6;stage++) C3D_TexEnvInit(C3D_GetTexEnv(stage));
}

void renderFrameEnd(void)
{
	diagSub(DIAG_SUB_DASH);
	if (commandListOnly && !flushBottomConsole()) commandListOnly=false;
	if (tryCommandListOnly && !commandListOnly) {
		cacheRangesReady=false;
		diagLog("GPU cache range unavailable; using heap flush for this race");
	}
	if (commandListOnly) stats.cacheCommandFrames++;
	else stats.cacheHeapFrames++;
	stats.commandBufferPeak=fmaxf(stats.commandBufferPeak,C3D_GetCmdBufUsage());
	if (scissored) C3D_SetScissor(GPU_SCISSOR_DISABLE,0,0,0,0);
	diagSub(DIAG_SUB_TAIL);
	diagStage(DIAG_STAGE_DRAW);
	diagMark("frame-submit");
	/* Citro2D owns private CPU-written geometry. In whole-heap mode the
	 * SDK flushes it and the skipped explicit ranges before running the queue. */
	if (pace.mode!=PACE_OFF) drawCpuMs=tickMs(svcGetSystemTick()-openTick);
	if (lateHeld) {lateHeld=false;paceHold(paceNonBlocking,paceCost);}
	C3D_FrameEnd(commandListOnly ? GX_CMDLIST_FLUSH : 0);
	if (pace.mode!=PACE_OFF) closedTick=svcGetSystemTick();
	diagStage(DIAG_STAGE_SUBMIT);
	needsHeapFlush=false;
}

const char *renderFrameProbeFirstFrame(const RenderFrame *frame,fpos *origin,bool *posed)
{
	return renderCarProbeFirstFrame(renderFrameShowsCars(frame),opponentPlanes,eyeScale,origin,posed);
}

FrameStats renderFrameStats(void)
{
	FrameStats out=stats;
	out.cacheRangesReady=cacheRangesReady;
	return out;
}

bool renderFrameGpuOpen(void)
{
	return gpuReady;
}

void renderFrameCloseGpu(void)
{
	if (renderWorkerJobs()) diagLog("RENDER worker jobs=%u",renderWorkerJobs());
	renderWorkerStop();   /* before the scene's buffers are freed */
	camMirrorClose();
	idleShaderBind();
	C3D_Fini();
	/* The queue is drained: the menus draw 400x240 again. */
	if (wide) gfxSetWide(false);
	wide=false;
	gpuReady=false;
}

void renderFrameFreeShader(void)
{
	if (shaderReady) shaderProgramFree(&program);
	shaderReady=false;
	if (vshader_dvlb) DVLB_Free(vshader_dvlb);
	vshader_dvlb=NULL;
}

/* Opt-in test readback, independent of macOS window-compositor captures.
 * The top back buffer may lag the current simulation by up to two frames. */
bool captureFramebuffer(gfxScreen_t screen,const char *path)
{
	GSPGPU_FramebufferFormat format=gfxGetScreenFormat(screen);
	if (format!=GSP_BGR8_OES && format!=GSP_RGB565_OES) return false;
	u16 columns=0;                       /* 400 or, in wide mode, 800 on top; 320 below */
	unsigned bpp=format==GSP_BGR8_OES ? 3 : 2;
	u8 *buffer=gfxGetFramebuffer(screen,GFX_LEFT,NULL,&columns);
	const unsigned width=columns;
	if (!buffer || !width || width>800) return false;
	if (screen==GFX_TOP) GSPGPU_InvalidateDataCache(buffer,width*240*bpp);
	FILE *f=fopen(path,"wb");
	if (!f) return false;
	bool ok=fprintf(f,"P6\n%u 240\n255\n",width)>0;
	u8 row[800*3];
	for (unsigned y=0;ok && y<240;y++) {
		for (unsigned x=0;x<width;x++) {
			const u8 *p=buffer+(x*240+239-y)*bpp;
			if (bpp==3) {row[x*3]=p[2];row[x*3+1]=p[1];row[x*3+2]=p[0];}
			else {
				u16 c=p[0]|((u16)p[1]<<8);
				unsigned r=c>>11,g=(c>>5)&63,b=c&31;
				row[x*3]=(r<<3)|(r>>2);row[x*3+1]=(g<<2)|(g>>4);row[x*3+2]=(b<<3)|(b>>2);
			}
		}
		ok=fwrite(row,3,width,f)==width;
	}
	if (fclose(f)) ok=false;
	return ok;
}
#endif
