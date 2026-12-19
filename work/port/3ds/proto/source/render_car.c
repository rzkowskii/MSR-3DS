/* render_car.c: see render_car.h. */
#ifdef __3DS__
#include "render_vram.h"
#include "render_lens.h"
#include "render_car.h"
#include "car_atlas.h"
#include "car_rear.h"
#include "car_shading.h"
#include "saves_profile.h"
#include "render_worker.h"
#include "ai_cardetail.h"
#include "camera_3ds.h"
#include "car_pose.h"
#include "effects_skid.h"
#include "highlight.h"
#include "light_profile.h"
#include "lighting.h"
#include "portmath.h"
#include "reflection.h"
#include "vehicle_parts.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CAR_BODY = 0, CAR_DISC_FIRST = 5, CAR_CALIPER_FIRST = 9, CAR_DRAW_PARTS = 13, CAR_BATCHES = 128,
       CAR_LIT_SPANS = CAR_DRAW_PARTS + 3 };

typedef struct {
	DrawBounds local[CAR_DRAW_PARTS], preview;
	unsigned partMask;
	bool previewReady;
} CarDrawBounds;

/* Everything one car model needs to be drawn: the player's, and one for every different opponent car. */
typedef struct {
	CarRearView view;
	u32 omitted;
	const u16 *index;
	MeshRange range[];     /* 0 first = original range, otherwise 1 + offset in index */
} RearList;

typedef struct {
	CarMesh mesh;
	RearList *rear;
	/* The mesh between its load and loadBodyParts: it is indexed only when the parts are known, because the parts
	 * that are relit with their own colour must not share a vertex with their neighbours. */
	CpuMesh source;
	u16 *sourceLight;
	VehicleLighting lighting;      /* the source lighting file: directions and uv factor */
	/* Wheels, discs, calipers and plates have flat colours. */
	LightingSpan partVertices[12], plateVertices;
	CityBatch batches[CAR_BATCHES];
	const VehiclePart *batchWheels[CAR_BATCHES];
	C3D_Tex *atlas,*wheelAtlas;
	u32 batchRunEnds[CAR_BATCHES]; /* exclusive batch index */
	u32 batchCount;
	LightingSpan plateSpan;        /* number plate corners, models/vehicle_plate.txt */
	bool plateNight;
	VehicleParts parts;
	/* Original draw pose 0x8c0371c4 (car_pose.c): used for every sim car when the pack has carpose_parts.txt, else
	 * the yaw-only draw. */
	CarPoseParts pose;
	bool poseReady;
	unsigned partMask;
	const VehiclePart *drawParts[CAR_DRAW_PARTS];
	CarDrawBounds bounds;
	char dir[ASSET_ROOT_BYTES];    /* an opponent's car folder: equal folders share one body */
	/* The vertices this model lights: the whole mesh, or the pieces of it a detail level draws. */
	LightingSpan lit[CAR_LIT_SPANS];
	unsigned litCount, directionalCount;  /* body and night parts precede the flat spans on race models */
	u8 batchPlate[CAR_BATCHES];    /* detail levels: 1 front plate, 2 rear plate, drawn with the car's own pair */
	u32 triangles;
} CarBody;

enum { LAMP_HLM, LAMP_RLM, LAMP_FFL, LAMP_BLM, LAMP_RVL, LAMP_ILL, LAMP_ILR, LAMP_HLC, LAMP_PUH, LAMP_RFL, LAMP_COUNT };
typedef struct {
	CarMesh mesh;
	CityBatch batches[32];
	u32 batchCount, uvFactor;
	struct {u32 first,end;} ranges[LAMP_COUNT];
} LampSet;

typedef struct {
	CarMesh body, wheel;
	CityBatch bodyBatches[8], wheelBatches[4];
	u32 bodyBatchCount, bodyUvFactor, wheelBatchCount, wheelUvFactor;
	float wheelPivot[3];
} DriverSet;

/* One opponent car folder's detail levels (qa/evidence/E13c-opponent-car-draw.md): one mesh and one set of textures,
 * and a CarBody per level that draws its pieces of it. */
typedef struct {
	CarDetail file;
	CarMesh mesh;
	C3D_Tex *atlas,*wheelAtlas;
	CityBatch *batches;            /* the whole table: owns the textures */
	u32 batchCount;
	VehicleLighting lighting;
	CarBody *level[CAR_DETAIL_LEVELS];
	LampSet lamps;
	DriverSet driver;
	CpuMesh glass, hlc;
	C3D_BufInfo glassBufs;
	ReflectionNormals hlcNormals;
	C3D_Tex env;
	bool envReady;
	char dir[ASSET_ROOT_BYTES];
} DetailCar;
enum { DETAIL_BATCHES = 512, DETAIL_SHADE = 80, DETAIL_SHADE_OPEN = 48 };   /* 0x8c112144[D+0x14 = 1]; 0x8c037d84 */
static CarBody own;
static CarBody *rivalBodies[RACE_CARS_MAX-1];          /* the loaded opponent bodies, owned */
static const CarBody *rivalBody[RACE_CARS_MAX-1];      /* per opponent slot; NULL: the player's model */
static LampSet ownLamps;
/* Per opponent slot: its detail levels, its registration, its glass reflection and its lamp fades. */
static DetailCar *detailCars[RACE_CARS_MAX-1];          /* the loaded folders, owned */
static const DetailCar *rivalDetail[RACE_CARS_MAX-1];
static struct {
	C3D_Tex plate[2];
	bool plateReady[2];
	C3D_Tex suit;            /* optional shared driver image, independent of the car and its paint */
	bool suitReady;
	fuv *hlcUv;
	C3D_BufInfo hlcBufs;
	float fade[2];             /* brake, reverse */
	int roof;
} rivals[RACE_CARS_MAX-1];
static struct {
	unsigned long long drawn[7];     /* by level; 6: the pack's full model (no detail levels) */
	unsigned long long driversDrawn,mirrorDrawn,mirrorOutside;
	u32 triangles, peakTriangles;
} detailStats;
static DriverSet ownDriver;
static CarDetailSpan ownDriverSpan;
static float ownDriverOffset[3];
static bool ownDriverUseLow;
static unsigned ownRoof;
static CarMesh steeringMesh;
static CityBatch steeringBatches[16];
static u32 steeringBatchCount;
static struct {
	CarMesh mesh;
	CityBatch batches[16];
	u32 batchCount, uvFactor;
} driverMeshes[2];
static CarMesh interiorMesh;
static CityBatch interiorBatches[128];
static u32 interiorBatchCount;
static CpuMesh windowMesh;
static C3D_BufInfo windowBufs;
static C3D_Tex environmentTexture;
static ReflectionNormals windowNormals;
static CpuMesh playerWindowMesh,windowShadeMesh,secondaryWindowMesh;
static C3D_BufInfo playerWindowBufs,windowShadeBufs,secondaryWindowBufs;
static ReflectionNormals playerWindowNormals;
static CpuMesh highlightMesh;
static ReflectionNormals highlightNormals;
static HighlightGroups highlightGroups;
static C3D_Tex highlightTexture;
static C3D_BufInfo highlightBufs;
static C3D_AttrInfo highlightAttrs;
typedef struct {float r,g,b,a;} HighlightColour;
static HighlightColour *highlightColours;
static u16 *highlightIndices;   /* the selected strips of a frame, drawn in one call */
static u32 steeringUvFactor, interiorUvFactor;
static fcol *opponentColours[RACE_CARS_MAX-1];   /* per car lighting colours: one shared colour buffer cannot hold two cars in one frame */
static C3D_BufInfo opponentBufs[RACE_CARS_MAX-1];
/* Where a worker job lights an opponent (heap): the main thread copies it into the GPU's buffer. NULL: lit in place. */
static fcol *opponentStaging[RACE_CARS_MAX-1];
static unsigned opponentLightTicket;
static float brakeLampFade, reverseLampFade;
static bool windowTexOk, highlightTexOk;
/* Chosen from the declared render model (renderCarLoadInterior). */
static bool raceInterior, barchettaDriverWheel, showSecondaryWindow, legacyInnerGlass;
static unsigned windowTintLevel;
static float windowShadeBase;
static CarStats stats;

enum { VEHICLE_LIGHT_VALUES = 257 };

typedef struct {
	C3D_Mtx part[CAR_DRAW_PARTS];
	float posedBody[16];
	bool posed;
} CarModelViews;

typedef struct {
	CarModelViews modelViews;
	float travel, steer;
	unsigned opponentSlot;
	u8 lighting[VEHICLE_LIGHT_VALUES];
	bool lightingReady;
	u32 face;                /* opponents: the road colour under the car */
	const CarBody *body;     /* opponents: its model */
	int level;               /* opponents: the original's detail level */
	float yaw;
	const uint8_t *record;   /* the car record; NULL without the vehicle simulation */
	float wheelSide[2];      /* left and right wheel side lights */
	u8 ghostAlpha;           /* 0 = opaque opponent, 1..255 = translucent ghost (0x8c0369e8) */
} CarFrameDraw;
static CarFrameDraw carFrameDraws[RACE_CARS_MAX];
static bool drawBoundsReady;
typedef struct { unsigned eligible, distant, offscreen, prepared; } CarFrameCounts;
static CarFrameCounts frame;

/* ------------------------------------------------------------------ loading */

static bool loadLampRanges(LampSet *set, const char *path, u32 corners)
{
	FILE *file=fopen(path,"rb");
	if (!file) return false;
	char line[128],name[4],extra;
	u32 next=0,seen=0;
	static const char *const names[LAMP_COUNT]={"HLM","RLM","FFL","BLM","RVL","ILL","ILR","HLC","PUH","RFL"};
	bool ok=fgets(line,sizeof line,file) && !strcmp(line,"MSRVL1\n");
	while (ok && fgets(line,sizeof line,file)) {
		unsigned long first,count;
		if (sscanf(line,"%3s %lu %lu %c",name,&first,&count,&extra)!=3 ||
		    first!=next || !count || count%3 || count>corners-next) {ok=false;break;}
		unsigned slot=0;
		while (slot<LAMP_COUNT && strcmp(name,names[slot])) slot++;
		if (slot==LAMP_COUNT || (seen & (1u<<slot))) {ok=false;break;}
		seen|=1u<<slot;
		set->ranges[slot].first=(u32)first;
		next+=(u32)count;
		set->ranges[slot].end=next;
	}
	ok=ok && !ferror(file) && next==corners;
	return fclose(file)==0 && ok;
}

/* The lighting-table index of every corner, for indexCarMesh. */
static u16 *lightIndices(const VehicleLighting *lighting)
{
	u16 *out=malloc(lighting->count*sizeof *out);
	for (u32 i=0;out && i<lighting->count;i++) out[i]=(u16)lighting->corners[i].index;
	return out;
}

/* Replace the coarse UVs before merging equal corners. The interior also
 * needs compact light indices. No attachment keeps the original stream. */
static bool setupVehicleAttachment(CarMesh *mesh,CpuMesh *source,const char *lightingPath,
                                   u32 *uvFactor,bool relight)
{
	VehicleLighting lighting={0};
	if (!lightingLoad(&lighting,lightingPath,source->vcount)) return false;
	*uvFactor=lighting.uvFactor;
	for (u32 i=0;i<source->vcount;i++)
		source->uv[i]=(fuv){(s16)lroundf(lighting.corners[i].u * *uvFactor),
		                     (s16)lroundf((1-lighting.corners[i].v) * *uvFactor)};
	u16 *light=relight ? lightIndices(&lighting) : NULL;
	lightingFree(&lighting);
	if (relight && !light) return false;
	return indexCarMesh(mesh,source,light,NULL,0);
}

