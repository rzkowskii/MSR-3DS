#ifndef MSR_RENDER_CITY_H
#define MSR_RENDER_CITY_H
/* The city and the sky: meshes, materials, textures, fog, culling, the opaque pass and the sorted transparent pass.
 * Owns them for one race session.
 * Order in a session: renderCityReset, the load calls, renderCityBuildDrawLists, renderCitySetFog,
 * renderCityPrepareScratch, then per frame renderCityPrepare (before the frame opens), renderCityCountFrame and the
 * draws (sky, opaque, cars, transparent); renderCityFree after C3D_Fini. */
#include "render_state.h"
#include "render_assets.h"
#include "scene_fog.h"
#include "collision.h"

#define MAX_CITY_BATCHES 1024   /* AZ: was 512; the WESTMINSTER_25 sub-pack has 563 city materials (load failed whole, city untextured) */
_Static_assert(MAX_CITY_BATCHES - 1 <= UINT16_MAX, "city material indices fit in u16");

/* Session counters, for the end-of-session reports. */
typedef struct {
	unsigned long long opaqueDraws, opaqueCulled, opaqueCorners, opaqueCulledCorners, opaqueEdgeTrimmedCorners;
	unsigned long long opaqueAlphaUpdates;
	unsigned long long opaqueSubmissions, opaqueTextureBinds, transparentTextureBinds;
	size_t opaqueEdgeChunks;
	unsigned cityViewRebuiltFrames, cityViewReusedFrames, transparentIndexReusedFrames;
	/* Views gathered from the box tree (city_cells.h), views that fell back to whole materials, and the sums and peak
	 * of the gathered nodes and indices. */
	unsigned cellViews, cellFallbacks;
	unsigned orderViews;    /* "frontorder": views reordered, and the draws that left their place in mesh order */
	unsigned long long orderMoved;
	unsigned long long cellNodes, cellCorners, cellBackCorners, cellOutsideCorners;
	unsigned long long cellPlanned, cellWritten, mirrorPlanned, mirrorWritten;
	u32 cellPeakCorners;
	unsigned long long transparentDraws, transparentCulled, transparentSubmissions, transparentMaterialRuns, transparentIndexedFrames;
	unsigned transparentSortCalls, transparentAlreadyOrdered;
} CityStats;

/* What is loaded (and the corners of the last visible list), for logs and the HUD. */
typedef struct {
	u32 batches, corners, skyTriangles, transparentTriangles, visibleOpaqueCorners, visibleTransparentTriangles, visibleOpaqueDraws;
	bool explicitModes;      /* the material table states how each row blends */
	bool skyReady;
	bool ready;              /* there is a city mesh to draw */
	bool fogged;             /* the city fog table is bound */
} CityInfo;

void renderCityReset(void);
/* GRASS cheat hook (0x8c04c56e -> 0x8c04cf28(..., 1), E21): call before renderCityLoadMesh. */
void renderCitySetGrassCheat(bool on, bool night);
/* Loads the corner mesh and indexes it (IndexedMesh). path NULL: the pack has no city. table: the city's material
 * table, read here for its ranges only. cells: the city_cells.bin sidecar the manifest declares, or NULL; it is read
 * and checked by renderCityBuildDrawLists, and without a usable one the city is drawn material by material. wet: the event has rain, so the road colours are rewritten once
 * (effects_wet.h). *ready says whether there is a city to draw. */
RaceLoadStatus renderCityLoadMesh(const char *path,const char *table,const char *cells,bool wet,RaceLoadControl *load,
    bool *ready);
RaceLoadStatus renderCityLoadSkyMesh(const char *path,RaceLoadControl *load,const char **error);
RaceLoadStatus renderCityLoadSkyTexture(const char *path,bool *cacheRangesReady,RaceLoadControl *load,
    const char *expectedCrc,const char **error);
bool renderCityLoadMaterials(const char *assetRoot,const char *table,const char *archivePath,RaceLoadView *loadView,
    RaceLoadControl *load);
RaceLoadStatus renderCityBuildDrawLists(RaceLoadControl *load,const char **error);
/* Binds the city fog table for this near and far plane, when the scene has city fog. Also caches the
 * original PVR background plane clear colour (0x8c02a93e -> 0x8c02b1a2, sceneFog->rgb) and a matching
 * rear-mirror fog LUT for camera_3ds.c's (0.5, 900) lens. */
void renderCitySetFog(const SceneFog *sceneFog,float nearPlane,float farPlane);
/* Original PVR background clear colour (0xRRGGBBFF): active scene fog RGB in a fogged race, else opaque black. */
u32 renderCityClearColor(void);
/* Switch the bound PICA fog LUT between the rear-mirror lens (0.5..900) and the main view. */
void renderCityBindMirrorFog(bool mirror);
void renderCityPrepareScratch(void);
/* Moving textures to video memory (render_vram.h): after every allocation of video memory the race needs. */
void renderCityPlaceSky(void);
void renderCityPlaceTextures(void);

