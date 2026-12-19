#ifndef MSR_RENDER_CAR_H
#define MSR_RENDER_CAR_H
/* Everything drawn of a car: the player's body, wheels, interior, driver wheel, lamps, highlight and glass, and the
 * opponents. Owns the car meshes, materials and textures of one race session.
 * Order in a session: renderCarReset, the load calls, renderCarSetOpponents and renderCarPrepareBounds, then per frame
 * renderCarPrepare (before the frame opens), renderCarCountFrame, the draws; renderCarFree after C3D_Fini. */
#include "render_state.h"
#include "render_assets.h"
#include "render_bounds.h"
#include "asset_config.h"
#include "race_cars.h"
#include "ai_opponents.h"

/* Where the player's car is in this frame. */
typedef struct {
	const uint8_t *record;   /* the native car record; NULL without the simulation */
	float x, y, z, yaw;      /* race position; y is the height of the record */
	float drawY;             /* height the mesh is drawn at */
	float travel, steer;     /* wheel travel and angle of the yaw-only draw */
	u32 face;                /* road colour under the car, 0xAARRGGBB; white without it */
} RenderPlayerCar;

/* One live opponent (or Ghost Attack ghost car when ghostAlpha > 0). */
typedef struct {
	const VehicleSim *sim;
	float drawOffset, travel, steer;
	unsigned slot;           /* its colour buffer */
	u32 face;                /* road colour under it */
	u8 ghostAlpha;           /* 0 = opaque opponent, 1..255 = translucent ghost (0x8c0369e8) */
} RenderOpponentCar;

typedef struct {
	RenderPlayerCar player;
	unsigned opponentCount;
	RenderOpponentCar opponent[RACE_CARS_MAX-1];
	float zoom;              /* the camera's zoom (car_sight.h); 0: the usual one */
} RenderCars;

typedef struct {
	unsigned long long batches, draws, textureBinds;
} CarMaterialCounts;

/* Session counters, for the end-of-session reports. */
typedef struct {
	CarMaterialCounts materials;
	unsigned long long opponentsEligible, opponentsDistant, opponentsOffscreen, opponentsDrawn;
	unsigned long long highlightBasisFrames, highlightEligibleCorners, highlightPreparedCorners, highlightSubmittedCorners;
	u32 highlightPeakGroups, highlightPeakCorners;
	u32 wheelGroups, wheelDrawsSaved;  /* batches of posed opponent wheels, net draws avoided */
	float wheelMatrixError;  /* render tests only */
} CarStats;

/* What is loaded, for logs and the HUD. */
typedef struct {
	u32 batches;
	unsigned parts, uvScale, windowTintLevel;
	u32 lightingCorners;
	bool poseReady;
	u32 windowTriangles, playerWindowTriangles, shadeTriangles, highlightTriangles, highlightStrips;
} CarInfo;

/* Corners submitted by one frame's player draw. */
typedef struct {
	u32 interiorCorners, driverWheelCorners;
} RenderCarSubmit;

void renderCarReset(void);
/* Scene world light for a menu, garage or results car display (original global 0x8c1147b4). `spin` is the shown car's wheel 0
 * angle AFTER this frame's step (lightProfileDisplayStep); the light becomes (sin spin, 1, cos spin). Call once per display
 * frame before the car is prepared. renderCarResetWorldLight puts back (1,1,1) (renderCarReset does it too).
 * qa/evidence/V10-car-display-light.md */
void renderCarSetWorldLight(float spin);
void renderCarResetWorldLight(void);
/* The body mesh and its lighting data, indexed (CarMesh). required: a missing mesh is an error. */
RaceLoadStatus renderCarLoadMesh(const AssetConfig *assets,const char *vehicleRoot,const char *meshPath,bool required,
    RaceLoadControl *load,uint32_t *meshHash,bool *meshRead,bool *meshOk,const char **error);