/* The lamp parts of one car: mesh, ranges, textures. */
static RaceLoadStatus loadLampSet(LampSet *set,const char *root,const char *meshPath,const char *partsName,
    const char *lightingName,const char *materialsName,RaceLoadView *loadView,RaceLoadControl *load,const char **error)
{
	memset(set->ranges,0,sizeof set->ranges);
	CpuMesh source={0};
	MeshLoadResult lampResult=loadMesh(meshPath,&source,NULL,load);
	if (lampResult==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
	const bool lampsOk=lampResult==MESH_LOAD_OK &&
	    loadLampRanges(set,rootAsset(root,partsName),source.vcount) &&
	    setupVehicleAttachment(&set->mesh,&source,rootAsset(root,lightingName),&set->uvFactor,false);
	freeMesh(&source);
	if (!lampsOk) {*error="Could not load declared vehicle lamps";return RACE_LOAD_ERROR;}
	bool materialsOk=loadMaterials(root,rootAsset(root,materialsName),NULL,set->mesh.corners,
	    set->batches,sizeof set->batches/sizeof set->batches[0],&set->batchCount,true,false,
	    loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	for (u32 i=0;materialsOk && i<set->batchCount;i++) {
		u32 first=set->batches[i].first,end=first+set->batches[i].count;
		bool contained=false;
		for (unsigned slot=0;slot<LAMP_COUNT;slot++)
			contained|=first>=set->ranges[slot].first && end<=set->ranges[slot].end;
		materialsOk=contained;
	}
	if (!materialsOk) {*error="Could not load vehicle lamp materials";return RACE_LOAD_ERROR;}
	return RACE_LOAD_OK;
}

static void freeDriverSet(DriverSet *drv)
{
	freeMaterials(drv->bodyBatches,&drv->bodyBatchCount);
	freeCarMesh(&drv->body);
	freeMaterials(drv->wheelBatches,&drv->wheelBatchCount);
	freeCarMesh(&drv->wheel);
	memset(drv->wheelPivot,0,sizeof drv->wheelPivot);
}

/* Seated driver body (levels 1..5) and local steering wheel from <dir>/detail/ (qa/evidence/G2-open-car-driver.md). */
static RaceLoadStatus loadDriverSet(DriverSet *drv,const char *root,const CarDetail *file,RaceLoadView *loadView,
    RaceLoadControl *load,const char **error)
{
	if (!file->driverCorners) return RACE_LOAD_OK;
	CpuMesh source={0};
	MeshLoadResult res=loadMesh(rootAsset(root,"models/driver.msh"),&source,NULL,load);
	if (res==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
	if (res==MESH_LOAD_MEMORY) {*error="Not enough memory for the opponent cars";freeMesh(&source);return RACE_LOAD_ERROR;}
	bool ok=res==MESH_LOAD_OK && source.vcount==file->driverCorners &&
	    setupVehicleAttachment(&drv->body,&source,rootAsset(root,"models/driver_lighting.bin"),&drv->bodyUvFactor,false) &&
	    loadMaterials(root,rootAsset(root,"models/driver_materials.txt"),NULL,drv->body.corners,
	        drv->bodyBatches,sizeof drv->bodyBatches/sizeof drv->bodyBatches[0],&drv->bodyBatchCount,
	        true,false,loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
	freeMesh(&source);
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	if (!ok) return RACE_LOAD_ERROR;
	if (file->driverWheelCorners) {
		CpuMesh wsrc={0};
		res=loadMesh(rootAsset(root,"models/driver_wheel.msh"),&wsrc,NULL,load);
		if (res==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&wsrc);return RACE_LOAD_CANCELLED;}
		if (res==MESH_LOAD_MEMORY) {*error="Not enough memory for the opponent cars";freeMesh(&wsrc);return RACE_LOAD_ERROR;}
		ok=res==MESH_LOAD_OK && wsrc.vcount==file->driverWheelCorners &&
		    setupVehicleAttachment(&drv->wheel,&wsrc,rootAsset(root,"models/driver_wheel_lighting.bin"),&drv->wheelUvFactor,false) &&
		    loadMaterials(root,rootAsset(root,"models/driver_wheel_materials.txt"),NULL,drv->wheel.corners,
		        drv->wheelBatches,sizeof drv->wheelBatches/sizeof drv->wheelBatches[0],&drv->wheelBatchCount,
		        true,false,loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
		freeMesh(&wsrc);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!ok) return RACE_LOAD_ERROR;
		/* 0x8c0335e0 forces LEE_STEERINGWHEEL two-sided; legacy MSRM1/MSRM2 tables carry no flag. */
		if (drv->wheelBatchCount && !drv->wheelBatches[0].explicitTwoSided)
			for (u32 k=0;k<drv->wheelBatchCount;k++) drv->wheelBatches[k].twoSided=true;
	}
	memcpy(drv->wheelPivot,file->driverWheel,sizeof drv->wheelPivot);
	return RACE_LOAD_OK;
}

static bool loadBodyLighting(CarBody *b,const char *path)
{
	if (!lightingLoad(&b->lighting,path,b->source.vcount) || !(b->sourceLight=lightIndices(&b->lighting))) return false;
	/* Before equal corners are merged. */
	for (u32 i=0;i<b->source.vcount;i++) {
		VehicleLightCorner c=b->lighting.corners[i];
		b->source.uv[i]=(fuv){(s16)lroundf(c.u*b->lighting.uvFactor),(s16)lroundf((1-c.v)*b->lighting.uvFactor)};
	}
	/* UVs and light indices now live on the mesh. Keep the palette and scale. */
	free(b->lighting.corners);
	b->lighting.corners=NULL;
	return true;
}

static bool loadBodyMaterials(CarBody *b,const AssetConfig *assets,const char *vehicleRoot,RaceLoadView *loadView,
                              RaceLoadControl *load)
{
	uint32_t materialsCrc=(uint32_t)strtoul(assets->vehicleMaterialsCrc,NULL,16);
	return loadMaterials(vehicleRoot,rootAsset(vehicleRoot,"car_materials.txt"), NULL, b->source.vcount, b->batches,
	                     CAR_BATCHES, &b->batchCount, true, false, loadView, LOAD_VIEW_CAR_TEXTURES, load,
	                     assets->vehicleMaterialsCrc[0] ? &materialsCrc : NULL);
}

RaceLoadStatus renderCarLoadMesh(const AssetConfig *assets,const char *vehicleRoot,const char *meshPath,bool required,
    RaceLoadControl *load,uint32_t *meshHash,bool *meshRead,bool *meshOk,const char **error)
{
	MeshLoadResult carResult = loadMesh(meshPath, &own.source, meshHash, load);
	if (carResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	*meshRead = carResult == MESH_LOAD_OK;
	*meshOk = *meshRead;
	if (assets->vehicleMeshFnv[0] && (!*meshRead ||
	    *meshHash != (uint32_t)strtoul(assets->vehicleMeshFnv, NULL, 16))) {
		*error = "Vehicle mesh differs from the selected pack. Re-copy the matching pack";
		return RACE_LOAD_ERROR;
	}
	if (required && !*meshOk) {
		*error = "Car mesh missing or invalid. Re-copy the circuit pack";
		return RACE_LOAD_ERROR;
	}
	if (assets->lighting[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->lighting)];assetPathFrom(vehicleRoot,path,sizeof path,assets->lighting);
		if (!*meshOk || !loadBodyLighting(&own,path)) {
			*error="Could not load vehicle lighting and precise UV data";return RACE_LOAD_ERROR;
		}
	}
	return RACE_LOAD_OK;
}

bool renderCarLoadMaterials(const AssetConfig *assets,const char *vehicleRoot,RaceLoadView *loadView,RaceLoadControl *load)
{
	return loadBodyMaterials(&own,assets,vehicleRoot,loadView,load);
}

/* The glass layers and the body highlight: meshes, normals, textures. The texture flags are written as they load, so
 * renderCarFree frees what did load. */
RaceLoadStatus renderCarLoadLayers(const AssetConfig *assets,const char *vehicleRoot,RaceLoadControl *load,
    bool *cacheRangesReady,const char **error)
{
	if (assets->window[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->window)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->window);
		MeshLoadResult windowResult = loadMesh(path,&windowMesh,NULL,load);
		if (windowResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (windowResult != MESH_LOAD_OK || !setupBufInfo(&windowBufs,windowMesh.pos,windowMesh.uv,windowMesh.col,windowMesh.vcount) ||
		    !reflectionLoad(&windowNormals,rootAsset(vehicleRoot,"models/vehicle_window.nrm"),windowMesh.vcount)) {
			*error="Could not load source window geometry/normals";return RACE_LOAD_ERROR;
		}
	}
	if (assets->window[0] || assets->playerWindow[0]) {
		windowTexOk=loadTexf(rootAsset(vehicleRoot,"textures/vehicle_env.tex"),&environmentTexture,cacheRangesReady, load);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!windowTexOk) {*error="Could not load source environment texture";return RACE_LOAD_ERROR;}
	}
	if (assets->playerWindow[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->playerWindow)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->playerWindow);
		MeshLoadResult playerWindowResult = loadMesh(path,&playerWindowMesh,NULL,load);
		if (playerWindowResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (playerWindowResult != MESH_LOAD_OK ||
		    !setupBufInfo(&playerWindowBufs,playerWindowMesh.pos,playerWindowMesh.uv,playerWindowMesh.col,playerWindowMesh.vcount) ||
		    !reflectionLoad(&playerWindowNormals,rootAsset(vehicleRoot,"models/vehicle_player_window.nrm"),playerWindowMesh.vcount)) {
			*error="Could not load player window layers";return RACE_LOAD_ERROR;
		}
		MeshLoadResult shadeResult = loadMesh(rootAsset(vehicleRoot,"models/vehicle_window_shade.msh"),&windowShadeMesh,NULL,load);
		if (shadeResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (shadeResult != MESH_LOAD_OK || !setupBufInfo(&windowShadeBufs,windowShadeMesh.pos,windowShadeMesh.uv,windowShadeMesh.col,windowShadeMesh.vcount)) {
			*error="Could not load player window layers";return RACE_LOAD_ERROR;
		}
	}
	if (assets->secondaryWindow[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->secondaryWindow)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->secondaryWindow);
		MeshLoadResult result=loadMesh(path,&secondaryWindowMesh,NULL,load);
		if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (result!=MESH_LOAD_OK || !setupBufInfo(&secondaryWindowBufs,secondaryWindowMesh.pos,
		    secondaryWindowMesh.uv,secondaryWindowMesh.col,secondaryWindowMesh.vcount)) {
			*error="Could not load secondary window geometry";return RACE_LOAD_ERROR;
		}
	}
	if (assets->highlight[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->highlight)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->highlight);
		MeshLoadResult highlightResult = loadMesh(path,&highlightMesh,NULL,load);
		if (highlightResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (highlightResult != MESH_LOAD_OK ||
		    !reflectionLoadStored(&highlightNormals,rootAsset(vehicleRoot,"models/vehicle_highlight.nrm"),highlightMesh.vcount) ||
		    !highlightLoad(&highlightGroups,rootAsset(vehicleRoot,"models/vehicle_highlight.grp"),highlightMesh.vcount)) {
			*error="Could not load source body highlight data";return RACE_LOAD_ERROR;
		}
		highlightColours=linearAlloc(highlightMesh.vcount*sizeof(*highlightColours));
		if (!highlightColours) {*error="Could not allocate body highlight colours";return RACE_LOAD_ERROR;}
		/* Optional: without it every selected strip is its own draw. highlightLoad admits at most 60,000 corners. */
		highlightIndices=linearAlloc(highlightMesh.vcount*sizeof(*highlightIndices));
		AttrInfo_Init(&highlightAttrs);BufInfo_Init(&highlightBufs);
		if (AttrInfo_AddLoader(&highlightAttrs,0,GPU_FLOAT,3)<0 || AttrInfo_AddLoader(&highlightAttrs,1,GPU_SHORT,2)<0 ||
		    AttrInfo_AddLoader(&highlightAttrs,2,GPU_FLOAT,4)<0 ||
		    BufInfo_Add(&highlightBufs,highlightMesh.pos,sizeof(fpos),1,0)<0 ||
		    BufInfo_Add(&highlightBufs,highlightMesh.uv,sizeof(fuv),1,1)<0 ||
		    BufInfo_Add(&highlightBufs,highlightColours,sizeof(*highlightColours),1,2)<0 ||
		    R_FAILED(GSPGPU_FlushDataCache(highlightMesh.pos,highlightMesh.vcount*sizeof(fpos)))) {
			*error="Could not configure body highlight attributes";return RACE_LOAD_ERROR;
		}
		linearFree(highlightMesh.col);highlightMesh.col=NULL;
		highlightTexOk=loadTexf(rootAsset(vehicleRoot,"textures/vehicle_highlight.tex"),&highlightTexture,cacheRangesReady, load);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!highlightTexOk) {*error="Could not load source HighMap texture";return RACE_LOAD_ERROR;}
	}
	return RACE_LOAD_OK;
}

static void ownPackRootAndSf(const char *vehicleRoot,const char *circuitId,char *packRoot,size_t cap,bool *isSf)
{
	const char *cut=strstr(vehicleRoot,"/vehicles/");
	if (cut) {
		size_t n=(size_t)(cut-vehicleRoot)+1;
		if (n>=cap) n=cap-1;
		memcpy(packRoot,vehicleRoot,n);
		packRoot[n]='\0';
		*isSf=strstr(cut,"/sf/")!=NULL;
		return;
	}
	cut=strstr(vehicleRoot,"/circuits/");
	if (!cut) cut=strstr(vehicleRoot,"/night/");
	if (cut) {
		size_t n=(size_t)(cut-vehicleRoot)+1;
		if (n>=cap) n=cap-1;
		memcpy(packRoot,vehicleRoot,n);
		packRoot[n]='\0';
	} else {
		snprintf(packRoot,cap,"%s",vehicleRoot);
	}
	*isSf=!strncmp(circuitId,"PACIFIC",7) || !strncmp(circuitId,"FINANCIAL",9) || !strncmp(circuitId,"FISHERMANS",10);
}

/* Car parts the pack may declare: brake and reverse lamps, the steering wheel (inspection view) and the driver. */
RaceLoadStatus renderCarLoadAttachments(const AssetConfig *assets,const char *vehicleRoot,bool vehicleView,
    RaceLoadView *loadView,RaceLoadControl *load,unsigned session,const char **error)
{
	memset(ownLamps.ranges,0,sizeof ownLamps.ranges);
	if (assets->lamps[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->lamps)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->lamps);
		const RaceLoadStatus status=loadLampSet(&ownLamps,vehicleRoot,path,"models/vehicle_lamps_parts.txt",
		    "models/vehicle_lamps_lighting.bin","models/vehicle_lamps_materials.txt",loadView,load,error);
		if (status!=RACE_LOAD_OK) return status;
	}
	if (vehicleView && assets->steeringWheel[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->steeringWheel)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->steeringWheel);
		CpuMesh source={0};
		MeshLoadResult steeringResult=loadMesh(path,&source,NULL,load);
		if (steeringResult==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
		bool materialsOk=steeringResult==MESH_LOAD_OK &&
		    setupVehicleAttachment(&steeringMesh,&source,rootAsset(vehicleRoot,"models/vehicle_steering_lighting.bin"),&steeringUvFactor,false) &&
		    loadMaterials(vehicleRoot,rootAsset(vehicleRoot,"models/vehicle_steering_materials.txt"),NULL,steeringMesh.corners,
		        steeringBatches,sizeof steeringBatches/sizeof steeringBatches[0],&steeringBatchCount,true,false,
		        loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
		freeMesh(&source);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!materialsOk) {*error="Could not load steering wheel inspection assets";return RACE_LOAD_ERROR;}
		diagLog("CAR STEERING inspection corners=%lu",(unsigned long)steeringMesh.corners);
	}
	if (assets->vehicleDriverArchive[0]) {
		if (assets->vehicleDriverMounts[0] != '1' || !assets->vehicleDriverGroup) {
			*error="Packaged driver has no enabled mounts";
			return RACE_LOAD_ERROR;
		}
		const char *meshFiles[]={"driver/driver_body.msh","driver/driver_wheel.msh"};
		const char *uvFiles[]={"driver/driver_body_lighting.bin","driver/driver_wheel_lighting.bin"};
		const char *materialFiles[]={"driver/driver_body_materials.txt","driver/driver_wheel_materials.txt"};
		for (unsigned i=0;i<2;i++) {
			CpuMesh source={0};
			MeshLoadResult result=loadMesh(rootAsset(vehicleRoot,meshFiles[i]),&source,NULL,load);
			if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
			u32 corners=source.vcount;
			bool materialsOk=result==MESH_LOAD_OK && (i==0 || corners==12) &&
			    setupVehicleAttachment(&driverMeshes[i].mesh,&source,
			                           rootAsset(vehicleRoot,uvFiles[i]),&driverMeshes[i].uvFactor,false) &&
			    loadMaterials(rootAsset(vehicleRoot,"driver/"),rootAsset(vehicleRoot,materialFiles[i]),NULL,
			                  corners,driverMeshes[i].batches,sizeof driverMeshes[i].batches/sizeof driverMeshes[i].batches[0],
			                  &driverMeshes[i].batchCount,true,false,loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
			freeMesh(&source);
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
			if (!materialsOk) {*error="Could not load packaged driver assets";return RACE_LOAD_ERROR;}
			/* 0x8c0335e0 forces LEE_STEERINGWHEEL two-sided; legacy MSRM1/MSRM2 tables carry no flag. */
			if (i==1 && driverMeshes[1].batchCount && !driverMeshes[1].batches[0].explicitTwoSided)
				for (u32 k=0;k<driverMeshes[1].batchCount;k++) driverMeshes[1].batches[k].twoSided=true;
		}
		diagLog("CAR DRIVER LOAD session=%u archive=%s body_corners=%lu wheel_corners=%lu",
		        session,assets->vehicleDriverArchive,
		        (unsigned long)driverMeshes[0].mesh.corners,(unsigned long)driverMeshes[1].mesh.corners);
	} else if (!vehicleView) {
		/* Retail 0x8c033968 puts the player in slot 0 (MALEA.DRV) even when detail/ has a fallback. */
		if (assets->vehicleDriverMounts[0]=='1') {
			float sx=0,sy=0,sz=0;
			if (sscanf(assets->vehicleDriverMounts+2,"%f %f %f",&sx,&sy,&sz)==3 &&
			    isfinite(sx) && isfinite(sy) && isfinite(sz)) {
				char packRoot[ASSET_ROOT_BYTES],drvRoot[ASSET_ROOT_BYTES];
				bool isSf=false;
				ownPackRootAndSf(vehicleRoot,assets->circuitId,packRoot,sizeof packRoot,&isSf);
				assetPathFrom(packRoot,drvRoot,sizeof drvRoot,"player_driver/");
				FILE *pf=fopen(rootAsset(drvRoot,"driver.txt"),"rb");
				if (pf) {
					char *text=malloc(4096);
					size_t size=text ? fread(text,1,4096,pf) : 0;
					bool read=text && !ferror(pf) && size<4096;
					fclose(pf);
					CarDetail d;
					bool lhd=true,rhd=true;
					if (read && !carDetailPlayerDriverParse(&d,assets->vehicleId,&lhd,&rhd,text,size) &&
					    d.driverCorners && d.playerDriver.count) {
						const char *drvErr=NULL;
						const RaceLoadStatus st=loadDriverSet(&ownDriver,drvRoot,&d,loadView,load,&drvErr);
						if (st==RACE_LOAD_CANCELLED) {free(text);return RACE_LOAD_CANCELLED;}
						if (st==RACE_LOAD_OK) {
							const bool onRight=isSf ? !lhd : rhd;
							if (!onRight && sx>0.0f) sx=-sx;
							ownDriverOffset[0]=-sx;
							ownDriverOffset[1]=sy-0.05f;
							ownDriverOffset[2]=-(sz-0.05f);
							ownDriverUseLow=true;
							ownDriverSpan=d.playerDriver;
							ownRoof=strstr(assets->vehicleRenderModel,".NRM") ? 0u :
							        strstr(assets->vehicleRenderModel,".SFT") ? 2u : 1u;
							diagLog("RENDER CAR DRIVER source=player_driver corners=%lu",
							        (unsigned long)ownDriverSpan.count);
						} else {
							freeDriverSet(&ownDriver);
						}
					}
					free(text);
				}
			}
		}
		if (!ownDriverSpan.count) {
			char root[ASSET_ROOT_BYTES];
			assetPathFrom(vehicleRoot,root,sizeof root,"detail/");
			FILE *f=fopen(rootAsset(root,"levels.txt"),"rb");
			if (f) {
				char *text=malloc(8192);
				size_t size=text ? fread(text,1,8192,f) : 0;
				bool read=text && !ferror(f) && size<8192;
				fclose(f);
				CarDetail d;
				if (read && !carDetailParse(&d,text,size) && d.driverCorners && d.playerDriver.count) {
					const char *drvErr=NULL;
					const RaceLoadStatus st=loadDriverSet(&ownDriver,root,&d,loadView,load,&drvErr);
					if (st==RACE_LOAD_CANCELLED) {free(text);return RACE_LOAD_CANCELLED;}
					if (st==RACE_LOAD_OK) {
						ownDriverUseLow=false;
						ownDriverSpan=d.playerDriver;
						ownRoof=strstr(assets->vehicleRenderModel,".NRM") ? 0u :
						        strstr(assets->vehicleRenderModel,".SFT") ? 2u : 1u;
						diagLog("RENDER CAR DRIVER source=detail corners=%lu",
						        (unsigned long)ownDriverSpan.count);
					} else {
						freeDriverSet(&ownDriver);
					}
				}
				free(text);
			}
		}
	}
	return RACE_LOAD_OK;
}

/* Which interior, glass tint and driver wheel the declared render model has, and the interior itself. */
RaceLoadStatus renderCarLoadInterior(const AssetConfig *assets,const char *vehicleRoot,bool vehicleView,int tint,
    RaceLoadView *loadView,RaceLoadControl *load,const char **error)
{
	barchettaDriverWheel=assets->vehicleDriverGroup=='1' &&
	    !strcmp(assets->vehicleDriverArchive,"MALEA.DRV") && !strcmp(assets->vehicleId,"BARCHETTA") &&
	    !strcmp(assets->vehicleRenderModel,"BARCHETTA.NRM_RAC");
	/* E74: the player's glass uses the garage/editor level. Inspection stays at level 1. */
	raceInterior=!vehicleView;
	windowTintLevel=vehicleView ? 1 : savesWindowsLevel(tint);
	windowShadeBase=(float)savesWindowsGrey(windowTintLevel);
#ifdef MSR_HOST_SCREEN_TEXT
	diagLog("CAR GLASS car=%s level=%u grey=%u",assets->vehicleId,windowTintLevel,(unsigned)windowShadeBase);
#endif
	const char *renderVariant=strrchr(assets->vehicleRenderModel,'.');
	/* 0x8c0371c4:1786 draws WS2 on ext_idx == 0 (.NRM open-top models); closed .HRD/.SFT keep WS2 hidden (E122). */
	showSecondaryWindow=renderVariant && !strncmp(renderVariant,".NRM",4) &&
	    (renderVariant[4]=='\0' || renderVariant[4]=='_');
	/* E122/E129: older showroom exports called WS2 "window". It is the
	 * untextured inner pane on NRM, never the reflective headlamp cover. */
	legacyInnerGlass=renderVariant && strstr(renderVariant,"_FEC") && !assets->secondaryWindow[0];
	if ((raceInterior || vehicleView) && assets->interior[0]) {
		char path[ASSET_ROOT_BYTES+sizeof(assets->interior)];
		assetPathFrom(vehicleRoot,path,sizeof path,assets->interior);
		CpuMesh source={0};
		MeshLoadResult interiorResult=loadMesh(path,&source,NULL,load);
		if (interiorResult==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
		bool materialsOk=interiorResult==MESH_LOAD_OK &&
		    setupVehicleAttachment(&interiorMesh,&source,rootAsset(vehicleRoot,"models/vehicle_interior_lighting.bin"),&interiorUvFactor,true) &&
		    loadMaterials(vehicleRoot,rootAsset(vehicleRoot,"models/vehicle_interior_materials.txt"),NULL,interiorMesh.corners,
		        interiorBatches,sizeof interiorBatches/sizeof interiorBatches[0],&interiorBatchCount,true,false,
		        loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
		freeMesh(&source);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!materialsOk) {*error="Could not load declared vehicle interior";return RACE_LOAD_ERROR;}
		diagLog("CAR INTERIOR mode=%s corners=%lu",raceInterior ? "race" : "inspection",
		        (unsigned long)interiorMesh.corners);
	}
	return RACE_LOAD_OK;
}

/* Original wheel index of a car_parts.txt wheel (qa/CARPOSE.md integration 4): mesh x is negated, so x > 0 is the left side. */
static unsigned carPoseWheelIndex(const VehiclePart *part)
{
	return part->front ? (part->x>0 ? 0 : 1) : (part->x>0 ? 2 : 3);
}

static unsigned carDrawSlot(const VehiclePart *part)
{
	if (!part) return CAR_BODY;
	return part->drawSlot ? part->drawSlot : 1u+carPoseWheelIndex(part);
}

static int compareCorner(const void *left,const void *right)
{
	const u32 a=*(const u32 *)left,b=*(const u32 *)right;
	return (a>b)-(a<b);
}

/* The vertices of a corner span whose ends are index range ends: no vertex is shared across them, so the span's
 * vertices are one run. */
static LightingSpan vertexSpan(const u16 *idx,u32 first,u32 count)
{
	if (!count) return (LightingSpan){0,0};
	u32 low=idx[first],high=low;
	for (u32 i=first+1;i<first+count;i++) {
		if (idx[i]<low) low=idx[i];
		if (idx[i]>high) high=idx[i];
	}
	return (LightingSpan){low,high-low+1};
}

/* Indexes the body, merging equal corners only between two part or plate boundaries. All of them are multiples of
 * three (vehiclePartsLoad, lightingPlateLoad). */
static bool indexCarBody(CarBody *b)
{
	u32 edge[2*32+4],edges=0;
	const u32 corners=b->source.vcount;
	edge[edges++]=0;
	edge[edges++]=corners;
	for (unsigned i=0;i<b->parts.count;i++) edge[edges++]=b->parts.part[i].first;
	if (b->plateSpan.count) {
		edge[edges++]=b->plateSpan.first;
		edge[edges++]=b->plateSpan.first+b->plateSpan.count;
	}
	qsort(edge,edges,sizeof *edge,compareCorner);
	MeshRange range[2*32+4];
	u32 ranges=0;
	for (u32 i=1;i<edges;i++)
		if (edge[i]>edge[i-1]) range[ranges++]=(MeshRange){edge[i-1],edge[i]-edge[i-1]};
	u16 *light=b->sourceLight;
	b->sourceLight=NULL;
	if (!indexCarMesh(&b->mesh,&b->source,light,range,ranges)) return false;
	if (!b->mesh.light) return true;
	for (unsigned i=0;i<12;i++)
		b->partVertices[i]=b->drawParts[1+i] ? vertexSpan(b->mesh.idx,b->drawParts[1+i]->first,b->drawParts[1+i]->count)
		                                     : (LightingSpan){0,0};
	b->plateVertices=vertexSpan(b->mesh.idx,b->plateSpan.first,b->plateSpan.count);
	return true;
}

/* The end of the run of batches from i = end - 1 that one draw call covers: same blend, culling, texture and part, and
 * corners that follow each other. batchRunEnds of the later batches are already set. */
static u32 joinedRun(const CarBody *b,u32 i,u32 end)
{
	if (end<b->batchCount && (b->batches[i].mode==2)==(b->batches[end].mode==2) &&
	    b->batches[i].twoSided==b->batches[end].twoSided && b->batches[i].texture==b->batches[end].texture &&
	    b->batchWheels[i]==b->batchWheels[end] && b->batchPlate[i]==b->batchPlate[end] &&
	    b->batches[i].first+b->batches[i].count==b->batches[end].first)
		return b->batchRunEnds[end];
	return end;
}

/* Legacy MSRM1/MSRM2 car tables carry no per-material two-sided flag. Match retail 0x8c033d38 -> 0x8c08ecca
 * (qa/evidence/E-P4b-car-culling-and-clipper.md): wheel parts (slots 1..4) and any non-plate batch sharing their
 * texture state are two-sided; everything else is back-face culled. */
static void markLegacyCarTwoSided(CarBody *b)
{
	if (!b->batchCount || b->batches[0].explicitTwoSided) return;
	if (!b->parts.count) {
		for (u32 i=0;i<b->batchCount;i++) b->batches[i].twoSided=true;
		return;
	}
	for (u32 i=0;i<b->batchCount;i++) {
		const unsigned slot=carDrawSlot(b->batchWheels[i]);
		if (slot<1 || slot>=CAR_DISC_FIRST) continue;
		b->batches[i].twoSided=true;
		for (u32 j=0;j<b->batchCount;j++)
			if (!b->batchPlate[j] && b->batches[j].texture==b->batches[i].texture) b->batches[j].twoSided=true;
	}
}

/* The car's pose data and wheel parts, and from the material batches which part slots the car draws. */
static RaceLoadStatus loadBodyParts(CarBody *b,const AssetConfig *assets,const char *vehicleRoot,bool meshOk,bool required,
    const char **error)
{
	char carPosePath[ASSET_ROOT_BYTES+sizeof(assets->vehiclePose)];
	assetPathFrom(vehicleRoot,carPosePath,sizeof carPosePath,assets->vehiclePose[0] ? assets->vehiclePose : "carpose_parts.txt");
	uint32_t poseHash=(uint32_t)strtoul(assets->vehiclePoseFnv,NULL,16);
	b->poseReady=meshOk && carPosePartsLoadChecked(&b->pose,carPosePath,
	    assets->vehiclePoseFnv[0] ? &poseHash : NULL)==0;
	if ((assets->vehiclePose[0] || assets->vehiclePoseFnv[0]) && !b->poseReady) {
		*error = "Could not load declared vehicle pose data. Re-copy the circuit pack";
		return RACE_LOAD_ERROR;
	}
	if (meshOk && vehiclePartsLoad(&b->parts,rootAsset(vehicleRoot,"car_parts.txt"),b->source.vcount)) {
		for (u32 i=0;i<b->batchCount;i++) {
			const VehiclePart *part=vehiclePartForRange(&b->parts,b->batches[i].first,b->batches[i].count);
			if (!part) {
				memset(b->batchWheels,0,sizeof b->batchWheels);
				b->parts.count=0;
				break;
			}
			if (part->radius>0 || part->drawSlot) b->batchWheels[i]=part;
		}
	}
	lightingPlateLoad(rootAsset(vehicleRoot,"models/vehicle_plate.txt"),b->source.vcount,&b->plateSpan);
	markLegacyCarTwoSided(b);
	if (meshOk) b->wheelAtlas=carWheelAtlas(b->batches,b->batchCount,b->source.uv,b->lighting.uvFactor,NULL,b->batchWheels);
	if (meshOk) b->atlas=carAtlasBuild(b->batches,b->batchCount,b->source.uv,b->lighting.uvFactor,NULL);
	/* The material loader admits only contiguous, whole-triangle ranges. */
	unsigned carPartMask=1u<<CAR_BODY;
	memset(b->drawParts,0,sizeof b->drawParts);
	for (u32 end=b->batchCount;end>0;end--) {
		u32 i=end-1;
		unsigned slot=carDrawSlot(b->batchWheels[i]);
		carPartMask|=1u<<slot;
		b->drawParts[slot]=b->batchWheels[i];
		b->batchRunEnds[i]=joinedRun(b,i,end);
	}
	const unsigned requiredCarParts=(1u<<CAR_DISC_FIRST)-1;
	if (required && (b->parts.count != (unsigned)__builtin_popcount(carPartMask) ||
	                 b->parts.part[0].radius != 0 ||
	                 (carPartMask & requiredCarParts) != requiredCarParts)) {
		*error = "Car wheel parts missing or invalid. Re-copy the circuit pack";
		return RACE_LOAD_ERROR;
	}
	b->partMask=carPartMask;
	if (meshOk && !indexCarBody(b)) {
		*error = "Could not prepare the car mesh";
		return RACE_LOAD_ERROR;
	}
	b->lit[0]=(LightingSpan){0,b->mesh.vertices};
	b->litCount=b->directionalCount=1;
	b->triangles=b->mesh.corners/3;
	return RACE_LOAD_OK;
}

RaceLoadStatus renderCarLoadParts(const AssetConfig *assets,const char *vehicleRoot,bool meshOk,bool required,
    const char **error)
{
	own.plateNight=!strcmp(assets->sceneVariant,"night");
	assetPathFrom(vehicleRoot,own.dir,sizeof own.dir,"");
	return loadBodyParts(&own,assets,vehicleRoot,meshOk,required,error);
}

static void freeBody(CarBody *b)
{
	if (b->rear) linearFree(b->rear);
	b->rear=NULL;
	b->atlas=b->wheelAtlas=NULL;
	freeMaterials(b->batches,&b->batchCount);
	freeCarMesh(&b->mesh);
	freeMesh(&b->source);
	free(b->sourceLight);b->sourceLight=NULL;
	lightingFree(&b->lighting);
}

/* One opponent car folder: the body, its textures, wheels and pose, checked against what the folder declares. Glass,
 * highlight, lamps, interior and driver are the player's only. */
static RaceLoadStatus loadRivalBody(CarBody *b,const AssetConfig *assets,const char *dir,bool night,RaceLoadView *loadView,
    RaceLoadControl *load,const char **error)
{
	char path[ASSET_ROOT_BYTES+sizeof(assets->mesh)];
	assetPathFrom(dir,path,sizeof path,assets->mesh);
	uint32_t hash=0;
	MeshLoadResult result=loadMesh(path,&b->source,&hash,load);
	if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	if (result==MESH_LOAD_MEMORY) {*error="Not enough memory for the opponent cars";return RACE_LOAD_ERROR;}
	*error="Could not load an opponent car. Re-copy the pack";
	if (result!=MESH_LOAD_OK ||
	    (assets->vehicleMeshFnv[0] && hash!=(uint32_t)strtoul(assets->vehicleMeshFnv,NULL,16))) return RACE_LOAD_ERROR;
	if (assets->lighting[0]) {
		assetPathFrom(dir,path,sizeof path,assets->lighting);
		if (!loadBodyLighting(b,path)) return RACE_LOAD_ERROR;
	}
	const bool materials=loadBodyMaterials(b,assets,dir,loadView,load);
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	if (!materials) return RACE_LOAD_ERROR;
	b->plateNight=night;
	return loadBodyParts(b,assets,dir,true,true,error);
}

static bool detailPresent(const char *dir)
{
	FILE *f=fopen(rootAsset(dir,"detail/levels.txt"),"rb");
	if (f) fclose(f);
	return f!=NULL;
}

static void freeDetail(DetailCar *d)
{
	for (unsigned i=0;i<CAR_DETAIL_LEVELS;i++) if (d->level[i]) {
		if (d->level[i]->rear) linearFree(d->level[i]->rear);
		free(d->level[i]);
	}
	if (d->batches) freeMaterials(d->batches,&d->batchCount);
	free(d->batches);
	freeCarMesh(&d->mesh);
	lightingFree(&d->lighting);
	freeMaterials(d->lamps.batches,&d->lamps.batchCount);
	freeCarMesh(&d->lamps.mesh);
	freeDriverSet(&d->driver);
	freeMesh(&d->glass);
	freeMesh(&d->hlc);
	reflectionFree(&d->hlcNormals);
	if (d->envReady) C3D_TexDelete(&d->env);
	free(d);
}

/* The batches of one corner range of the detail mesh, appended to a level's model. */
static bool addPiece(CarBody *v,const DetailCar *d,CarDetailSpan span,const VehiclePart *part,u8 plate)
{
	u32 corners=0;
	for (u32 i=0;i<d->batchCount && span.count;i++) {
		const CityBatch *b=&d->batches[i];
		if (b->first<span.first || b->first>=span.first+span.count) continue;
		if (v->batchCount==CAR_BATCHES) return false;
		v->batches[v->batchCount]=*b;   /* the texture stays owned by d->batches */
		v->batchWheels[v->batchCount]=part;
		v->batchPlate[v->batchCount]=plate;
		v->batchCount++;
		corners+=b->count;
	}
	if (corners!=span.count) return false;   /* the range is whole batches */
	if (span.count) {
		/* Combine adjacent transfers only within a lighting group. Flat parts
		 * keep their own tint ranges even when they share a single copy. */
		LightingSpan piece=vertexSpan(d->mesh.idx,span.first,span.count);
		LightingSpan *last=v->litCount>v->directionalCount ? &v->lit[v->litCount-1] : NULL;
		if (last && last->first+last->count==piece.first) last->count+=piece.count;
		else v->lit[v->litCount++]=piece;
	}
	v->triangles+=span.count/3;
	return true;
}

static bool buildLevel(CarBody *v,const DetailCar *d,const CarDetailLevel *l,bool night)
{
	v->mesh=d->mesh;
	v->atlas=d->atlas;
	v->wheelAtlas=d->wheelAtlas;
	v->lighting=d->lighting;
	v->plateNight=night;
	bool ok=true;
	for (unsigned slot=0;ok && slot<CAR_DETAIL_SLOTS;slot++) {
		const CarDetailPart *p=&l->part[slot];
		if (!p->corners.count) continue;
		VehiclePart *out=&v->parts.part[v->parts.count++];
		*out=(VehiclePart){p->corners.first,p->corners.count,p->x,p->y,p->z,p->radius,slot && (slot-1)%4<2,slot};
		v->partMask|=1u<<slot;
		if (slot) {
			v->drawParts[slot]=out;
			v->partVertices[slot-1]=vertexSpan(d->mesh.idx,p->corners.first,p->corners.count);
		}
		ok=addPiece(v,d,p->corners,slot ? out : NULL,0);
		if (ok && !slot) {
			/* The pieces drawn with the body's transform: night parts and the number plate. */
			if (night && l->night.count) ok=addPiece(v,d,l->night,NULL,0);
			v->directionalCount=v->litCount;
			for (unsigned side=0;ok && side<2;side++)
				if (l->plate[side].count) ok=addPiece(v,d,l->plate[side],NULL,(u8)(1+side));
		}
	}
	/* The night plate colour covers both plates: they follow each other in the mesh. */
	const CarDetailSpan *f=&l->plate[0],*r=&l->plate[1];
	if (f->count && r->count && f->first+f->count==r->first) v->plateVertices=vertexSpan(d->mesh.idx,f->first,f->count+r->count);
	else if (f->count || r->count) v->plateVertices=vertexSpan(d->mesh.idx,f->count ? f->first : r->first,f->count+r->count);
	markLegacyCarTwoSided(v);
	for (u32 end=v->batchCount;ok && end>0;end--) v->batchRunEnds[end-1]=joinedRun(v,end-1,end);
	return ok;
}

/* The mesh, lighting, textures and level models of <dir>/detail/. */
static RaceLoadStatus loadDetail(DetailCar *d,int slot,const AssetConfig *assets,const char *dir,bool night,RaceLoadView *loadView,
    RaceLoadControl *load,const char **error)
{
	static const char *const bad="Could not load an opponent car's detail levels. Re-copy the pack";
	static const char *const full="Not enough memory for the opponent cars";
	*error=bad;
	char root[ASSET_ROOT_BYTES];
	assetPathFrom(dir,root,sizeof root,"detail/");
	char *text=malloc(8192);
	if (!text) {*error=full;return RACE_LOAD_ERROR;}
	FILE *f=fopen(rootAsset(root,"levels.txt"),"rb");
	size_t size=f ? fread(text,1,8192,f) : 0;
	bool read=f && !ferror(f) && size<8192;
	if (f) fclose(f);
	const char *why=read ? carDetailParse(&d->file,text,size) : "unreadable";
	free(text);
	if (!why && (strcmp(d->file.ident,assets->vehicleId) || d->file.paint!=atoi(assets->vehiclePaintSlot)))
		why="of another car or paint";
	if (why) {diagLog("OPPONENT DETAIL bad %slevels.txt: %s",root,why);return RACE_LOAD_ERROR;}

	CpuMesh source={0};
	MeshLoadResult result=loadMesh(rootAsset(root,"models/levels.msh"),&source,NULL,load);
	if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {freeMesh(&source);return RACE_LOAD_CANCELLED;}
	if (result!=MESH_LOAD_OK || source.vcount!=d->file.corners ||
	    !lightingLoad(&d->lighting,rootAsset(root,"models/levels_lighting.bin"),source.vcount)) {
		freeMesh(&source);
		if (result==MESH_LOAD_MEMORY) *error=full;
		return RACE_LOAD_ERROR;
	}
	for (u32 i=0;i<source.vcount;i++) {
		VehicleLightCorner c=d->lighting.corners[i];
		source.uv[i]=(fuv){(s16)lroundf(c.u*d->lighting.uvFactor),(s16)lroundf((1-c.v)*d->lighting.uvFactor)};
	}
	d->batches=calloc(DETAIL_BATCHES,sizeof *d->batches);
	MeshRange *ranges=malloc(DETAIL_BATCHES*sizeof *ranges);
	u16 *light=lightIndices(&d->lighting);
	free(d->lighting.corners);
	d->lighting.corners=NULL;
	if (!d->batches || !ranges || !light) {freeMesh(&source);free(ranges);free(light);*error=full;return RACE_LOAD_ERROR;}
	const bool materials=loadMaterials(root,rootAsset(root,"car_materials.txt"),NULL,source.vcount,d->batches,
	    DETAIL_BATCHES,&d->batchCount,true,false,loadView,LOAD_VIEW_CAR_TEXTURES,load,NULL);
	if (!pollRaceLoad(load) || !materials) {
		freeMesh(&source);free(ranges);free(light);
		return pollRaceLoad(load) ? RACE_LOAD_ERROR : RACE_LOAD_CANCELLED;
	}
	d->wheelAtlas=carWheelAtlas(d->batches,d->batchCount,source.uv,d->lighting.uvFactor,&d->file,NULL);
	d->atlas=carAtlasBuild(d->batches,d->batchCount,source.uv,d->lighting.uvFactor,&d->file);
	/* Keep each folder's own mesh, lighting, suit and registration. Finalise
	 * texture pointers before any level copies the material table. */
	for (int k=0;k<slot;k++) {
		const DetailCar *owner=detailCars[k];
		if (!owner || owner->batchCount!=d->batchCount || strcmp(owner->file.model,d->file.model)) continue;
		u32 saved=carShareTextures(d->batches,owner->batches,d->batchCount,&d->atlas,&d->wheelAtlas);
		if (saved) diagLog("OPPONENT TEXTURES slot=%d owner=%d shared_bytes=%lu",slot+1,k+1,(unsigned long)saved);
	}
	for (u32 i=0;i<d->batchCount;i++) ranges[i]=(MeshRange){d->batches[i].first,d->batches[i].count};
	const bool indexed=indexCarMesh(&d->mesh,&source,light,ranges,d->batchCount);   /* consumes source and light */
	free(ranges);
	if (!indexed) return RACE_LOAD_ERROR;

	CarPoseParts pose;
	if (carPosePartsLoadChecked(&pose,rootAsset(root,"carpose_parts.txt"),NULL)!=0) return RACE_LOAD_ERROR;
	for (unsigned i=0;i<CAR_DETAIL_LEVELS;i++) {
		CarBody *v=calloc(1,sizeof *v);
		d->level[i]=v;
		if (!v) {*error=full;return RACE_LOAD_ERROR;}
		v->pose=pose;
		v->poseReady=true;
		if (!buildLevel(v,d,&d->file.level[i],night)) return RACE_LOAD_ERROR;
	}

	if (d->file.glassCorners) {
		result=loadMesh(rootAsset(root,"models/glass.msh"),&d->glass,NULL,load);
		if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (result==MESH_LOAD_MEMORY) *error=full;
		if (result!=MESH_LOAD_OK || d->glass.vcount!=d->file.glassCorners ||
		    !setupBufInfo(&d->glassBufs,d->glass.pos,d->glass.uv,d->glass.col,d->glass.vcount)) return RACE_LOAD_ERROR;
	}
	if (d->file.hlcCorners) {
		result=loadMesh(rootAsset(root,"models/hlc.msh"),&d->hlc,NULL,load);
		if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (result==MESH_LOAD_MEMORY) *error=full;
		if (result!=MESH_LOAD_OK || d->hlc.vcount!=d->file.hlcCorners ||
		    R_FAILED(GSPGPU_FlushDataCache(d->hlc.pos,d->hlc.vcount*sizeof(fpos))) ||
		    R_FAILED(GSPGPU_FlushDataCache(d->hlc.col,d->hlc.vcount*sizeof(fcol))) ||
		    !reflectionLoad(&d->hlcNormals,rootAsset(root,"models/hlc.nrm"),d->hlc.vcount)) return RACE_LOAD_ERROR;
		bool ranged=true;
		d->envReady=loadTexf(rootAsset(root,"textures/env.tex"),&d->env,&ranged,load);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!d->envReady) return RACE_LOAD_ERROR;
	}
	FILE *lamps=fopen(rootAsset(root,"models/lamps_parts.txt"),"rb");
	if (lamps) {
		fclose(lamps);
		char path[ASSET_ROOT_BYTES+32];
		assetPathFrom(root,path,sizeof path,"models/lamps.msh");
		const char *lampError=NULL;
		const RaceLoadStatus status=loadLampSet(&d->lamps,root,path,"models/lamps_parts.txt","models/lamps_lighting.bin",
		    "models/lamps_materials.txt",loadView,load,&lampError);
		if (status!=RACE_LOAD_OK) return status;
	}
	if (d->file.driverCorners) {
		const RaceLoadStatus status=loadDriverSet(&d->driver,root,&d->file,loadView,load,error);
		if (status!=RACE_LOAD_OK) return status;
	}
	*error=NULL;
	return RACE_LOAD_OK;
}

/* What differs between two cars of one folder: the registration, the roof and the reflection's moving coordinates. */
static RaceLoadStatus loadRivalSlot(int k,const AiField *field,const DetailCar *d,RaceLoadControl *load,const char **error)
{
	char name[48];
	const uint32_t key=carDetailPlateKey(field->plate[k]);
	rivals[k].roof=field->roof[k];
	if (d->driver.bodyBatchCount) {
		/* D41. One car folder may serve several grid slots. The baked
		 * driver remains the fallback for packs without the shared suits. */
		const char letter=carDetailDriverLetter(k+1,false);
		if (letter=='A') snprintf(name,sizeof name,"player_driver/textures/driver_body.tex");
		else snprintf(name,sizeof name,"player_driver/textures/driver_%c.tex",letter);
		const char *path=rootAsset(SD_ROOT,name);
		FILE *probe=fopen(path,"rb");
		if (probe) {
			fclose(probe);
			bool ranged=true;
			rivals[k].suitReady=loadTexf(path,&rivals[k].suit,&ranged,load);
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
			if (!rivals[k].suitReady || !ranged) {
				*error="Could not load an opponent driver's texture. Re-copy the pack";
				return RACE_LOAD_ERROR;
			}
			diagLog("OPPONENT DRIVER slot=%d variant=%c",k+1,letter);
		}
	}
	bool fellBack=false;
	for (unsigned side=0;side<2;side++) {
		snprintf(name,sizeof name,"detail/plates/%08lx_%c.tex",(unsigned long)key,side ? 'r' : 'f');
		bool ranged=true;
		rivals[k].plateReady[side]=loadTexf(rootAsset(d->dir,name),&rivals[k].plate[side],&ranged,load);
		if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		if (!rivals[k].plateReady[side] && key!=carDetailPlateKey("")) {   /* D45: this plate's texture is missing: the folder's blank plate */
			if (!fellBack) diagLog("OPPONENT PLATE fallback slot=%d car=%s key=%08lx",k+1,field->assets[k].vehicleId,(unsigned long)key);
			fellBack=true;
			snprintf(name,sizeof name,"detail/plates/%08lx_%c.tex",(unsigned long)carDetailPlateKey(""),side ? 'r' : 'f');
			ranged=true;
			rivals[k].plateReady[side]=loadTexf(rootAsset(d->dir,name),&rivals[k].plate[side],&ranged,load);
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
		}
		if (!rivals[k].plateReady[side]) {
			*error="Could not load an opponent car's number plate. Re-copy the pack";
			return RACE_LOAD_ERROR;
		}
	}
	if (d->hlc.vcount) {
		rivals[k].hlcUv=linearAlloc(d->hlc.vcount*sizeof(fuv));
		if (!rivals[k].hlcUv || !describeBufInfo(&rivals[k].hlcBufs,d->hlc.pos,rivals[k].hlcUv,d->hlc.col)) {
			*error="Not enough memory for the opponent cars";
			return RACE_LOAD_ERROR;
		}
	}
	return RACE_LOAD_OK;
}

static RaceLoadStatus loadRivalDetail(int k,const AiField *field,bool night,RaceLoadView *loadView,RaceLoadControl *load,
    const char **error)
{
	const char *dir=field->dir[k];
	for (int j=0;j<k;j++) if (rivalDetail[j] && !strcmp(rivalDetail[j]->dir,dir)) {
		rivalDetail[k]=rivalDetail[j];
#ifdef MSR_HOST_SCREEN_TEXT
		diagLog("OPPONENT SHARED slot=%d owner=%d car=%s paint=%s",k+1,j+1,
		        field->assets[k].vehicleId,field->assets[k].vehiclePaintSlot);
#endif
		break;
	}
	if (!rivalDetail[k]) {
		const u32 before=linearSpaceFree();
		DetailCar *d=calloc(1,sizeof *d);
		if (!d) {*error="Not enough memory for the opponent cars";return RACE_LOAD_ERROR;}
		detailCars[k]=d;
		snprintf(d->dir,sizeof d->dir,"%s",dir);
		const RaceLoadStatus status=loadDetail(d,k,&field->assets[k],dir,night,loadView,load,error);
		if (status!=RACE_LOAD_OK) return status;
		rivalDetail[k]=d;
		diagLog("OPPONENT CAR slot=%d car=%s paint=%s model=%s levels=%lu,%lu,%lu,%lu vertices=%lu linear_bytes=%lu",k+1,
		        field->assets[k].vehicleId,field->assets[k].vehiclePaintSlot,d->file.model,
		        (unsigned long)d->level[0]->triangles,(unsigned long)d->level[1]->triangles,
		        (unsigned long)d->level[2]->triangles,(unsigned long)d->level[3]->triangles,
		        (unsigned long)d->mesh.vertices,(unsigned long)(before-linearSpaceFree()));
	}
	return loadRivalSlot(k,field,rivalDetail[k],load,error);
}

/* Each opponent's own car, one load per folder; a car the player drives too is the player's body. Never fewer cars:
 * one that cannot be loaded stops the race load with the reason. */
RaceLoadStatus renderCarLoadRivals(const AiField *field,RaceLoadView *loadView,RaceLoadControl *load,const char **error)
{
	for (int k=0;k<field->count && k<RACE_CARS_MAX-1;k++) {
		const char *dir=field->dir[k];
		if (!dir[0]) continue;   /* developer roster: the player's model */
		renderAssetsMemoryReset();
		if (detailPresent(dir)) {
			const RaceLoadStatus status=loadRivalDetail(k,field,own.plateNight,loadView,load,error);
			if (status!=RACE_LOAD_OK) {
				if (status==RACE_LOAD_ERROR && renderAssetsMemoryFailed()) *error="Not enough memory for the opponent cars";
				diagLog("OPPONENT CAR failed slot=%d car=%s paint=%s linear_free=%lu: %s",k+1,field->assets[k].vehicleId,
				        field->assets[k].vehiclePaintSlot,(unsigned long)linearSpaceFree(),
				        status==RACE_LOAD_ERROR ? *error : "cancelled");
				return status;
			}
			continue;
		}
		/* An older pack: the full model at every distance, and no lamps or glass. */
		diagLog("OPPONENT DETAIL none slot=%d car=%s: run tools/add_car_detail.py on the pack",k+1,field->assets[k].vehicleId);
		if (!strcmp(dir,own.dir)) continue;
		const CarBody *shared=NULL;
		for (int j=0;j<k;j++) if (rivalBody[j] && !strcmp(rivalBody[j]->dir,dir)) shared=rivalBody[j];
		if (shared) {rivalBody[k]=shared;continue;}
		const u32 before=linearSpaceFree();
		CarBody *b=calloc(1,sizeof *b);
		if (!b) {*error="Not enough memory for the opponent cars";return RACE_LOAD_ERROR;}
		rivalBodies[k]=b;
		snprintf(b->dir,sizeof b->dir,"%s",dir);
		const RaceLoadStatus status=loadRivalBody(b,&field->assets[k],dir,own.plateNight,loadView,load,error);
		if (status!=RACE_LOAD_OK) {
			if (status==RACE_LOAD_ERROR && renderAssetsMemoryFailed()) *error="Not enough memory for the opponent cars";
			diagLog("OPPONENT CAR failed slot=%d car=%s paint=%s linear_free=%lu: %s",k+1,field->assets[k].vehicleId,
			        field->assets[k].vehiclePaintSlot,(unsigned long)linearSpaceFree(),status==RACE_LOAD_ERROR ? *error : "cancelled");
			return status;
		}
		rivalBody[k]=b;
		diagLog("OPPONENT CAR slot=%d car=%s paint=%s model=%s triangles=%lu vertices=%lu linear_bytes=%lu",k+1,
		        field->assets[k].vehicleId,field->assets[k].vehiclePaintSlot,field->assets[k].vehicleRenderModel,
		        (unsigned long)(b->mesh.corners/3),(unsigned long)b->mesh.vertices,(unsigned long)(before-linearSpaceFree()));
	}
	*error=NULL;
	return RACE_LOAD_OK;
}

/* The model a car of this slot is drawn with at a detail level; without detail levels, its full model. */
static const CarBody *bodyOf(unsigned slot,int level)
{
	if (rivalDetail[slot]) {
		if (level<CAR_DETAIL_FIRST) level=CAR_DETAIL_FIRST;
		if (level>CAR_DETAIL_LAST) level=CAR_DETAIL_LAST;
		return rivalDetail[slot]->level[level-CAR_DETAIL_FIRST];
	}
	return rivalBody[slot] ? rivalBody[slot] : &own;
}

bool renderCarSetOpponents(bool meshReady,int count)
{
	/* Only the New model can run the lighting worker. Without a staging
	 * buffer, renderCarDrawOpponents tints directly on the main thread. */
	bool newModel=false;
	const bool stage=meshReady && count>0 && R_SUCCEEDED(APT_CheckNew3DS(&newModel)) && newModel;
	u32 triangles=0,colourBytes=0,stagedBytes=0;
	for (int k=0;meshReady && k<count && k<RACE_CARS_MAX-1;k++) {
		const CarBody *body=bodyOf((unsigned)k,CAR_DETAIL_FIRST);
		const CarMesh *mesh=&body->mesh;
		opponentColours[k]=linearAlloc(mesh->vertices*sizeof(fcol));
		if (!opponentColours[k]) return false;
		memcpy(opponentColours[k],mesh->col,mesh->vertices*sizeof(fcol));
		if (!describeCarBufs(&opponentBufs[k],mesh,opponentColours[k]) ||
		    R_FAILED(GSPGPU_FlushDataCache(opponentColours[k],mesh->vertices*sizeof(fcol)))) return false;
		const u32 bytes=mesh->vertices*sizeof(fcol);
		opponentStaging[k]=stage ? malloc(bytes) : NULL;
		colourBytes+=bytes;
		if (opponentStaging[k]) stagedBytes+=bytes;
		triangles+=body->triangles;
	}
	if (meshReady && count)
		diagLog("OPPONENT CARS count=%d player_triangles=%lu opponent_triangles=%lu linear_free=%lu "
		        "colour_bytes=%lu staged_bytes=%lu",count,(unsigned long)(own.mesh.corners/3),
		        (unsigned long)triangles,(unsigned long)linearSpaceFree(),(unsigned long)colourBytes,(unsigned long)stagedBytes);
	return true;
}

/* ------------------------------------------------------------------ poses, lighting and boxes */

/* Scene world light, global 0x8c1147b4. Reset to (1,1,1) at 0x8c03b3fc and never written by the chase camera 0x8c0780b4, so it
 * is constant in a race (lanes/r2-lighting/README.md, receipts/setter-oracle.json). Only the showroom/menu car cameras (0x8c0b018c
 * and siblings) store lightProfileFromSpin(wheel 0 spin = car+0x7c): a display scene calls renderCarSetWorldLight. The value
 * lives in light_profile.c (lightWorld) so a host test can reach it. */
void renderCarSetWorldLight(float spin){lightWorldSetFromSpin(spin);}
void renderCarResetWorldLight(void){lightWorldReset();}

static bool prepareVehicleLighting(const CarBody *b,float yaw,const float *posedBody,u8 values[VEHICLE_LIGHT_VALUES],float side[2])
{
	if (!b->lighting.count) return false;
	/* Normals use source palette directions. A posed car has its axes already. */
	float object[16]={0};
	if (posedBody) {
		for (unsigned axis=0;axis<3;axis++)
			for (unsigned component=0;component<3;component++)
				object[axis*4+component]=posedBody[axis*4+component]*(axis==1 ? 1.0f : -1.0f);
	} else {
		const float c=cosf(yaw),s=sinf(yaw);
		object[0]=-c;object[2]=s;object[5]=1.0f;object[8]=-s;object[10]=-c;
	}
	float table[256];
	if (!lightingBuild(b->lighting.directions,object,lightWorld(),table)) return false;
	for (unsigned i=0;i<256;i++) values[i]=carLightByte(table[i]);
	values[256]=255;
	side[0]=table[136];side[1]=table[8];   /* left and right wheels, 0x8c038086 */
	return true;
}

static inline void applyPalette(fcol *colours,const u16 *light,const u8 rgba[][4],LightingSpan span)
{
	_Static_assert(sizeof(fcol)==4,"GPU car colour layout");
	for (u32 i=span.first;i<span.first+span.count;i++)
		memcpy(colours+i,rgba[light[i]],sizeof *colours);
}

/* face is the road colour under the car (car+0x3d0, qa/evidence/E9b-ground-colour.md); white without it. */
static void writeVehicleLighting(const CarMesh *mesh,const u8 values[VEHICLE_LIGHT_VALUES],
                                 u32 face,fcol *colours,bool *commandListOnly)
{
	u8 rgba[VEHICLE_LIGHT_VALUES][4];
	if (!mesh->light) return;
	lightingTint(face,values,rgba);
	applyPalette(colours,mesh->light,rgba,(LightingSpan){0,mesh->vertices});
	flushRenderRange(commandListOnly,colours,mesh->vertices*sizeof(fcol));
}

/* The car mesh: body colour, then wheels, discs, calipers and the night number plate with their own face colour
 * (qa/evidence/E9b-ground-colour.md). */
static void tintCar(const CarBody *b,const CarFrameDraw *draw,u32 face,fcol *colours)
{
	u8 rgba[VEHICLE_LIGHT_VALUES][4];
	if (!b->mesh.light) return;
	lightingTint(face,draw->lighting,rgba);
	for (unsigned s=0;s<b->directionalCount;s++)
		applyPalette(colours,b->mesh.light,rgba,b->lit[s]);
	lightingCarParts(b->mesh.vertices,face,draw->wheelSide,draw->record,b->partVertices,b->plateVertices,
	                 b->plateNight,(u8 (*)[4])colours);
}

static void writeCarLighting(const CarBody *b,const CarFrameDraw *draw,u32 face,fcol *colours,bool *commandListOnly)
{
	if (!b->mesh.light) return;
	tintCar(b,draw,face,colours);
	for (unsigned s=0;s<b->litCount;s++)
		flushRenderRange(commandListOnly,colours+b->lit[s].first,b->lit[s].count*sizeof(fcol));
}

static CarDrawBounds boundCarMesh(const CarBody *b)
{
	CarDrawBounds bounds={0};
	if (!b->batchCount) {
		bounds.local[CAR_BODY]=bounds.preview=boundDrawIndexed(b->mesh.vtx,sizeof *b->mesh.vtx,b->mesh.idx,b->mesh.corners);
		bounds.partMask=1u<<CAR_BODY;
		bounds.previewReady=true;
		return bounds;
	}
	float pivotRadius=0.0f;
	for (u32 i=0;i<b->batchCount;i++) {
		const CityBatch *batch=&b->batches[i];
		const VehiclePart *wheel=b->batchWheels[i];
		unsigned part=carDrawSlot(wheel);
		DrawBounds range=boundDrawIndexed(b->mesh.vtx,sizeof *b->mesh.vtx,b->mesh.idx+batch->first,batch->count);
		if (bounds.partMask & (1u<<part)) includeDrawBounds(&bounds.local[part],&range);
		else bounds.local[part]=range;
		if (bounds.partMask) includeDrawBounds(&bounds.preview,&range);
		else bounds.preview=range;
		bounds.partMask|=1u<<part;
		if (wheel) pivotRadius=fmaxf(pivotRadius,hypotf(hypotf(wheel->x,wheel->y),wheel->z));
	}
	if (bounds.partMask & ~(1u<<CAR_BODY)) {
		/* Rotating v about p gives R*v + (p - R*p), so the displacement of the origin is at most 2*|p|. */
		const DrawBounds *box=&bounds.preview;
		float x=fmaxf(fabsf(box->minimum.x),fabsf(box->maximum.x));
		float y=fmaxf(fabsf(box->minimum.y),fabsf(box->maximum.y));
		float z=fmaxf(fabsf(box->minimum.z),fabsf(box->maximum.z));
		float radius=hypotf(hypotf(x,y),z)+2.0f*pivotRadius;
		if (!isfinite(radius)) return bounds;
		bounds.preview=(DrawBounds){{-radius,-radius,-radius},{radius,radius,radius},radius};
	}
	bounds.previewReady=true;
	return bounds;
}

/* The optional index list is built only after the resident textures
 * have moved. Wheel and transparent runs stay on the normal path. */
static bool rearCandidate(const CarBody *b,u32 i)
{
	return !b->batchWheels[i] && !b->batches[i].twoSided && b->batches[i].mode!=2;
}

static void prepareRear(CarBody *b,CarRearView view)
{
	if (!b || b->rear || !b->batchCount || !b->mesh.idx || !b->mesh.vtx) return;
	u32 corners=0;
	for (u32 i=0;i<b->batchCount;i++) if (rearCandidate(b,i)) {
		if (b->batches[i].count>65535u-corners) return;
		corners+=b->batches[i].count;
	}
	const size_t bytes=sizeof(RearList)+sizeof(MeshRange)*b->batchCount+corners*sizeof(u16);
	if (corners<96 || linearSpaceFree()<(4u<<20)+bytes) return;
	RearList *list=malloc(bytes);
	if (!list) return;
	memset(list,0,sizeof *list+sizeof(MeshRange)*b->batchCount);
	list->view=view;
	u16 *index=(u16 *)(list->range+b->batchCount),*dst=index;
	for (u32 i=0;i<b->batchCount;i=b->batchRunEnds[i]) if (rearCandidate(b,i)) {
		const CityBatch *last=&b->batches[b->batchRunEnds[i]-1];
		const u32 first=b->batches[i].first,end=last->first+last->count;
		u16 *start=dst;
		for (u32 j=first;j<end;j+=3) {
			const u16 *tri=b->mesh.idx+j;
			const CarVtx *v=b->mesh.vtx;
			if (carFacesAway(view,v[tri[0]].pos,v[tri[1]].pos,v[tri[2]].pos)) continue;
			*dst++=tri[0]; *dst++=tri[1]; *dst++=tri[2];
		}
		if ((u32)(dst-start)==end-first) dst=start;
		else {
			list->range[i]=(MeshRange){1+(u32)(start-index),(u32)(dst-start)};
			list->omitted+=end-first-(u32)(dst-start);
		}
	}
	/* Keep only changed runs in scarce GPU-readable memory. */
	const size_t used=sizeof *list+sizeof(MeshRange)*b->batchCount+(dst-index)*sizeof(u16);
	RearList *out=list->omitted>=96 ? linearAlloc(used) : NULL;
	if (out) memcpy(out,list,used);
	free(list);
	if (!out) return;
	out->index=(const u16 *)(out->range+b->batchCount);
	if (R_FAILED(GSPGPU_FlushDataCache(out,used))) {
		linearFree(out);
		return;
	}
	if (!b->bounds.previewReady) b->bounds=boundCarMesh(b);
	b->rear=out;
}

void renderCarPrepareRear(void)
{
	/* These are optimization regions in car coordinates. A view outside
	 * its region always submits the original complete model. */
	prepareRear(&own,(CarRearView){3.9f,6.35f,0.08f,0.12f,0.42f});
	const CarRearView near={5.0f,18.75f,0.56f,-0.07f,0.30f},far={14.0f,30.0f,0.32f,-0.06f,0.18f};
	for (int k=0;k<RACE_CARS_MAX-1;k++) {
		prepareRear(rivalBodies[k],near);
		if (detailCars[k]) {
			prepareRear(detailCars[k]->level[0],near);
			prepareRear(detailCars[k]->level[1],far);
		}
	}
}

static void makeCarModelViews(CarModelViews *out,const CarBody *b,const C3D_Mtx *view,const uint8_t *record,
                              float x,float y,float z,float yaw)
{
	out->posed=record && b->poseReady;
	if (out->posed) {
		CarPose pose;
		carPoseBuild(record,&b->pose,&pose);
		/* CarPose stores a Citro3D matrix. Reflection helpers take the
		 * world-space local axes followed by the origin. */
		for (unsigned axis=0;axis<4;axis++)
			for (unsigned component=0;component<4;component++)
				out->posedBody[axis*4+component]=pose.body[component*4+3-axis];
		for (unsigned part=0;part<CAR_DRAW_PARTS;part++) {
			if (part!=CAR_BODY && !(b->partMask & (1u<<part))) continue;
			C3D_Mtx model;
			if (part<CAR_DISC_FIRST) {
				memcpy(model.m,part==CAR_BODY ? pose.body : pose.wheel[part-1],sizeof model.m);
			} else {
				const VehiclePart *attachment=b->drawParts[part];
				const float origin[3]={attachment->x,attachment->y,attachment->z};
				const float *wheelPose=part<CAR_CALIPER_FIRST ? pose.spinWorld[part-CAR_DISC_FIRST] :
				                                                  pose.steerWorld[part-CAR_CALIPER_FIRST];
				carPoseMeshMatrix(wheelPose,origin,model.m);
			}
			Mtx_Multiply(&out->part[part],view,&model);
		}
	} else {
		out->part[CAR_BODY]=*view;
		Mtx_Translate(&out->part[CAR_BODY],x,y,z,true);
		Mtx_RotateY(&out->part[CAR_BODY],yaw,true);
	}
}

static bool transformDrawBounds(DrawBounds *out,const DrawBounds *local,const C3D_Mtx *modelView)
{
	float low[3],high[3],scale=0.0f;
	for (unsigned axis=0;axis<3;axis++) {
		C3D_FVec r=modelView->r[axis];
		float x0=r.x*local->minimum.x,x1=r.x*local->maximum.x;
		float y0=r.y*local->minimum.y,y1=r.y*local->maximum.y;
		float z0=r.z*local->minimum.z,z1=r.z*local->maximum.z;
		low[axis]=fminf(x0,x1)+fminf(y0,y1)+fminf(z0,z1)+r.w;
		high[axis]=fmaxf(x0,x1)+fmaxf(y0,y1)+fmaxf(z0,z1)+r.w;
		float inputScale=(fabsf(r.x)+fabsf(r.y)+fabsf(r.z))*local->scale+fabsf(r.w);
		if (!isfinite(low[axis]) || !isfinite(high[axis]) || !isfinite(inputScale)) return false;
		scale=fmaxf(scale,inputScale);
	}
	*out=(DrawBounds){{low[0],low[1],low[2]},{high[0],high[1],high[2]},scale};
	return true;
}

static bool carBoundsInView(DrawBounds *viewBounds,const CarDrawBounds *bounds,const CarModelViews *modelViews)
{
	if (!modelViews->posed)
		return bounds->previewReady && transformDrawBounds(viewBounds,&bounds->preview,&modelViews->part[CAR_BODY]);
	bool ready=false;
	for (unsigned part=0;part<CAR_DRAW_PARTS;part++) {
		if (!(bounds->partMask & (1u<<part))) continue;
		DrawBounds placed;
		if (!transformDrawBounds(&placed,&bounds->local[part],&modelViews->part[part])) return false;
		if (ready) includeDrawBounds(viewBounds,&placed);
		else *viewBounds=placed;
		ready=true;
	}
	return ready;
}

/* ------------------------------------------------------------------ drawing */

/* Environment-mapped glass: corners [first, first + count) of a mesh, with their moving coordinates written to uv. */
static void drawReflection(RenderState *rs,const C3D_Tex *environment,fuv *uvOut,C3D_BufInfo *buffers,
                           const ReflectionNormals *normals,u32 first,u32 count,const float right[3],const float forward[3],
                           const float phase[2],const C3D_Mtx *mv,int intensity,bool *commandListOnly)
{
	/* Right and forward are negated by carPoseMeshMatrix. The stored normal
	 * negates X and Z, so undo the unmatched sign on Y once per batch. */
	const float x[3]={right[0],-right[1],right[2]},z[3]={forward[0],-forward[1],forward[2]};
	for (u32 i=first;i<first+count;i++) {
		float uv[2];reflectionUv(normals->xyz+3*i,x,z,phase[0],phase[1],uv);
		uvOut[i]=(fuv){carReflectionCoord(uv[0]),carReflectionCoord(1-uv[1])};
	}
	flushRenderRange(commandListOnly,uvOut+first,count*sizeof(fuv));
	C3D_SetBufInfo(buffers);
	renderSetModelView(rs->locModelView,mv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/4096,1.0f/4096,1.0f/4096,1.0f/4096);
	setTexEnv();
	if (intensity>=0) {
		C3D_TexEnv *env=C3D_GetTexEnv(0);
		C3D_TexEnvColor(env,(u32)intensity*0x010101u);
		C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,GPU_TEXTURE0,0);
	}
	C3D_TexBind(0,(C3D_Tex *)environment);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
	/* Source CW cull: keep counter-clockwise faces. */
	C3D_CullFace(GPU_CULL_BACK_CCW);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE,GPU_ONE,GPU_ONE);
	C3D_DrawArrays(GPU_TRIANGLES,first,count);
}