/* Forget the cached visibility (projection changed, or the GPU lost its state over a suspend). */
void renderCityInvalidate(void);
/* The original's visibility sets and draw distance (queue P6, city_select.h). Call before renderCityBuildDrawLists.
 * wanted: render_exp.txt "select", or the pack carries the area's Horizon model (renderCityHorizonReady) and the file
 * does not say "noselect". Without the Horizon it is off by default, because what the original leaves out it covers
 * with that model (E13 section 7, item 6): some views would show the clear colour.
 * pvs: the manifest's city_pvs= file, or NULL. fogTables: the pack root's fog_race.bin, which holds the area's draw
 * distance. grid: the road grid the visibility ids are on; read each frame. Without all three, the cell file and a
 * usable distance, the city is cut by the view alone. */
void renderCitySetSelection(bool wanted,const char *pvs,const char *fogTables,const char *circuit,
    const CollisionGrid *grid);
/* True when the race cuts the city that way: its far plane must then reach RENDER_SELECT_FAR. */
bool renderCitySelects(void);
/* What the selection needs of a frame. freeCamera: not one of the original's race cameras, nothing is cut. tv: a
 * trackside camera, which may take the visibility of the player's car. farScale: main-view draw-distance scale
 * (MIRROR BIAS = LO DETAIL at 0x8c01d1d6, camMirrorBiasScale; <=0 or >=1 means 1.0). */
typedef struct { bool freeCamera, tv, flyby; float farScale; float car[3]; } CityViewer;   /* flyby: the intro fly-by (a free camera too) */
/* For the "frontorder" switch, once, at the race load after the draw lists: finds the materials whose order is pinned
 * (city_order.h). Without it, or without a box tree, the draws keep mesh order. */
void renderCityOrderLoad(void);
/* twoSided: the render_exp "nocull" experiment, so that back faces are gathered too. frontOrder: the "frontorder"
 * switch, the opaque draws near first instead of in mesh order. */
void renderCityPrepare(const C3D_Mtx *projection,const C3D_Mtx *view,C3D_FVec eye,C3D_FVec at,float eyeScale,bool drawScene,
    bool twoSided,bool frontOrder,const CityViewer *who);
void renderCityCountFrame(bool drawScene);
/* Sky dome (0x8c0764f0 -> 0x8c093bb4(0, Sky)): world-space 2250 m dome. writeDepth enables GPU_GEQUAL/GPU_WRITE_ALL
 * when the retail dome bounds are active, so Horizon faces beyond the dome are occluded behind Sky as in the original. */
void renderCityDrawSky(RenderState *rs,const C3D_Mtx *skyProjection,C3D_FVec eye,C3D_FVec at,C3D_FVec up,
    bool writeDepth);
/* The area's Horizon model (queue P6, D23): loads models/horizon.msh and horizon_materials.txt when the pack has them.
 * night applies the original load-time vertex tint 0xff303030 vs 0xff808080 (0x8c0759d8 -> 0x8c08d770). */
RaceLoadStatus renderCityLoadHorizon(const char *assetRoot,const char *meshPath,const char *table,bool night,
    RaceLoadView *loadView,RaceLoadControl *load);
bool renderCityHorizonReady(void);
/* Area Horizon draws (0x8c0764f0): opaque/cut-out batches (modes 0/1) share the main 24-bit depth buffer when
 * far >= 10000, graded-alpha batches (mode 2) draw before city transparency, and Fallback draws all batches with a
 * dedicated far projection before the city (followed by a depth-only clear) when the main far plane is shorter. */
void renderCityDrawHorizonOpaque(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp);
void renderCityDrawHorizonTransparent(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp);
void renderCityDrawHorizonFallback(RenderState *rs,const C3D_Mtx *horizonProjection,const C3D_Mtx *view,
    const RenderExp *exp);
void renderCityDrawOpaque(const RenderExp *exp,int cutoutRef,bool flushRanges);
void renderCityDrawTransparent(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp,bool flushRanges);
/* Plan a rear view in CPU scratch before the main view, then draw that camera after its ticket.
 * The rear pass draws sky and opaque city. skyLens has the longer far plane. */
void renderCityPrepareMirror(const C3D_Mtx *view,const C3D_Mtx *lens,C3D_FVec eye);
/* skyDepth: the Sky writes depth and the Horizon is tested against it (as in the main view), then depth is cleared for the city lens. */
void renderCityDrawMirror(RenderState *rs,const C3D_Mtx *view,const C3D_Mtx *lens,const C3D_Mtx *skyLens,bool skyDepth,bool flushRanges);

bool renderCityReady(void);
bool renderCityFogged(void);
CityInfo renderCityInfo(void);
const CityStats *renderCityStats(void);
void renderCityFree(void);

#endif