RaceLoadStatus renderCarLoadLayers(const AssetConfig *assets,const char *vehicleRoot,RaceLoadControl *load,
    bool *cacheRangesReady,const char **error);
bool renderCarLoadMaterials(const AssetConfig *assets,const char *vehicleRoot,RaceLoadView *loadView,RaceLoadControl *load);
RaceLoadStatus renderCarLoadAttachments(const AssetConfig *assets,const char *vehicleRoot,bool vehicleView,
    RaceLoadView *loadView,RaceLoadControl *load,unsigned session,const char **error);
RaceLoadStatus renderCarLoadInterior(const AssetConfig *assets,const char *vehicleRoot,bool vehicleView,int tint,
    RaceLoadView *loadView,RaceLoadControl *load,const char **error);
/* Pose data and wheel parts. required: the parts must cover the body and four wheels. */
RaceLoadStatus renderCarLoadParts(const AssetConfig *assets,const char *vehicleRoot,bool meshOk,bool required,
    const char **error);
/* The opponents' own car bodies and textures (T3), after renderCarLoadParts. */
RaceLoadStatus renderCarLoadRivals(const AiField *field,RaceLoadView *loadView,RaceLoadControl *load,const char **error);
/* Colour buffers for count opponents (each car is lit on its own). False: not enough memory. */
bool renderCarSetOpponents(bool meshReady,int count);
/* Part boxes for opponent culling. */
void renderCarPrepareBounds(void);

void renderCarPrepare(const RenderCars *cars,bool drawCars,const C3D_Mtx *view,C3D_FVec eye,float eyeScale,
                      const C3D_FVec opponentPlanes[DRAW_CLIP_PLANES]);
/* Adds the culling counts of the prepared frame, once it is open. */
void renderCarCountFrame(void);
void renderCarDrawPlayer(RenderState *rs,const RenderCars *cars,bool drawScene,bool vehicleView,bool checkWheels,
                         bool twoSided,bool sceneFog,bool *commandListOnly,RenderCarSubmit *submit);
/* Snap the player's brake and reverse lamp fades to a posed car record (qa_campose.c). */
void renderCarPrimeLamps(const uint8_t *record);
/* Draw the player's glass, highlight and lamps after the opaque geometry, without the night lift. */
void renderCarDrawEffects(RenderState *rs,const RenderCars *cars,C3D_FVec eye,int fogLevel,
                          bool tv,bool twoSided,bool *commandListOnly);
/* Starts lighting the prepared opponents on the worker (render_worker.h). Call once the frame is open and before
 * renderCarDrawOpponents, which waits for it. */
void renderCarLightOpponents(void);
void renderCarDrawOpponents(RenderState *rs,bool twoSided,bool sceneFog,bool *commandListOnly);
void renderCarDrawOpponentEffects(RenderState *rs,C3D_FVec eye,int fogLevel,bool twoSided,bool *commandListOnly);
/* The rear mirror's opponents, with the mirror camera's own detail levels, table fog, and 0.4x far axis cull
 * (0x8c01d292 / 0x8c0dcc0a; mirrorFar <= 0 disables the far axis cull). */
void renderCarDrawMirror(RenderState *rs,const C3D_Mtx *view,const C3D_Mtx *lens,const RenderCars *cars,C3D_FVec eye,int fogLevel,
                         bool twoSided,bool sceneFog,float mirrorFar,bool *commandListOnly);

/* QA first-frame log: where the player's body sits in view space and whether the cull test would drop it. */
const char *renderCarProbeFirstFrame(bool drawCars,const C3D_FVec planes[DRAW_CLIP_PLANES],float eyeScale,
                                     fpos *origin,bool *posed);
CarInfo renderCarInfo(void);
const CarStats *renderCarStats(void);
void renderCarPlaceVram(void);
void renderCarPrepareRear(void);
void renderCarFree(void);
void renderCarFreeOpponents(void);

#endif