/* The shade is uniform across a pane. A constant avoids rewriting and
 * flushing the colour stream every frame. */
static void drawWindowShade(RenderState *rs,const C3D_Mtx *mv,C3D_BufInfo *buffers,u32 count,u8 grey)
{
	if (!count || !grey) return;
	renderSetModelView(rs->locModelView,mv);
	C3D_SetBufInfo(buffers);
	C3D_TexEnv *env=C3D_GetTexEnv(0);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,0,0);
	C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
	C3D_TexEnvColor(env,grey*0x010101u);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
	C3D_CullFace(GPU_CULL_BACK_CCW);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ZERO,GPU_ONE_MINUS_SRC_COLOR,GPU_ZERO,GPU_ONE);
	C3D_DrawArrays(GPU_TRIANGLES,0,count);
}

static void drawBodyHighlight(RenderState *rs,const float object[16],C3D_FVec eye,u8 strength,const C3D_Mtx *mv,
                              bool *commandListOnly)
{
	float camera[3]={eye.x,eye.y,eye.z};
	/* Retained executable default world light (1,1,1), normalized and local: constant in a race because the chase camera never
	 * writes 0x8c1147b4 (see renderCarSetWorldLight). */
	const float unit=0.57735026919f;
	float light[3],basis[9];
	for (unsigned axis=0;axis<3;axis++) {
		const float *row=object+4*axis;
		light[axis]=(row[0]+row[1]+row[2])*unit;
	}
	if (!reflectionHighlightBasis(object,camera,light,basis)) return;
	stats.highlightBasisFrames++;
	stats.highlightEligibleCorners+=highlightMesh.vcount;
	C3D_Mtx biased=rs->projection;
	/* Perspective depth a+b/z: scale only b, preserving screen X/Y and a. */
	biased.r[2].w*=1.002f;
	renderSetProjection(rs->locProjection,&biased);
	renderSetModelView(rs->locModelView,mv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/4096,1.0f/4096,1.0f/4096,1.0f/4096);
	C3D_SetAttrInfo(&highlightAttrs);C3D_SetBufInfo(&highlightBufs);
	setTexEnv();C3D_TexBind(0,&highlightTexture);
	C3D_AlphaTest(false,GPU_ALWAYS,0);C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
	C3D_CullFace(GPU_CULL_BACK_CCW);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE,GPU_ONE,GPU_ONE);
	u32 selected=0,corners=0,prepared=0;
	for (u32 i=0;i<highlightGroups.count;i++) {
		const HighlightGroup group=highlightGroups.groups[i];
		if (!group.count || !highlightSelected(&highlightGroups,i,basis)) continue;
		u32 corner=group.first;
		for (;corner<group.first+group.count;corner++) {
			float output[3];reflectionHighlightVertex(basis,highlightNormals.xyz+3*corner,output);
			highlightMesh.uv[corner]=(fuv){carReflectionCoord(output[1]),carReflectionCoord(1-output[2])};
			/* Clamp intensity before multiplying RGB, with independent face alpha. */
			float intensity=carLightUnit(output[0]);
			float rgb=strength*intensity;highlightColours[corner]=(HighlightColour){rgb,rgb,rgb,255};
		}
		prepared+=corner-group.first;
		/* The strips are whole triangles, so their corners listed one after another draw as one triangle list. */
		if (highlightIndices)
			for (u32 k=0;k<group.count;k++) highlightIndices[corners+k]=(u16)(group.first+k);
		else C3D_DrawArrays(GPU_TRIANGLES,group.first,group.count);
		selected++;
		corners+=group.count;
	}
	/* Draw calls record ranges. The queue starts at FrameEnd after cache writeback. */
	if (highlightIndices && corners) {
		flushRenderRange(commandListOnly,highlightIndices,corners*sizeof(*highlightIndices));
		C3D_DrawElements(GPU_TRIANGLES,corners,C3D_UNSIGNED_SHORT,highlightIndices);
	}
	if (prepared) {
		flushRenderRange(commandListOnly,highlightMesh.uv,highlightMesh.vcount*sizeof(fuv));
		flushRenderRange(commandListOnly,highlightColours,highlightMesh.vcount*sizeof(*highlightColours));
	}
	stats.highlightPreparedCorners+=prepared;
	stats.highlightSubmittedCorners+=corners;
	if (selected>stats.highlightPeakGroups) stats.highlightPeakGroups=selected;
	if (corners>stats.highlightPeakCorners) stats.highlightPeakCorners=corners;
	C3D_SetAttrInfo(&rs->attrs);
	renderSetProjection(rs->locProjection,&rs->projection);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_CullFace(GPU_CULL_NONE);
}

/* The per-frame brake and reverse fades, retail step 0.2. */
static void stepLampFades(const uint8_t *record,float fade[2])
{
	float brake;
	int32_t gear;
	memcpy(&brake,record+0x210,sizeof brake);
	memcpy(&gear,record+0x314,sizeof gear);
	/* Retail race captures use a step of 0.2 in the per-frame lamp setup. */
	fade[0]=fminf(1.0f,fmaxf(0.0f,fade[0]+(brake>0.05f ? 0.2f : -0.2f)));
	fade[1]=fminf(1.0f,fmaxf(0.0f,fade[1]+(gear==-1 ? 0.2f : -0.2f)));
}

/* Snap the player's brake and reverse lamp fades to a posed car record (qa_campose.c). */
void renderCarPrimeLamps(const uint8_t *record)
{
	if (!record) {
		brakeLampFade=0.0f;
		reverseLampFade=0.0f;
		return;
	}
	float brake=0.0f;
	int32_t gear=0;
	memcpy(&brake,record+0x210,sizeof brake);
	memcpy(&gear,record+0x314,sizeof gear);
	brakeLampFade=brake>0.05f ? 1.0f : 0.0f;
	reverseLampFade=gear==-1 ? 1.0f : 0.0f;
}

/* Preset 13: brake/reverse lamps plus the head and tail lamps at night or in dense fog (E129). */
static void drawLamps(RenderState *rs,const LampSet *set,const uint8_t *record,const float fade[2],bool night,
                      const C3D_Mtx *body,bool twoSided)
{
	int32_t gear;
	if (!record || !set->batchCount) return;
	memcpy(&gear,record+0x314,sizeof gear);
	const bool braking=fade[0]>0.0f && set->ranges[LAMP_BLM].end;
	/* Retail keeps updating the fade but submits RVL only in reverse gear. */
	const bool reversing=gear==-1 && fade[1]>0.0f && set->ranges[LAMP_RVL].end;
	if (!braking && !reversing && !night) return;
	C3D_TexEnv *tint=C3D_GetTexEnv(1);
	C3D_TexEnvInit(tint);
	C3D_TexEnvSrc(tint,C3D_Both,GPU_PREVIOUS,GPU_CONSTANT,0);
	C3D_TexEnvFunc(tint,C3D_Both,GPU_MODULATE);
	C3D_SetBufInfo((C3D_BufInfo *)&set->mesh.bufs);
	renderSetModelView(rs->locModelView,body);
	float uvScale=1.0f/set->uvFactor;
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,uvScale,uvScale,uvScale,uvScale);
	setTexEnv();
	C3D_AlphaTest(true,GPU_GREATER,0);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
	/* The retail lamp TSP words select source One and destination One. */
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE,GPU_ONE,GPU_ONE);
	bool curTwoSided=twoSided;
	C3D_CullFace(curTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
	for (u32 i=0;i<set->batchCount;i++) {
		const CityBatch *batch=&set->batches[i];
		unsigned slot=0;
		while (slot<LAMP_COUNT && !(batch->first>=set->ranges[slot].first && batch->first<set->ranges[slot].end)) slot++;
		/* 0xAABBGGRR. Colours of 0x8c0aaf34; head lamps are full while the flash button is held (car+0x40c). */
		u32 colour;
		if (slot==LAMP_BLM && braking) {
			const u32 value=(u32)(255.0f*fade[0]);
			colour=value | value<<24;
		} else if (slot==LAMP_RVL && reversing) {
			const u32 value=(u32)(255.0f*fade[1]);
			colour=value | value<<8 | (u32)(215.0f*fade[1])<<16 | value<<24;
		} else if (slot==LAMP_HLM && night) colour=(record[0x40c]&8) ? 0xffffffffu : 0x80808080u;
		else if (slot==LAMP_RLM && night) colour=0xff000080u;
		else continue;
		const bool wantTwoSided=twoSided || batch->twoSided;
		if (wantTwoSided!=curTwoSided) {
			C3D_CullFace(wantTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
			curTwoSided=wantTwoSided;
		}
		C3D_TexEnvColor(tint,colour);
		C3D_DirtyTexEnv(tint); /* citro3d uploads a stage only when it is marked */
		C3D_TexBind(0,batch->texture);
		C3D_DrawElements(GPU_TRIANGLES,batch->count,C3D_UNSIGNED_SHORT,set->mesh.idx+batch->first);
	}
	C3D_CullFace(GPU_CULL_NONE);
	C3D_TexEnvInit(C3D_GetTexEnv(1)); /* marks the stage, or everything drawn after keeps the lamp tint */
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
}

static u32 drawBodyAttachment(RenderState *rs,const C3D_Mtx *body, CarMesh *mesh,
                              const CityBatch *batches, u32 count, u32 uvFactor, bool twoSided)
{
	if (!count) return 0;
	u32 corners=0;
	C3D_SetBufInfo(&mesh->bufs);
	renderSetModelView(rs->locModelView,body);
	float uvScale=1.0f/uvFactor;
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,uvScale,uvScale,uvScale,uvScale);
	setTexEnv();
	bool curTwoSided=twoSided;
	C3D_CullFace(curTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
	bool hasBlended=false;
	for (unsigned pass=0;pass<1u+hasBlended;pass++) {
		const bool blendedPass=pass!=0;
		C3D_AlphaTest(true,GPU_GREATER,blendedPass ? 0 : 127);
		if (blendedPass) {
			C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
			C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,
			               GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
		}
		for (u32 i=0;i<count;i++) {
			const CityBatch *batch=&batches[i];
			const bool blended=batch->mode==2;
			hasBlended|=blended;
			if (blended!=blendedPass) continue;
			const bool wantTwoSided=twoSided || batch->twoSided;
			if (wantTwoSided!=curTwoSided) {
				C3D_CullFace(wantTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
				curTwoSided=wantTwoSided;
			}
			C3D_TexBind(0,batch->texture);
			C3D_DrawElements(GPU_TRIANGLES,batch->count,C3D_UNSIGNED_SHORT,mesh->idx+batch->first);
			corners+=batch->count;
		}
	}
	C3D_CullFace(GPU_CULL_NONE);
	if (hasBlended) {
		C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
		C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	}
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	return corners;
}

/* Seated driver body at the car's detail level plus turning steering wheel (0x8c036350, 0x8c0a76a8).
 * Tinted with lightingDriverFace(face, roof) via TexEnv stage 1 so one mesh serves every car of a model. */
static C3D_Tex *suitOf(unsigned slot)
{
	return rivals[slot].suitReady ? &rivals[slot].suit : NULL;
}

static void drawDriverSet(RenderState *rs,const DriverSet *drv,CarDetailSpan span,const C3D_Mtx *body,
                          const uint8_t *record,u32 face,unsigned roof,bool twoSided,C3D_Tex *suit)
{
	if (!span.count || !drv->bodyBatchCount) return;
	const u32 df=lightingDriverFace(face,roof);
	const u32 tintCol=0xff000000u | ((df & 0xffu)<<16) | (df & 0xff00u) | ((df>>16) & 0xffu);
	C3D_TexEnv *tint=C3D_GetTexEnv(1);
	C3D_TexEnvInit(tint);
	C3D_TexEnvSrc(tint,C3D_Both,GPU_PREVIOUS,GPU_CONSTANT,0);
	C3D_TexEnvFunc(tint,C3D_Both,GPU_MODULATE);
	C3D_TexEnvColor(tint,tintCol);
	C3D_DirtyTexEnv(tint);
	setTexEnv();
	C3D_SetBufInfo((C3D_BufInfo *)&drv->body.bufs);
	renderSetModelView(rs->locModelView,body);
	const float bScale=1.0f/drv->bodyUvFactor;
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,bScale,bScale,bScale,bScale);
	bool curTwoSided=twoSided;
	C3D_CullFace(curTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
	bool hasBlended=false;
	for (unsigned pass=0;pass<1u+hasBlended;pass++) {
		const bool blendedPass=pass!=0;
		C3D_AlphaTest(true,GPU_GREATER,blendedPass ? 0 : 127);
		if (blendedPass) {
			C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
			C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,
			               GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
		}
		for (u32 i=0;i<drv->bodyBatchCount;i++) {
			const CityBatch *b=&drv->bodyBatches[i];
			if (b->first<span.first || b->first+b->count>span.first+span.count) continue;
			const bool blended=b->mode==2;
			hasBlended|=blended;
			if (blended!=blendedPass) continue;
			const bool ts=twoSided || b->twoSided;
			if (ts!=curTwoSided) {C3D_CullFace(ts ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);curTwoSided=ts;}
			C3D_TexBind(0,suit ? suit : b->texture);
			C3D_DrawElements(GPU_TRIANGLES,b->count,C3D_UNSIGNED_SHORT,drv->body.idx+b->first);
		}
	}
	C3D_CullFace(GPU_CULL_NONE);
	if (hasBlended) {
		C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
		C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	}
	if (drv->wheelBatchCount) {
		C3D_Mtx wheelView=*body;
		Mtx_Translate(&wheelView,drv->wheelPivot[0],drv->wheelPivot[1],drv->wheelPivot[2],true);
		Mtx_RotateY(&wheelView,3.14159265f,true);
		Mtx_RotateX(&wheelView,atan2f(-0.21237014f,0.97718930f),true);
		if (record) {
			float steerAngle;
			memcpy(&steerAngle,record+0x78,sizeof steerAngle);
			if (isfinite(steerAngle)) Mtx_RotateZ(&wheelView,3.0f*steerAngle,true);
		}
		drawBodyAttachment(rs,&wheelView,(CarMesh *)&drv->wheel,drv->wheelBatches,drv->wheelBatchCount,
		                   drv->wheelUvFactor,twoSided);
	}
	C3D_TexEnvInit(C3D_GetTexEnv(1));
	C3D_AlphaTest(false,GPU_ALWAYS,0);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
}

/* Four independently posed discs and four calipers often have just two
 * materials between them. Batch contiguous runs without reordering their
 * triangles or sharing transformed positions across cars. */
enum { BRAKE_VERTICES = 2048 };
typedef struct { fpos pos; fuv uv; fcol colour; } PosedVertex;
static PosedVertex *brakes;
static C3D_BufInfo brakeBuffers;
static u32 brakeUsed;

static inline float poseRow(const C3D_FVec *r,fpos p)
{
	return p.x*r->x+p.y*r->y+p.z*r->z+r->w;
}

static inline PosedVertex poseVertex(const C3D_Mtx *mv,const CarVtx *v,fcol colour)
{
	const fpos p={poseRow(&mv->r[0],v->pos),poseRow(&mv->r[1],v->pos),poseRow(&mv->r[2],v->pos)};
	return (PosedVertex){p,v->uv,colour};
}

/* A successful C3D_FrameBegin retires the preceding frame. Every draw
 * here appends to the same buffer until the next frame, including the
 * rear view. A full buffer, unposed car or command-only submission keeps
 * the regular indexed draw with its individual model-view matrix. */
static u32 brakeRun(const CarBody *car,u32 first,const CarModelViews *views,const fcol *colours,u32 *vertices)
{
	u32 count=0,i=first;
	const CityBatch *a=&car->batches[first];
	while (i<car->batchCount) {
		const CityBatch *b=&car->batches[i];
		const unsigned part=carDrawSlot(car->batchWheels[i]);
		if (part<CAR_DISC_FIRST || part>=CAR_DRAW_PARTS || car->batchPlate[i] ||
		    b->texture!=a->texture || b->twoSided!=a->twoSided || (b->mode==2)!=(a->mode==2)) break;
		if (b->count>BRAKE_VERTICES-brakeUsed-count) return first;
		count+=b->count;
		i++;
	}
	if (i<=car->batchRunEnds[first]) return first;
	/* Perform the same three affine dot products as vshader.v.pica,
	 * leaving the projection, UVs, per-car lighting and depth unchanged. */
	for (u32 j=first;j<i;j++) {
		const CityBatch *b=&car->batches[j];
		const C3D_Mtx *mv=&views->part[carDrawSlot(car->batchWheels[j])];
		for (u32 k=b->first;k<b->first+b->count;k++) {
			const u16 ix=car->mesh.idx[k];
			const CarVtx *v=&car->mesh.vtx[ix];
			brakes[brakeUsed++]=poseVertex(mv,v,colours[ix]);
		}
	}
	*vertices=count;
	return i;
}

/* The New model can pose the four wheels of a rival on the same CPU
 * worker that lights them. Keep wheel indices, the current material and
 * triangle order. Only the main thread copies into GPU-readable storage,
 * after FrameBegin and the worker fence. The mirror uses its own poses. */
enum { WHEEL_VERTICES = 3072, WHEEL_CORNERS = 6144 };
typedef struct { u32 first, end, offset, count, saved; } WheelRun;
typedef struct {
	PosedVertex vtx[WHEEL_VERTICES];
	u16 idx[WHEEL_CORNERS];
} WheelGeometry;
typedef struct {
	WheelGeometry geometry;
	WheelRun run[RACE_CARS_MAX-1];
	u32 vertices,corners;
} WheelStage;
static WheelStage *wheelStage;
static WheelGeometry *wheelGpu;
static C3D_BufInfo wheelBuffers;

static void prepareWheelStorage(void)
{
	bool newModel=false;
	if (wheelStage || linearSpaceFree()<(6u<<20)+sizeof *wheelGpu ||
	    R_FAILED(APT_CheckNew3DS(&newModel)) || !newModel) return;
	wheelStage=malloc(sizeof *wheelStage);
	if (!wheelStage) return;
	wheelGpu=linearAlloc(sizeof *wheelGpu);
	BufInfo_Init(&wheelBuffers);
	if (!wheelGpu || BufInfo_Add(&wheelBuffers,wheelGpu->vtx,sizeof *wheelGpu->vtx,3,0x210)<0) {
		if (wheelGpu) linearFree(wheelGpu);
		wheelGpu=NULL;
		free(wheelStage);
		wheelStage=NULL;
	}
}

/* One adjacent run per car. Unposed, split-material or oversized sets
 * use the normal draws. Do not advance either cursor on a partial run. */
static WheelRun stageWheels(const CarFrameDraw *draw,const fcol *colours)
{
	const CarBody *car=draw->body;
	const WheelRun none={0};
	if (!draw->modelViews.posed || draw->ghostAlpha) return none;
	u32 first=0;
	while (first<car->batchCount && !car->batchWheels[first]) first=car->batchRunEnds[first];
	if (first>=car->batchCount) return none;
	const CityBatch *a=&car->batches[first];
	u32 used=wheelStage->vertices,corners=wheelStage->corners;
	u32 i=first,runs=0;
	while (i<car->batchCount) {
		const CityBatch *b=&car->batches[i];
		const unsigned slot=carDrawSlot(car->batchWheels[i]);
		if (!slot || slot>=CAR_DISC_FIRST || car->batchPlate[i] || b->texture!=a->texture ||
		    b->twoSided!=a->twoSided || (b->mode==2)!=(a->mode==2)) break;
		const CityBatch *last=&car->batches[car->batchRunEnds[i]-1];
		const u32 length=last->first+last->count-b->first;
		const LightingSpan span=car->partVertices[slot-1];
		if (!span.count || span.count>WHEEL_VERTICES-used || length>WHEEL_CORNERS-corners) return none;
		const u16 *source=car->mesh.idx+b->first;
		for (u32 k=0;k<length;k++) {
			const u32 index=source[k]-span.first;
			if (index>=span.count) return none;
			wheelStage->geometry.idx[corners++]=(u16)(used+index);
		}
		const C3D_Mtx *mv=&draw->modelViews.part[slot];
		for (u32 k=span.first;k<span.first+span.count;k++) {
			const CarVtx *v=&car->mesh.vtx[k];
			wheelStage->geometry.vtx[used++]=poseVertex(mv,v,colours[k]);
		}
		runs++;
		i=car->batchRunEnds[i];
	}
	if (runs<2) return none;
	const WheelRun run={first,i,wheelStage->corners,corners-wheelStage->corners,runs-1};
	wheelStage->vertices=used;
	wheelStage->corners=corners;
	return run;
}

/* The one car draw path: the player's body or an opponent's, with a colour buffer for each car.
 * Per-material culling follows retail 0x8c033d38 / 0x8c08ecca (qa/evidence/E-P4b-car-culling-and-clipper.md):
 * back-face culled except for materials marked two-sided (wheels and textures shared with them). */
static void drawCarMesh(RenderState *rs,const CarBody *car,const CarModelViews *modelViews,float travel,float steerAngle,
                        C3D_BufInfo *buffers,float *wheelError,CarMaterialCounts *counts,const C3D_Tex plate[2],
                        bool twoSided,const fcol *colours,const WheelRun *wheels)
{
	float uvScale=1.0f/(car->lighting.count ? car->lighting.uvFactor : 64);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,uvScale,uvScale,uvScale,uvScale);
	const C3D_Mtx *body=&modelViews->part[CAR_BODY];
	const RearList *rear=car->rear;
	if (rear && (twoSided || !modelViews->posed || counts!=&stats.materials ||
	    !carRearViewActive(rear->view,&car->bounds.local[CAR_BODY],body,&rs->projection))) rear=NULL;
	C3D_SetBufInfo(buffers);
	if (car->batchCount) {
		setTexEnv();
		unsigned draws=0, textureBinds=0;
		bool hasBlended=false;
		bool inAtlas=false;
		bool curTwoSided=twoSided;
		C3D_CullFace(curTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
		for (unsigned pass=0;pass<1u+hasBlended;pass++) {
			const bool drawBlended=pass!=0;
			C3D_AlphaTest(true,GPU_GREATER,drawBlended ? 0 : 127);
			if (drawBlended) {
				C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
				C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,
				               GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
			}
			const VehiclePart *previous=NULL;
			bool viewSet=false;
			const C3D_Tex *boundTexture=NULL;
			C3D_Mtx localWheel;
			Mtx_Identity(&localWheel);
			for (u32 i=0;i<car->batchCount;) {
				u32 next=car->batchRunEnds[i];
				const CityBatch *batch=&car->batches[i], *last=&car->batches[next-1];
				const bool blended=batch->mode==2;
				hasBlended|=blended;
				if (blended!=drawBlended) {
					i=next;
					continue;
				}
				const MeshRange *range=rear && rear->range[i].first ? &rear->range[i] : NULL;
				if (range && !range->count) { i=next; continue; }
				const VehiclePart *part=car->batchWheels[i];
				u32 combined=0;
				const bool wheel=wheels && wheels->count && wheels->first==i;
				if (wheel) {
					combined=wheels->count;
					next=wheels->end;
				} else if (brakes && colours && modelViews->posed && carDrawSlot(part)>=CAR_DISC_FIRST) {
					u32 end=brakeRun(car,i,modelViews,colours,&combined);
					if (combined) next=end;
				}
				/* A texture change does not invalidate the model-view uniform. */
				if (!combined && (!viewSet || part!=previous)) {
					C3D_Mtx out;
					if (part && modelViews->posed) {
						out=modelViews->part[carDrawSlot(part)];
					} else {
						Mtx_Identity(&localWheel);
						if (part) {
							Mtx_Translate(&localWheel,part->x,part->y,part->z,true);
							if (part->front) Mtx_RotateY(&localWheel,steerAngle,true);
							Mtx_RotateX(&localWheel,vehicleRoll(travel,part->radius),true);
							Mtx_Translate(&localWheel,-part->x,-part->y,-part->z,true);
						}
						Mtx_Multiply(&out,body,&localWheel);
					}
					renderSetModelView(rs->locModelView,&out);
					previous=part;
					viewSet=true;
				}
				if (part && !modelViews->posed && wheelError) {
					for (u32 j=i;j<next;j++) {
						fpos p=car->mesh.vtx[car->mesh.idx[car->batches[j].first]].pos;float input[3]={p.x,p.y,p.z},expected[3];
						vehicleTransform(part,travel,steerAngle,input,expected);
						C3D_FVec got=Mtx_MultiplyFVec4(&localWheel,fv(p.x,p.y,p.z));
						*wheelError=fmaxf(*wheelError,fmaxf(fabsf(got.x-expected[0]),fmaxf(fabsf(got.y-expected[1]),fabsf(got.z-expected[2]))));
					}
				}
				const bool wantTwoSided=twoSided || batch->twoSided;
				if (wantTwoSided!=curTwoSided) {
					C3D_CullFace(wantTwoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
					curTwoSided=wantTwoSided;
				}
				const C3D_Tex *texture=plate && car->batchPlate[i] ? &plate[car->batchPlate[i]-1] : batch->texture;
				if (texture!=boundTexture) {
					const bool packed=texture==car->atlas || texture==car->wheelAtlas;
					if (inAtlas!=packed) {
						inAtlas=packed;
						float scale=inAtlas ? 1.0f/CAR_ATLAS_FACTOR : uvScale;
						C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,scale,scale,scale,scale);
					}
					C3D_TexBind(0,(C3D_Tex *)texture);
					boundTexture=texture;
					textureBinds++;
				}
				if (combined) {
					C3D_Mtx eye;
					Mtx_Identity(&eye);
					renderSetModelView(rs->locModelView,&eye);
					if (wheel) {
						stats.wheelGroups++;
						stats.wheelDrawsSaved+=wheels->saved;
						C3D_SetBufInfo(&wheelBuffers);
						C3D_DrawElements(GPU_TRIANGLES,combined,C3D_UNSIGNED_SHORT,wheelGpu->idx+wheels->offset);
					} else {
						C3D_SetBufInfo(&brakeBuffers);
						C3D_DrawArrays(GPU_TRIANGLES,brakeUsed-combined,combined);
					}
					C3D_SetBufInfo(buffers);
					viewSet=false;
				} else if (range) C3D_DrawElements(GPU_TRIANGLES,range->count,C3D_UNSIGNED_SHORT,rear->index+(range->first-1));
				else C3D_DrawElements(GPU_TRIANGLES,last->first+last->count-batch->first,C3D_UNSIGNED_SHORT,car->mesh.idx+batch->first);
				draws++;
				i=next;
			}
		}
		C3D_CullFace(GPU_CULL_NONE);
		if (hasBlended) {
			C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
			C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
		}
		counts->batches+=car->batchCount;
		counts->draws+=draws;
		counts->textureBinds+=textureBinds;
		C3D_AlphaTest(false,GPU_ALWAYS,0);
	} else {
		setFlatEnv();
		renderSetModelView(rs->locModelView,body);
		C3D_DrawElements(GPU_TRIANGLES, car->mesh.corners, C3D_UNSIGNED_SHORT, car->mesh.idx);
	}
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
}

/* The original's detail level of every car for one view: [0] the player, whom the camera follows, then the opponents. */
static void chooseLevels(const RenderCars *cars,C3D_FVec eye,bool mirror,int level[RACE_CARS_MAX])
{
	float xz[RACE_CARS_MAX][2]={{cars->player.x,cars->player.z}};
	unsigned count=1;
	for (unsigned i=0;i<cars->opponentCount && count<RACE_CARS_MAX;i++,count++) {
		float position[3];vehicleSimGetPosition(cars->opponent[i].sim,position);
		xz[count][0]=position[0];
		xz[count][1]=position[2];
	}
	const float camera[2]={eye.x,eye.z};
	carDetailChoose((const float (*)[2])xz,count,0,camera,mirror ? 320.0f : camDetailZoom(),mirror,level);
}

/* Glass of one opponent as the original draws it on a car that is not the camera's: the darkening window copy, the
 * second window of a topless car and, on the models that have it, the reflecting window. No body highlight and no
 * player window reflection (0x8c036350). */
static void drawRivalGlass(RenderState *rs,const DetailCar *d,const CarDetailLevel *l,unsigned slot,
    const CarModelViews *views,const uint8_t *record,float yaw,C3D_FVec eye,int fogLevel,bool reflect,bool *commandListOnly)
{
	const C3D_Mtx *mv=&views->part[CAR_BODY];
	float position[3];
	memcpy(position,record+0x30,sizeof position);
	const float camera[3]={eye.x,eye.y,eye.z};
	const float visible=skidFogFade(position,camera,fogLevel,0);   /* car+0x4f8 */
	if (l->shade.count || (l->ws2.count && !rivals[slot].roof)) {
		C3D_SetBufInfo((C3D_BufInfo *)&d->glassBufs);
		renderSetModelView(rs->locModelView,mv);
		C3D_TexEnv *env=C3D_GetTexEnv(0);
		C3D_TexEnvInit(env);
		C3D_TexEnvSrc(env,C3D_Both,GPU_CONSTANT,0,0);
		C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
		C3D_AlphaTest(false,GPU_ALWAYS,0);
		C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
		C3D_CullFace(GPU_CULL_BACK_CCW);
		C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ZERO,GPU_ONE_MINUS_SRC_COLOR,GPU_ZERO,GPU_ONE);
		for (unsigned pass=0;pass<2;pass++) {
			const CarDetailSpan span=pass ? l->ws2 : l->shade;
			if (!span.count || (pass && rivals[slot].roof)) continue;
			const u32 grey=(u32)((pass ? DETAIL_SHADE_OPEN : DETAIL_SHADE)*visible);
			C3D_TexEnvColor(env,grey*0x010101u);
			C3D_DirtyTexEnv(env);
			C3D_DrawArrays(GPU_TRIANGLES,span.first,span.count);
		}
	}
	if (reflect && l->hlc.count && rivals[slot].hlcUv) {
		float c=pmCosf(yaw),s=pmSinf(yaw);
		float flatRight[3]={c,0,-s},flatForward[3]={s,0,c};
		const float *right=views->posed ? views->posedBody : flatRight;
		const float *forward=views->posed ? views->posedBody+8 : flatForward;
		float phase[2];reflectionPhase(position[0],position[2],phase);
		drawReflection(rs,&d->env,rivals[slot].hlcUv,&rivals[slot].hlcBufs,&d->hlcNormals,l->hlc.first,l->hlc.count,
		               right,forward,phase,mv,-1,commandListOnly);
	}
	setTexEnv();
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
}

/* Model views and lighting of the cars of this frame, before the frame is opened. Opponents are dropped by colour
 * buffer, the original's draw distance (500 m) and view box. */
void renderCarPrepare(const RenderCars *cars,bool drawCars,const C3D_Mtx *view,C3D_FVec eye,float eyeScale,
                      const C3D_FVec opponentPlanes[DRAW_CLIP_PLANES])
{
	const RenderPlayerCar *player=&cars->player;
	CarFrameDraw *playerDraw=&carFrameDraws[0];
	frame=(CarFrameCounts){0};
	brakeUsed=0;
	if (drawCars) {
		makeCarModelViews(&playerDraw->modelViews,&own,view,player->record,
		                  player->x,player->drawY+0.02f,player->z,player->yaw);
		playerDraw->travel=player->travel;
		playerDraw->steer=player->steer;
		playerDraw->lightingReady=prepareVehicleLighting(&own,player->yaw,
		    playerDraw->modelViews.posed ? playerDraw->modelViews.posedBody : NULL,playerDraw->lighting,playerDraw->wheelSide);
		playerDraw->record=player->record;
	}
	detailStats.triangles=0;
	int level[RACE_CARS_MAX];
	if (drawCars) chooseLevels(cars,eye,false,level);
	for (unsigned i=0;drawCars && i<cars->opponentCount;i++) {
		const RenderOpponentCar *o=&cars->opponent[i];
		if (!opponentColours[o->slot]) continue;
		frame.eligible++;
		stepLampFades(o->sim->car,rivals[o->slot].fade);
		if (level[i+1]==CAR_DETAIL_NOT_DRAWN) {
			frame.distant++;
			continue;
		}
		VehicleSimState os;vehicleSimGetState(o->sim,&os);
		CarFrameDraw *draw=&carFrameDraws[frame.prepared+1];
		const CarBody *body=bodyOf(o->slot,level[i+1]);
		makeCarModelViews(&draw->modelViews,body,view,o->sim->car,os.x,os.y-o->drawOffset+0.02f,os.z,os.yaw);
		DrawBounds bounds;
		if (carBoundsInView(&bounds,&body->bounds,&draw->modelViews) && drawBoundsOutside(&bounds,opponentPlanes,eyeScale)) {
			frame.offscreen++;
			continue;
		}
		draw->opponentSlot=o->slot;
		draw->level=rivalDetail[o->slot] ? level[i+1] : 6;
		detailStats.drawn[draw->level<7 && draw->level>=0 ? draw->level : 6]++;
		detailStats.triangles+=body->triangles;
		draw->face=o->face;
		draw->travel=o->travel;
		draw->steer=o->steer;
		draw->body=body;
		draw->lightingReady=prepareVehicleLighting(body,os.yaw,
		    draw->modelViews.posed ? draw->modelViews.posedBody : NULL,draw->lighting,draw->wheelSide);
		draw->record=o->sim->car;
		draw->yaw=os.yaw;
		draw->ghostAlpha=o->ghostAlpha;
		frame.prepared++;
	}
	if (detailStats.triangles>detailStats.peakTriangles) detailStats.peakTriangles=detailStats.triangles;
}

void renderCarCountFrame(void)
{
	stats.opponentsEligible+=frame.eligible;
	stats.opponentsDistant+=frame.distant;
	stats.opponentsOffscreen+=frame.offscreen;
}

void renderCarDrawPlayer(RenderState *rs,const RenderCars *cars,bool drawScene,bool vehicleView,bool checkWheels,
                         bool twoSided,bool sceneFog,bool *commandListOnly,RenderCarSubmit *submit)
{
	const CarFrameDraw *playerDraw=&carFrameDraws[0];
	const C3D_Mtx mv=playerDraw->modelViews.part[CAR_BODY];
	if (playerDraw->lightingReady) writeCarLighting(&own,playerDraw,cars->player.face,own.mesh.col,commandListOnly);
	/* Car bodies, interiors and drivers use PVR presets 0/1/2/4/11/12/15 (KM_FOGTABLE); lamps use preset 3 (KM_NOFOG). */
	if (sceneFog) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
	drawCarMesh(rs,&own,&playerDraw->modelViews,playerDraw->travel,playerDraw->steer,&own.mesh.bufs,
	            checkWheels ? &stats.wheelMatrixError : NULL,&stats.materials,NULL,twoSided,*commandListOnly ? NULL : own.mesh.col,NULL);
	if ((raceInterior || !drawScene) && interiorBatchCount) {
		if (playerDraw->lightingReady)
			writeVehicleLighting(&interiorMesh,playerDraw->lighting,cars->player.face,interiorMesh.col,commandListOnly);
		submit->interiorCorners=drawBodyAttachment(rs,&mv,&interiorMesh,interiorBatches,interiorBatchCount,
		                                           interiorUvFactor,twoSided);
	}
	if (barchettaDriverWheel && playerDraw->modelViews.posed && driverMeshes[1].batchCount) {
		/* Group 1, pose 6, from the matched retail Barchetta countdown and lap states. */
		float steerAngle;
		memcpy(&steerAngle,cars->player.record+0x78,sizeof steerAngle);
		C3D_Mtx wheelView=mv;
		Mtx_Translate(&wheelView,0.36273132f,0.79984218f,0.17090380f,true);
		Mtx_RotateY(&wheelView,3.14159265f,true);
		Mtx_RotateX(&wheelView,atan2f(-0.21237014f,0.97718930f),true);
		if (isfinite(steerAngle)) Mtx_RotateZ(&wheelView,3.0f*steerAngle,true);
		/* Part of the driver model: car colour - 0x40 on this topless car (0x8c0a7882). */
		const u32 driverFace=lightingDriverFace(cars->player.face,0);
		for (u32 i=0;i<driverMeshes[1].mesh.vertices;i++)
			driverMeshes[1].mesh.col[i]=(fcol){(u8)(driverFace>>16),(u8)(driverFace>>8),(u8)driverFace,255};
		flushRenderRange(commandListOnly,driverMeshes[1].mesh.col,driverMeshes[1].mesh.vertices*sizeof(fcol));
		submit->driverWheelCorners=drawBodyAttachment(rs,&wheelView,&driverMeshes[1].mesh,
		    driverMeshes[1].batches,driverMeshes[1].batchCount,driverMeshes[1].uvFactor,twoSided);
	} else if (drawScene && ownDriverSpan.count && ownDriver.bodyBatchCount) {
		if (ownDriverUseLow) {
			if (own.poseReady) {
				C3D_Mtx drvMv=mv;
				Mtx_Translate(&drvMv,ownDriverOffset[0],ownDriverOffset[1]-own.pose.low,ownDriverOffset[2],true);
				drawDriverSet(rs,&ownDriver,ownDriverSpan,&drvMv,cars->player.record,cars->player.face,ownRoof,twoSided,NULL);
			}
		} else {
			drawDriverSet(rs,&ownDriver,ownDriverSpan,&mv,cars->player.record,cars->player.face,ownRoof,twoSided,NULL);
		}
	}
	if (sceneFog) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
	if (!drawScene && vehicleView)
		drawBodyAttachment(rs,&mv,&steeringMesh,steeringBatches,steeringBatchCount,steeringUvFactor,twoSided);
}

void renderCarDrawEffects(RenderState *rs,const RenderCars *cars,C3D_FVec eye,int fogLevel,
                          bool tv,bool twoSided,bool *commandListOnly)
{
	const RenderPlayerCar *player=&cars->player;
	const CarModelViews *views=&carFrameDraws[0].modelViews;
	const C3D_Mtx *mv=&views->part[CAR_BODY];
	if (highlightTexOk || windowTexOk || secondaryWindowMesh.vcount) {
		float body[16]={0};
		if (views->posed) memcpy(body,views->posedBody,12*sizeof(float));
		else {
			const float c=pmCosf(player->yaw),s=pmSinf(player->yaw);
			body[0]=body[10]=c;body[2]=-s;body[5]=1.0f;body[8]=s;
		}
		/* The drawing matrix includes the model's floor offset. Reflections
		 * use the car's origin before that shift (E129), even on a slope. */
		if (player->record) memcpy(body+12,player->record+0x30,3*sizeof(float));
		else {body[12]=player->x;body[13]=player->drawY;body[14]=player->z;}
		const float dx=eye.x-body[12],dy=eye.y-body[13],dz=eye.z-body[14];
		const float metric=(dx*dx+dy*dy+dz*dz)*(320.0f/camDetailZoom());
		const u8 intensity=(u8)reflectionIntensity(player->face,metric,true);
		if (highlightTexOk && intensity) drawBodyHighlight(rs,body,eye,intensity,mv,commandListOnly);
		const float camera[3]={eye.x,eye.y,eye.z};
		const float visible=skidFogFade(body+12,camera,fogLevel,tv);
		float phase[2];reflectionPhase(body[12],body[14],phase);
		if (playerWindowMesh.vcount) {
			if (intensity) drawReflection(rs,&environmentTexture,playerWindowMesh.uv,&playerWindowBufs,
			    &playerWindowNormals,0,playerWindowMesh.vcount,body,body+8,phase,mv,intensity,commandListOnly);
			drawWindowShade(rs,mv,&windowShadeBufs,windowShadeMesh.vcount,(u8)(windowShadeBase*visible));
		}
		if (showSecondaryWindow) {
			C3D_BufInfo *buf=legacyInnerGlass ? &windowBufs : &secondaryWindowBufs;
			u32 count=legacyInnerGlass ? windowMesh.vcount : secondaryWindowMesh.vcount;
			drawWindowShade(rs,mv,buf,count,(u8)(DETAIL_SHADE_OPEN*visible));
		}
		if (windowMesh.vcount && !legacyInnerGlass)
			drawReflection(rs,&environmentTexture,windowMesh.uv,&windowBufs,&windowNormals,
			               0,windowMesh.vcount,body,body+8,phase,mv,-1,commandListOnly);
		setTexEnv();
		C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
		C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
		C3D_CullFace(GPU_CULL_NONE);
		C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	}
	float fade[2]={brakeLampFade,reverseLampFade};
	if (player->record && ownLamps.batchCount) stepLampFades(player->record,fade);
	brakeLampFade=fade[0];
	reverseLampFade=fade[1];
	drawLamps(rs,&ownLamps,player->record,fade,own.plateNight || fogLevel==2,mv,twoSided);
}

/* Worker job: the corner colours of the prepared opponents, into their staging copies. */
static void lightOpponents(void *unused)
{
	(void)unused;
	if (wheelStage) wheelStage->vertices=wheelStage->corners=0;
	for (unsigned i=1;i<=frame.prepared;i++) {
		const CarFrameDraw *draw=&carFrameDraws[i];
		fcol *staging=opponentStaging[draw->opponentSlot];
		if (wheelStage) wheelStage->run[i-1]=(WheelRun){0};
		if (draw->lightingReady && staging && draw->body->mesh.light) {
			tintCar(draw->body,draw,draw->face,staging);
			if (wheelStage) wheelStage->run[i-1]=stageWheels(draw,staging);
		}
	}
}

void renderCarLightOpponents(void)
{
	if (frame.prepared) opponentLightTicket=renderWorkerRun(lightOpponents,NULL);
}

/* Opponents: each its own car and colour buffer; then their glass and lamps over all of the bodies. */
void renderCarDrawOpponents(RenderState *rs,bool twoSided,bool sceneFog,bool *commandListOnly)
{
	renderWorkerWait(opponentLightTicket);
	const bool wheels=frame.prepared && wheelStage && !*commandListOnly && wheelStage->corners;
	if (wheels) {
		memcpy(wheelGpu->vtx,wheelStage->geometry.vtx,wheelStage->vertices*sizeof *wheelGpu->vtx);
		memcpy(wheelGpu->idx,wheelStage->geometry.idx,wheelStage->corners*sizeof *wheelGpu->idx);
	}
	if (sceneFog && frame.prepared) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
	for (unsigned i=1;i<=frame.prepared;i++) {
		const CarFrameDraw *draw=&carFrameDraws[i];
		unsigned slot=draw->opponentSlot;
		const CarBody *body=draw->body;
		if (draw->lightingReady && body->mesh.light && opponentStaging[slot]) {
			for (unsigned s=0;s<body->litCount;s++) {
				const LightingSpan span=body->lit[s];
				memcpy(opponentColours[slot]+span.first,opponentStaging[slot]+span.first,span.count*sizeof(fcol));
				flushRenderRange(commandListOnly,opponentColours[slot]+span.first,span.count*sizeof(fcol));
			}
		} else if (draw->lightingReady) writeCarLighting(body,draw,draw->face,opponentColours[slot],commandListOnly);
		const bool ghostBlend=draw->ghostAlpha>0 && draw->ghostAlpha<255;
		if (ghostBlend && opponentColours[slot]) {
			for (u32 c=0;c<body->mesh.vertices;c++) opponentColours[slot][c].a=draw->ghostAlpha;
			flushRenderRange(commandListOnly,opponentColours[slot],body->mesh.vertices*sizeof(fcol));
			C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ONE,GPU_ZERO);
		}
		drawCarMesh(rs,body,&draw->modelViews,draw->travel,draw->steer,&opponentBufs[slot],NULL,&stats.materials,
		            rivalDetail[slot] ? rivals[slot].plate : NULL,twoSided,*commandListOnly ? NULL : opponentColours[slot],
		            wheels ? &wheelStage->run[i-1] : NULL);
		if (ghostBlend) C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
		const DetailCar *d=rivalDetail[slot];
		/* E124: even a fully opaque replay ghost has no seated driver (0x8c0369e8). */
		if (d && d->driver.bodyBatchCount && carDetailDriverLetter(slot+1,draw->ghostAlpha!=0)) {
			const int index=(int)(body==d->level[0] ? 0 : body==d->level[1] ? 1 : body==d->level[2] ? 2 : 3);
			if (d->file.level[index].driver.count) {
				drawDriverSet(rs,&d->driver,d->file.level[index].driver,&draw->modelViews.part[CAR_BODY],
				              draw->record,draw->face,(unsigned)rivals[slot].roof,twoSided,suitOf(slot));
				detailStats.driversDrawn++;
			}
		}
	}
	if (sceneFog && frame.prepared) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
}

void renderCarDrawOpponentEffects(RenderState *rs,C3D_FVec eye,int fogLevel,bool twoSided,bool *commandListOnly)
{
	for (unsigned i=1;i<=frame.prepared;i++) {
		const CarFrameDraw *draw=&carFrameDraws[i];
		unsigned slot=draw->opponentSlot;
		const DetailCar *d=rivalDetail[slot];
		if (!d) continue;
		const int index=(int)(draw->body==d->level[0] ? 0 : draw->body==d->level[1] ? 1 : draw->body==d->level[2] ? 2 : 3);
		drawRivalGlass(rs,d,&d->file.level[index],slot,&draw->modelViews,draw->record,draw->yaw,eye,fogLevel,true,
		               commandListOnly);
		drawLamps(rs,&d->lamps,draw->record,rivals[slot].fade,draw->body->plateNight || fogLevel==2,&draw->modelViews.part[CAR_BODY],
		          twoSided);
	}
	stats.opponentsDrawn+=frame.prepared;
}

/* The mirror's view has levels of its own, 4 and 5 (0x8c038824), so it lights what it draws. Brake and reverse lamps
 * and window darkening are drawn; the original draws no head or tail lamps there. The moving glass reflection is left
 * out: its coordinates have one buffer per car, which the main view writes. */
void renderCarDrawMirror(RenderState *rs,const C3D_Mtx *view,const C3D_Mtx *lens,const RenderCars *cars,C3D_FVec eye,int fogLevel,
                         bool twoSided,bool sceneFog,float mirrorFar,bool *commandListOnly)
{
	CarMaterialCounts counts={0};   /* the session's car counts are of the main view */
	int level[RACE_CARS_MAX];
	C3D_FVec planes[DRAW_CLIP_PLANES];
	makeDrawClipPlanes(planes,lens);
	const float eyeScale=positionScale((fpos){eye.x,eye.y,eye.z});
	chooseLevels(cars,eye,true,level);
	for (unsigned i=0;i<cars->opponentCount;i++) {
		const RenderOpponentCar *o=&cars->opponent[i];
		if (!opponentColours[o->slot] || level[i+1]==CAR_DETAIL_NOT_DRAWN) continue;
		VehicleSimState os;vehicleSimGetState(o->sim,&os);
		const CarBody *body=bodyOf(o->slot,level[i+1]);
		const float drawY=os.y-o->drawOffset+0.02f;
		if (mirrorFar>0.0f) {
			/* Original model far axis cull (0x8c0dcc0a): out when any axis > far + radius + 5. */
			const float radius=body->bounds.previewReady ? body->bounds.preview.scale : 0.0f;
			const float limit=mirrorFar+radius+5.0f;
			if (fabsf(os.x-eye.x)>limit || fabsf(drawY-eye.y)>limit || fabsf(os.z-eye.z)>limit) continue;
		}
		CarFrameDraw draw={0};
		makeCarModelViews(&draw.modelViews,body,view,o->sim->car,os.x,drawY,os.z,os.yaw);
		/* As in the main view, reject only a whole transformed car. Keep a
		 * little extra room for trim and lamps outside the reduced mesh. */
		DrawBounds bounds;
		if (carBoundsInView(&bounds,&body->bounds,&draw.modelViews)) {
			bounds.minimum.x-=0.5f; bounds.minimum.y-=0.5f; bounds.minimum.z-=0.5f;
			bounds.maximum.x+=0.5f; bounds.maximum.y+=0.5f; bounds.maximum.z+=0.5f;
			if (drawBoundsOutside(&bounds,planes,eyeScale)) {
				detailStats.mirrorOutside++;
				continue;
			}
		}
		detailStats.mirrorDrawn++;
		const DetailCar *d=rivalDetail[o->slot];
		if (d && prepareVehicleLighting(body,os.yaw,draw.modelViews.posed ? draw.modelViews.posedBody : NULL,draw.lighting,
		                                draw.wheelSide)) {
			draw.record=o->sim->car;
			writeCarLighting(body,&draw,o->face,opponentColours[o->slot],commandListOnly);
		}
		if (sceneFog) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
		drawCarMesh(rs,body,&draw.modelViews,o->travel,o->steer,&opponentBufs[o->slot],NULL,&counts,
		            d ? rivals[o->slot].plate : NULL,twoSided,*commandListOnly ? NULL : opponentColours[o->slot],NULL);
		if (!d) {
			if (sceneFog) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
			continue;
		}
		const int index=(int)(body==d->level[0] ? 0 : body==d->level[1] ? 1 : body==d->level[2] ? 2 : 3);
		if (d->driver.bodyBatchCount && d->file.level[index].driver.count && carDetailDriverLetter(o->slot+1,o->ghostAlpha!=0))
			drawDriverSet(rs,&d->driver,d->file.level[index].driver,&draw.modelViews.part[CAR_BODY],
			              o->sim->car,o->face,(unsigned)rivals[o->slot].roof,twoSided,suitOf(o->slot));
		if (sceneFog) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
		drawRivalGlass(rs,d,&d->file.level[index],o->slot,&draw.modelViews,o->sim->car,os.yaw,eye,fogLevel,false,
		               commandListOnly);
		drawLamps(rs,&d->lamps,o->sim->car,rivals[o->slot].fade,false,&draw.modelViews.part[CAR_BODY],twoSided);
	}
}

/* ------------------------------------------------------------------ session */

void renderCarReset(void)
{
	lightWorldReset();   /* 0x8c03b3fc */
	own.batchCount=0;
	memset(own.batchWheels,0,sizeof own.batchWheels);
	memset(&own.parts,0,sizeof own.parts);
	own.partMask=0;
	own.bounds=(CarDrawBounds){0};
	own.dir[0]=0;
	highlightColours=NULL;
	highlightIndices=NULL;
	windowTexOk=highlightTexOk=false;
	brakeLampFade=reverseLampFade=0.0f;
	windowTintLevel=0;
	raceInterior=barchettaDriverWheel=showSecondaryWindow=legacyInnerGlass=false;
	ownDriverSpan=(CarDetailSpan){0,0};
	memset(ownDriverOffset,0,sizeof ownDriverOffset);
	ownDriverUseLow=false;
	ownRoof=0;
	drawBoundsReady=false;
	stats=(CarStats){0};
}

void renderCarPrepareBounds(void)
{
	/* Only a grid needs the extra buffer. Leave room for the remaining
	 * effects, audio and mirror lists on memory-constrained tracks. */
	if (!brakes && linearSpaceFree()>(6u<<20)) {
		brakes=linearAlloc(BRAKE_VERTICES*sizeof *brakes);
		BufInfo_Init(&brakeBuffers);
		if (brakes && BufInfo_Add(&brakeBuffers,brakes,sizeof *brakes,3,0x210)<0) {
			linearFree(brakes);
			brakes=NULL;
		}
	}
	prepareWheelStorage();
	own.bounds=boundCarMesh(&own);
	for (int k=0;k<RACE_CARS_MAX-1;k++) {
		if (rivalBodies[k]) rivalBodies[k]->bounds=boundCarMesh(rivalBodies[k]);
		for (int i=0;detailCars[k] && i<CAR_DETAIL_LEVELS;i++)
			if (detailCars[k]->level[i]) detailCars[k]->level[i]->bounds=boundCarMesh(detailCars[k]->level[i]);
	}
	drawBoundsReady=true;
}

const char *renderCarProbeFirstFrame(bool drawCars,const C3D_FVec planes[DRAW_CLIP_PLANES],float eyeScale,
                                     fpos *origin,bool *posed)
{
	const CarFrameDraw *playerDraw=&carFrameDraws[0];
	const char *clip="unavailable";
	*origin=(fpos){NAN,NAN,NAN};
	*posed=false;
	if (drawCars) {
		const C3D_Mtx *body=&playerDraw->modelViews.part[CAR_BODY];
		*origin=(fpos){body->r[0].w,body->r[1].w,body->r[2].w};
		*posed=playerDraw->modelViews.posed;
		CarDrawBounds localBounds=drawBoundsReady ? own.bounds : boundCarMesh(&own);
		DrawBounds bounds;
		if (isfinite(eyeScale) && carBoundsInView(&bounds,&localBounds,&playerDraw->modelViews))
			clip=drawBoundsOutside(&bounds,planes,eyeScale)?"outside":"not-rejected";
	}
	return clip;
}

CarInfo renderCarInfo(void)
{
	return (CarInfo){
		.batches=own.batchCount, .parts=own.parts.count,
		.lightingCorners=own.lighting.count, .uvScale=(unsigned)(own.lighting.count?own.lighting.uvFactor:64),
		.poseReady=own.poseReady,
		.windowTriangles=windowMesh.vcount/3, .playerWindowTriangles=playerWindowMesh.vcount/3,
		.shadeTriangles=windowShadeMesh.vcount/3, .windowTintLevel=windowTintLevel,
		.highlightTriangles=highlightMesh.vcount/3, .highlightStrips=highlightGroups.count,
	};
}

const CarStats *renderCarStats(void)
{
	return &stats;
}

/* The player's car, which is also the model of opponents without one of their own: body, lamps, glass and paint
 * reflections (render_vram.h). */
void renderCarPlaceVram(void)
{
	for (u32 i=0;i<own.batchCount;i++) renderVramPlace(own.batches[i].texture);
	for (u32 i=0;i<ownLamps.batchCount;i++) renderVramPlace(ownLamps.batches[i].texture);
	if (windowTexOk) renderVramPlace(&environmentTexture);
	if (highlightTexOk) renderVramPlace(&highlightTexture);
}

void renderCarFree(void)
{
	if (wheelGpu) linearFree(wheelGpu);
	wheelGpu=NULL;
	free(wheelStage);
	wheelStage=NULL;
	if (brakes) linearFree(brakes);
	brakes=NULL;
	if (windowTexOk) C3D_TexDelete(&environmentTexture);
	if (highlightTexOk) C3D_TexDelete(&highlightTexture);
	windowTexOk=highlightTexOk=false;
	freeMaterials(ownLamps.batches, &ownLamps.batchCount);
	freeCarMesh(&ownLamps.mesh);
	freeMaterials(steeringBatches, &steeringBatchCount);
	freeCarMesh(&steeringMesh);
	for (unsigned i=0;i<2;i++) {
		freeMaterials(driverMeshes[i].batches,&driverMeshes[i].batchCount);
		freeCarMesh(&driverMeshes[i].mesh);
	}
	freeDriverSet(&ownDriver);
	ownDriverSpan=(CarDetailSpan){0,0};
	memset(ownDriverOffset,0,sizeof ownDriverOffset);
	ownDriverUseLow=false;
	freeMaterials(interiorBatches, &interiorBatchCount);
	freeCarMesh(&interiorMesh);
	freeBody(&own);
	freeMesh(&windowMesh);reflectionFree(&windowNormals);
	freeMesh(&playerWindowMesh);freeMesh(&windowShadeMesh);freeMesh(&secondaryWindowMesh);reflectionFree(&playerWindowNormals);
	freeMesh(&highlightMesh);reflectionFree(&highlightNormals);highlightFree(&highlightGroups);
	if (highlightColours) linearFree(highlightColours);
	highlightColours=NULL;
	if (highlightIndices) linearFree(highlightIndices);
	highlightIndices=NULL;
}

void renderCarFreeOpponents(void)
{
	bool drawn=false;
	for (unsigned i=0;i<7;i++) drawn|=detailStats.drawn[i]!=0;
	if (drawn)
		diagLog("OPPONENT LEVELS drawn l2=%llu l3=%llu l4=%llu l5=%llu full=%llu peak_triangles=%lu drivers=%llu",detailStats.drawn[2],
		        detailStats.drawn[3],detailStats.drawn[4],detailStats.drawn[5],detailStats.drawn[6],
		        (unsigned long)detailStats.peakTriangles,detailStats.driversDrawn);
	if (detailStats.mirrorDrawn || detailStats.mirrorOutside)
		diagLog("OPPONENT MIRROR drawn=%llu outside=%llu",detailStats.mirrorDrawn,detailStats.mirrorOutside);
	memset(&detailStats,0,sizeof detailStats);
	/* Release borrowers before their texture owners. */
	for (int k=RACE_CARS_MAX-2;k>=0;k--) {
		for (unsigned side=0;side<2;side++)
			if (rivals[k].plateReady[side]) C3D_TexDelete(&rivals[k].plate[side]);
		if (rivals[k].suitReady) C3D_TexDelete(&rivals[k].suit);
		if (rivals[k].hlcUv) linearFree(rivals[k].hlcUv);
		memset(&rivals[k],0,sizeof rivals[k]);
		rivalDetail[k]=NULL;
		if (detailCars[k]) {freeDetail(detailCars[k]);detailCars[k]=NULL;}
		if (opponentColours[k]) linearFree(opponentColours[k]);
		opponentColours[k]=NULL;
		free(opponentStaging[k]);
		opponentStaging[k]=NULL;
		rivalBody[k]=NULL;
		if (rivalBodies[k]) {freeBody(rivalBodies[k]);free(rivalBodies[k]);rivalBodies[k]=NULL;}
	}
}
#endif
