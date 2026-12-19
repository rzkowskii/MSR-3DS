/* render_city.c: see render_city.h. */
#ifdef __3DS__
#include "render_city.h"
#include "render_lens.h"
#include "asset_hash.h"
#include "camera_3ds.h"
#include "camera_race.h"
#include "city_cells.h"
#include "city_select.h"
#include "citytime.h"
#include "fog_race.h"
#include "city_order.h"
#include "cheats_rules.h"
#include "effects_wet.h"
#include "render_bounds.h"
#include "render_vram.h"
#include "transparency.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { OPAQUE_EDGE_CHUNK_CORNERS = 384 };
_Static_assert(OPAQUE_EDGE_CHUNK_CORNERS % 3 == 0, "opaque chunks keep complete triangles");
typedef struct { size_t offset, count; } OpaqueChunkSpan;
typedef struct { u32 first, count; u16 batch; } OpaqueDraw;

static IndexedMesh city;
static CpuMesh sky;
/* The area's Horizon model (queue P6, E13 section 7 item 6): drawn after the sky, with no distance limit, whenever the
 * pack has models/horizon.msh and horizon_materials.txt. It covers what the original's selection leaves out. */
enum { MAX_HORIZON_BATCHES = 32 };
static CpuMesh horizon;
static C3D_BufInfo horizonBufs;
static CityBatch horizonBatches[MAX_HORIZON_BATCHES];
static u32 horizonBatchCount;
static bool horizonOk;
static C3D_BufInfo skyBufs;
static C3D_Tex skyTexture;
static float skyUvScale = 1.0f / 64.0f;
static bool cityOk, skyTexOk, skyWorldDepth, grassCheatOn, grassCheatNight;
static CityBatch cityBatches[MAX_CITY_BATCHES];

void renderCitySetGrassCheat(bool on, bool night)
{
	grassCheatOn = on;
	grassCheatNight = night;
}
static u32 cityBatchCount;
/* The opaque materials in file order, each with its box. */
static u16 opaqueBatchIds[MAX_CITY_BATCHES];
static u32 opaqueBatchCount, opaqueTotalCorners;
static DrawBounds opaqueCityBounds[MAX_CITY_BATCHES];
/* Boxes of 384-corner chunks of the big batches, to trim their ends. */
static OpaqueChunkSpan opaqueEdgeSpans[MAX_CITY_BATCHES];
static DrawBounds *opaqueEdgeBounds;
/* One entry per transparent triangle; the visible ones are kept sorted at the front. */
static TransparentTriangle *transparentCity;
static u32 transparentCityCount;
static u16 *transparentIndices;
static bool transparentIndexAvailable;
/* What the transparent pass draws, in drawing order: the visible triangles back to front, batched (transparency.h)
 * when there is the scratch index copy that any order needs. Two lists, to see whether a new view changed it. */
typedef struct { u32 first; u16 batch; } BlendedTriangle;
static BlendedTriangle *blended,*blendedNew;
static u32 blendedCount;
static u16 blendedState[MAX_CITY_BATCHES];   /* materials with one texture and vertex page share a number */
static ScreenBox *blendedBox;
static u32 *blendedKey,*blendedOrder,*blendedNext,*blendedSource;
static TransparentRun *blendedRun;
/* Where this view's transparent runs take their indices: the city's own (STATIC) or the sorted scratch copy. */
static enum { INDEX_PLAN_PENDING, INDEX_PLAN_STATIC, INDEX_PLAN_SORTED } transparentPlan;
/* The last camera's visible lists. City geometry, projection and the look-at up vector are fixed for a race session. */
static float cachedCityCamera[6];
static bool cachedCityView, reuseCityView;
static OpaqueDraw visibleOpaque[MAX_CITY_BATCHES];
static u32 visibleOpaqueCount, visibleOpaqueSpans, visibleOpaqueCorners, visibleOpaqueTrimmed, visibleCount;
static bool fogCity, fogSky;
static u32 fogRgb, clearColor = 0x000000FFu;
static u8 fogSkyAmount;
static C3D_FogLut cityFogLut, mirrorFogLut, horizonFogLut;
static CityStats stats;
/* The box tree (city_cells.h). With it renderCityPrepare, which may run on the worker (render_worker.h), plans the
 * visible opaque list in ordinary memory, and the opaque pass copies it into the linear index buffer before drawing. */
static CityCells cells;
static char cellsPath[256];
static uint32_t cellsMeshFnv, cellsMaterialsCrc;
static u16 *cellIndex;
static u32 cellCapacity;
static CellHistory *cellHistory, *mirrorHistory;
static MeshRange cellWrites;
static u16 *cellSelected;
static u32 *cellFirst,*cellCount;       /* per material batch */
static u8 *cellSkip;                    /* blended batches */
static bool visibleFromCells,cellCopyPending,cachedTwoSided,cachedFrontOrder;
/* Mirror-private selection scratch. The main thread takes it after the rear ticket.
 * Only the main thread writes mirrorCellIndex, after retiring the previous frame. */
static struct {
	C3D_FVec planes[DRAW_CLIP_PLANES];
	float eyeScale;
	u32 spans,draws,corners;
	MeshRange writes;
	bool pending;
} mirrorPlan;
static u16 *mirrorCellIndex,*mirrorCellSelected;
static u32 *mirrorCellFirst,*mirrorCellCount,mirrorCellCapacity;
static CellSpan *mirrorCellSpans;
static uint8_t *mirrorPvsHidden;
static int mirrorVisId;
static OpaqueDraw mirrorOpaque[MAX_CITY_BATCHES];
/* The original's selection (city_select.h). */
static CityPvs pvs;
static char pvsPath[256];
static const CollisionGrid *roads;
static float selectFar,presentFar;   /* the area's Ingame and Presentation draw distances (150 x the multiplier) */
static u8 *nodeIn;           /* the nodes of this view, for the blended triangles */
static int cachedVisId;
static float cachedFarScale = 1.0f;
static bool cachedCut,viewCut;
/* Switch "frontorder": near draws first (queue P5), the materials that share a plane in mesh order (city_order.h).
 * pins is empty unless renderCityOrderLoad ran, and then the draws keep mesh order. */
static CityPins pins;
static float batchDistance[MAX_CITY_BATCHES],batchWeight[MAX_CITY_BATCHES];
static CityOrderGroup orderGroup[MAX_CITY_BATCHES];
static OpaqueDraw fileDraw[MAX_CITY_BATCHES];
static u16 groupOfBatch[MAX_CITY_BATCHES],drawOrder[MAX_CITY_BATCHES];
static u32 orderScratch[2*MAX_CITY_BATCHES];

/* ------------------------------------------------------------------ the indexed city */

static fpos cityPosition(u32 corner)
{
	const CityVtx *v=&city.vtx[city.pageFirst[meshPageOf(&city.pages,corner)]+city.idx[corner]];
	return (fpos){v->x,v->y,v->z};
}

static DrawBounds cityBounds(u32 first,u32 count)
{
	DrawBounds bounds={0};
	for (bool any=false;count;any=true) {
		const u32 page=meshPageOf(&city.pages,first);
		u32 n=city.pages.pageCorner[page+1]-first;
		if (n>count) n=count;
		const DrawBounds piece=boundDrawIndexed(city.vtx+city.pageFirst[page],sizeof *city.vtx,city.idx+first,n);
		if (any) includeDrawBounds(&bounds,&piece);
		else bounds=piece;
		first+=n;
		count-=n;
	}
	return bounds;
}

/* Draws a corner range. *bound is the vertex page the GPU holds (~0u: none), so a pass binds each page once. */
static void drawCityCorners(u32 first,u32 count,u32 *bound)
{
	while (count) {
		const u32 page=meshPageOf(&city.pages,first);
		u32 n=city.pages.pageCorner[page+1]-first;
		if (n>count) n=count;
		if (page!=*bound) {
			C3D_SetBufInfo(&city.page[page]);
			*bound=page;
		}
		C3D_DrawElements(GPU_TRIANGLES,n,C3D_UNSIGNED_SHORT,city.idx+first);
		first+=n;
		count-=n;
	}
}

/* ------------------------------------------------------------------ loading */

RaceLoadStatus renderCityLoadMesh(const char *path,const char *table,const char *sidecar,bool wet,RaceLoadControl *load,
    bool *ready)
{
	CpuMesh corners={0};
	const int length=sidecar ? snprintf(cellsPath,sizeof cellsPath,"%s",sidecar) : 0;
	if (length<0 || (size_t)length>=sizeof cellsPath) cellsPath[0]=0;
	MeshLoadResult cityResult = path ? loadMesh(path, &corners, cellsPath[0] ? &cellsMeshFnv : NULL, load) : MESH_LOAD_MISSING;
	if (cityResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {
		freeMesh(&corners);
		return RACE_LOAD_CANCELLED;
	}
	cityOk = cityResult == MESH_LOAD_OK;
	if (cityOk) {
		if (wet) wetRoadCorners(&corners.pos[0].x,&corners.col[0].r,corners.vcount);
		if (grassCheatOn) cheatsGrassCorners(&corners.pos[0].x,&corners.col[0].r,corners.vcount,grassCheatNight);
		/* The material ranges keep each material inside one vertex page. Without a usable table (the material load
		 * reports it) the mesh is indexed as one range. */
		MeshRange *ranges=malloc(MAX_CITY_BATCHES*sizeof *ranges);
		u32 count=0;
		const bool ranged=ranges && readMaterialRanges(table,corners.vcount,ranges,MAX_CITY_BATCHES,&count,&cellsMaterialsCrc);
		if (!ranged) cellsPath[0]=0;
		cityOk=indexCityMesh(&city,&corners,ranged ? ranges : NULL,count);
		free(ranges);
	}
	*ready=cityOk;
	return pollRaceLoad(load) ? RACE_LOAD_OK : RACE_LOAD_CANCELLED;
}

RaceLoadStatus renderCityLoadSkyMesh(const char *path,RaceLoadControl *load,const char **error)
{
	skyUvScale=1.0f/64.0f;
	skyWorldDepth=false;
	MeshLoadResult skyResult = loadMesh(path,&sky,NULL,load);
	if (skyResult == MESH_LOAD_CANCELLED || !pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	if (skyResult == MESH_LOAD_OK && sky.vcount) {
		float minY=sky.pos[0].y, maxY=sky.pos[0].y;
		int maxAbsUv=0;
		for (u32 i=0;i<sky.vcount;i++) {
			if (sky.pos[i].y<minY) minY=sky.pos[i].y;
			if (sky.pos[i].y>maxY) maxY=sky.pos[i].y;
			const int au=abs((int)sky.uv[i].u), av=abs((int)sky.uv[i].v);
			if (au>maxAbsUv) maxAbsUv=au;
			if (av>maxAbsUv) maxAbsUv=av;
		}
		/* Original load-time Sky transforms (0x8c0759d8, OBS):
		 * 1) 0x8c08d270(0,-100,0) + 0x8c08d308(1.5): radius 1500->2250 m, y [0,731]->[-150,946.5] m.
		 * 2) 0x8c08d770(0xff808080): full vertex colour (disc stores 0xff7f7f7f).
		 * 3) 0x8c0758dc(v > 0 -> 1 - (1 - v) * 0.8): in MSHM's (1 - v) space, v < 64 scales by 0.8.
		 * Guarded on raw disc y bounds so it stays idempotent if a pack pre-transforms sky.msh. */
		if (minY>=-1.0f && maxY>500.0f && maxY<900.0f) {
			const bool upscaleUv=maxAbsUv<512;
			if (upscaleUv) skyUvScale=1.0f/4096.0f;
			for (u32 i=0;i<sky.vcount;i++) {
				sky.pos[i].x*=1.5f;
				sky.pos[i].y=(sky.pos[i].y-100.0f)*1.5f;
				sky.pos[i].z*=1.5f;
				sky.col[i]=(fcol){0x80,0x80,0x80,0xff};
				if (upscaleUv) {
					sky.uv[i].u=(s16)(sky.uv[i].u*64);
					sky.uv[i].v=sky.uv[i].v<64 ? (s16)lroundf((float)sky.uv[i].v*(64.0f*0.8f))
					                           : (s16)(sky.uv[i].v*64);
				} else if (sky.uv[i].v<64) {
					sky.uv[i].v=(s16)lroundf((float)sky.uv[i].v*0.8f);
				}
			}
			skyWorldDepth=true;
			diagLog("RENDER SKY original transform y=[%.1f,%.1f] scale=1.5 v_remap=0.8",
			        (double)minY,(double)maxY);
		} else if (minY<-100.0f && maxY>900.0f) {
			skyWorldDepth=true;
		}
	}
	if (skyResult != MESH_LOAD_OK || !setupBufInfo(&skyBufs,sky.pos,sky.uv,sky.col,sky.vcount)) {
		*error="Could not load the selected sky mesh";return RACE_LOAD_ERROR;
	}
	return RACE_LOAD_OK;
}

RaceLoadStatus renderCityLoadSkyTexture(const char *path,bool *cacheRangesReady,RaceLoadControl *load,
    const char *expectedCrc,const char **error)
{
	skyTexOk=loadBoundTexf(path,&skyTexture,cacheRangesReady,load,expectedCrc);
	if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
	if (!skyTexOk) {*error="Could not load the selected sky texture";return RACE_LOAD_ERROR;}
	return RACE_LOAD_OK;
}

bool renderCityLoadMaterials(const char *assetRoot,const char *table,const char *archivePath,RaceLoadView *loadView,
    RaceLoadControl *load)
{
	return loadMaterials(assetRoot,table,archivePath,city.pages.corners,cityBatches,MAX_CITY_BATCHES,
	                     &cityBatchCount,false,true,loadView,LOAD_VIEW_CITY_TEXTURES,load,NULL);
}

/* Optional: a pack without the two files draws no Horizon (and then the selection is not made default; main.c).
 * Any refusal frees what was read, logs it and leaves the race without one. */
RaceLoadStatus renderCityLoadHorizon(const char *assetRoot,const char *meshPath,const char *table,bool night,
    RaceLoadView *loadView,RaceLoadControl *load)
{
	horizonOk=false;
	FILE *probe=fopen(table,"rb");
	if (!probe) return RACE_LOAD_OK;
	fclose(probe);
	const MeshLoadResult result=loadMesh(meshPath,&horizon,NULL,load);
	if (result==MESH_LOAD_CANCELLED || !pollRaceLoad(load)) {
		freeMesh(&horizon);
		return RACE_LOAD_CANCELLED;
	}
	if (result!=MESH_LOAD_OK) {
		diagLog("RENDER HORIZON not used: model %s",result==MESH_LOAD_MISSING ? "missing" : "unreadable");
		freeMesh(&horizon);
		return RACE_LOAD_OK;
	}
	/* Original load-time Horizon vertex tint (0x8c0759d8 -> 0x8c08d770): 0xff808080 day, 0xff303030 night. */
	const fcol tint=night ? (fcol){0x30,0x30,0x30,0xff} : (fcol){0x80,0x80,0x80,0xff};
	for (u32 i=0;i<horizon.vcount;i++) horizon.col[i]=tint;
	if (!setupBufInfo(&horizonBufs,horizon.pos,horizon.uv,horizon.col,horizon.vcount) ||
	    !loadMaterials(assetRoot,table,NULL,horizon.vcount,horizonBatches,MAX_HORIZON_BATCHES,&horizonBatchCount,true,true,
	                   loadView,LOAD_VIEW_CITY_TEXTURES,load,NULL)) {
		if (!pollRaceLoad(load)) {
			freeMaterials(horizonBatches,&horizonBatchCount);
			freeMesh(&horizon);
			return RACE_LOAD_CANCELLED;
		}
		diagLog("RENDER HORIZON not used: materials rejected");
		freeMaterials(horizonBatches,&horizonBatchCount);
		freeMesh(&horizon);
		return RACE_LOAD_OK;
	}
	horizonOk=true;
	diagLog("RENDER HORIZON ready triangles=%lu batches=%lu night=%u",
	        (unsigned long)(horizon.vcount/3),(unsigned long)horizonBatchCount,(unsigned)night);
	return RACE_LOAD_OK;
}

bool renderCityHorizonReady(void)
{
	return horizonOk;
}

static void cellCorner(const void *user,uint32_t corner,float out[3])
{
	(void)user;
	const fpos p=cityPosition(corner);
	out[0]=p.x; out[1]=p.y; out[2]=p.z;
}

bool renderCitySelects(void)
{
	return pvs.hidden!=NULL;
}

/* PresentationDrawDistance of the area (LOCATIONS.INI [AREA], E13 section 2, OBS) x 150: used while the fly-by plays
 * (0x8c01cb1c). The area is the circuit name's first word; an area not in the table keeps the Ingame distance. */
static float presentationFar(const char *circuit,float ingameFar)
{
	static const struct {const char *area; float multiplier;} table[]={
		{"FISHERMANS",2.0f},{"FINANCIAL",2.0f},{"PACIFIC",2.0f},{"STJAMES",2.2f},{"TRAFALGAR",1.75f},
		{"WESTMINSTER",2.0f},{"ASAKUSA",2.0f},{"SHIBUYA",2.4f},{"SHINJUKU",2.8f}};
	for (unsigned i=0;i<sizeof table/sizeof *table;i++) {
		const size_t n=strlen(table[i].area);
		if (!strncmp(circuit,table[i].area,n) && (circuit[n]==' ' || circuit[n]=='_' || !circuit[n])) return 150.0f*table[i].multiplier;
	}
	return ingameFar;
}

void renderCitySetSelection(bool wanted,const char *path,const char *fogTables,const char *circuit,
    const CollisionGrid *grid)
{
	if (!wanted) return;
	const int length=path ? snprintf(pvsPath,sizeof pvsPath,"%s",path) : 0;
	if (length<0 || (size_t)length>=sizeof pvsPath) pvsPath[0]=0;
	roads=grid;
	selectFar=presentFar=0.0f;
	if (!pvsPath[0]) return;
	/* The draw distance is the area's alone: any date and weather give it. */
	FogRaceTables *tables=malloc(sizeof *tables);
	FogRaceScene *scene=malloc(sizeof *scene);
	const CityDate noon={.hour=12,.day=1,.month=6,.year=2000};
	if (tables && scene && circuit && fogRaceRead(tables,fogTables) &&
	    fogRaceSelect(tables,circuit,&noon,citytimeHomeGmt(),0,0,scene)) selectFar=scene->farClip;
	if (selectFar>0.0f) presentFar=presentationFar(circuit,selectFar);
	free(tables);
	free(scene);
	if (!(selectFar>0.0f)) diagLog("RENDER SELECT not used: no draw distance for this circuit (fog_race.bin)");
}

/* After the cells: the visibility sets. Any refusal is logged and leaves the cut by the view alone. */
static void loadCityPvs(void)
{
	if (!(selectFar>0.0f) || !cells.nodes) return;
	FILE *f=fopen(pvsPath,"rb");
	const char *error=f ? NULL : "missing";
	void *file=NULL;
	size_t size=0;
	if (f) {
		long bytes=-1;
		if (!fseek(f,0,SEEK_END)) bytes=ftell(f);
		if (bytes<=0 || bytes>4*1024*1024 || fseek(f,0,SEEK_SET)) error="unreadable";
		else if (!(file=malloc((size_t)bytes))) error="no memory";
		else if (fread(file,1,(size_t)bytes,f)!=(size_t)bytes) error="unreadable";
		else size=(size_t)bytes;
		fclose(f);
	}
	if (error) free(file);
	else error=cityPvsParse(&pvs,file,size,((const CellsHeader *)cells.file)->cityNodes);
	if (!error && !(nodeIn=malloc(cells.nodes))) {
		error="no memory";
		cityPvsFree(&pvs);
	}
	if (error) {
		diagLog("RENDER SELECT not used: %s",error);
		return;
	}
	/* Blended triangles are cut by their node too. */
	u32 *start=malloc(cityBatchCount*sizeof *start);
	u32 next=0;
	for (u32 i=0;start && i<cityBatchCount;i++) if (cityBatches[i].mode==2) {
		start[i]=next;
		next+=cityBatches[i].count/3;
	}
	for (u32 n=0;start && n<cells.nodes;n++)
		for (u32 r=cells.node[n].firstRange;r<cells.node[n].firstRange+cells.node[n].rangeCount;r++) {
			const CellRange *range=&cells.range[r];
			if (cityBatches[range->batch].mode!=2) continue;
			const u32 triangle=start[range->batch]+(range->firstCorner-cityBatches[range->batch].first)/3;
			for (u32 t=0;t<range->tris;t++) transparentCity[triangle+t].node=n;
		}
	if (!start) {
		diagLog("RENDER SELECT not used: no memory");
		cityPvsFree(&pvs);
		return;
	}
	free(start);
	diagLog("RENDER SELECT original visibility and draw_distance=%.1f",(double)selectFar);
}

void renderCityOrderLoad(void)
{
	if (pins.batches) return;
	if (!cells.nodes) {
		diagLog("RENDER ORDER not used: no box tree");
		return;
	}
	MeshRange *ranges=malloc(cityBatchCount*sizeof *ranges);
	const u64 start=svcGetSystemTick();
	for (u32 i=0;ranges && i<cityBatchCount;i++) ranges[i]=(MeshRange){cityBatches[i].first,cityBatches[i].count};
	if (ranges && cityPinsBuild(&pins,ranges,cityBatchCount,cellSkip,cellCorner,NULL))
		diagLog("RENDER ORDER ready pins=%lu ms=%.1f",(unsigned long)pins.pins,
		        (svcGetSystemTick()-start)*1000.0/SYSCLOCK_ARM11);
	else diagLog("RENDER ORDER not used: no memory");
	free(ranges);
}

/* Reads and checks the sidecar and allocates the gathering scratch. Every refusal is logged and leaves the city drawn
 * material by material. */
static void loadCityCells(void)
{
	if (!cellsPath[0] || !city.vtx || !cityBatchCount) return;
	FILE *f=fopen(cellsPath,"rb");
	const char *error=f ? NULL : "missing";
	void *file=NULL;
	size_t size=0;
	if (f) {
		long bytes=-1;
		if (!fseek(f,0,SEEK_END)) bytes=ftell(f);
		if (bytes<=0 || bytes>4*1024*1024 || fseek(f,0,SEEK_SET)) error="unreadable";
		else if (!(file=malloc((size_t)bytes))) error="no memory";
		else if (fread(file,1,(size_t)bytes,f)!=(size_t)bytes) error="unreadable";
		else size=(size_t)bytes;
		fclose(f);
	}
	MeshRange *ranges=NULL;
	if (!error) {
		ranges=malloc(cityBatchCount*sizeof *ranges);
		if (!ranges) error="no memory";
		else for (u32 i=0;i<cityBatchCount;i++) {
			ranges[i]=(MeshRange){cityBatches[i].first,cityBatches[i].count};
			/* A material in two vertex pages would need two draws; no city has one. */
			if (meshPageOf(&city.pages,ranges[i].first)!=meshPageOf(&city.pages,ranges[i].first+ranges[i].count-1))
				error="a material spans two vertex pages";
		}
	}
	if (error) free(file);
	else error=cityCellsParse(&cells,file,size,city.pages.corners,cellsMeshFnv,cellsMaterialsCrc,ranges,cityBatchCount);
	free(ranges);
	if (!error) {
		/* Room for every opaque triangle, so that no view can fail to fit (2 bytes a corner, at most 630 KB). */
		cellCapacity=opaqueTotalCorners;
		cellSelected=malloc(cells.nodes*sizeof *cellSelected);
		cellFirst=malloc(cityBatchCount*sizeof *cellFirst);
		cellCount=malloc(cityBatchCount*sizeof *cellCount);
		cellSkip=malloc(cityBatchCount);
		if (cellCapacity) cellIndex=linearMemAlign(cellCapacity*sizeof *cellIndex,0x80);
		if (!cellSelected || !cellFirst || !cellCount || !cellSkip || !cellIndex) error="no memory";
		else for (u32 i=0;i<cityBatchCount;i++) cellSkip[i]=cityBatches[i].mode==2;
	}
	if (error) {
		diagLog("RENDER CELLS not used: %s",error);
		cityCellsFree(&cells);
		return;
	}
	const u64 start=svcGetSystemTick();
	if (!cityCellsBuildRuns(&cells,cellSkip,cellCorner,NULL)) diagLog("RENDER CELLS back faces left to the GPU: no memory");
	else {
		uint8_t twoSided[MAX_CITY_BATCHES]={0};
		bool anyTwoSided=false;
		for (u32 i=0;i<cityBatchCount;i++) if (cityBatches[i].twoSided) { twoSided[i]=1; anyTwoSided=true; }
		if (anyTwoSided) cityCellsKeepBothSides(&cells,twoSided);
	}
	diagLog("RENDER CELLS tree nodes=%lu ranges=%lu runs=%lu index_buffer=%lu runs_ms=%.1f",(unsigned long)cells.nodes,
	        (unsigned long)cells.ranges,(unsigned long)cells.runs,(unsigned long)(cellCapacity*sizeof *cellIndex),
	        (svcGetSystemTick()-start)*1000.0/SYSCLOCK_ARM11);
}

/* Splits the city batches into the opaque list (material order, with bounds) and one entry per transparent triangle. */
RaceLoadStatus renderCityBuildDrawLists(RaceLoadControl *load,const char **error)
{
	for (u32 i=0;i<cityBatchCount;i++) {
		const CityBatch *batch=&cityBatches[i];
		if (batch->mode==2) transparentCityCount+=batch->count/3;
		else {
			opaqueBatchIds[opaqueBatchCount++]=(u16)i;
			opaqueTotalCorners+=batch->count;
			opaqueCityBounds[i]=cityBounds(batch->first,batch->count);
		}
	}
	if (transparentCityCount) {
		transparentCity=calloc(transparentCityCount,sizeof(*transparentCity));
		if (!transparentCity) {*error="Could not allocate transparent city ordering";return RACE_LOAD_ERROR;}
		u32 out=0;
		for (u32 i=0;i<cityBatchCount;i++) if (cityBatches[i].mode==2) {
			if (!pollRaceLoad(load)) return RACE_LOAD_CANCELLED;
			for (u32 first=cityBatches[i].first;first<cityBatches[i].first+cityBatches[i].count;first+=3) {
				fpos a=cityPosition(first),b=cityPosition(first+1),c=cityPosition(first+2);
				TransparentTriangle *t=&transparentCity[out++];
				*t=(TransparentTriangle){
					.x=(a.x+b.x+c.x)/3,.y=(a.y+b.y+c.y)/3,.z=(a.z+b.z+c.z)/3,
					.first=first,.batch=i};
				float radiusSquared=0.0f;
				for (unsigned j=0;j<3;j++) {
					fpos p=cityPosition(first+j);
					float x=p.x-t->x,y=p.y-t->y,z=p.z-t->z;
					radiusSquared=fmaxf(radiusSquared,x*x+y*y+z*z);
				}
				t->radius=sqrtf(radiusSquared)+0.05f;
			}
		}
		for (u32 i=0;i<cityBatchCount;i++) {
			u32 same=i;
			for (u32 j=0;j<i && same==i;j++)
				if (cityBatches[j].mode==2 && cityBatches[j].texture==cityBatches[i].texture &&
				    cityBatches[j].twoSided==cityBatches[i].twoSided) same=j;
			blendedState[i]=(u16)same;
		}
		blended=malloc(transparentCityCount*sizeof *blended);
		blendedNew=malloc(transparentCityCount*sizeof *blendedNew);
		if (!blended || !blendedNew) {*error="Could not allocate transparent city ordering";return RACE_LOAD_ERROR;}
	}
	loadCityCells();
	loadCityPvs();
	return RACE_LOAD_OK;
}

void renderCitySetFog(const SceneFog *sceneFog,float nearPlane,float farPlane)
{
	fogCity=(sceneFog->passes&SCENE_FOG_CITY)!=0;
	fogSky=(sceneFog->passes&SCENE_FOG_SKY)!=0;
	fogRgb=((sceneFog->rgb>>16)&0xff)|(sceneFog->rgb&0xff00)|((sceneFog->rgb&0xff)<<16);
	fogSkyAmount=sceneFog->coefficient[0];
	/* Original PVR background plane (0x8c02a93e -> 0x8c02b1a2 -> 0x8c11cf00/0x8c11dea0): race task list
	 * passes _DAT_8c4b1b14 (sceneFog->rgb 0x00RRGGBB); C3D_RenderTargetClear expects 0xRRGGBBAA. */
	clearColor=(fogCity || fogSky) ? (((sceneFog->rgb&0xffffffu)<<8)|0xffu) : 0x000000ffu;
	if (fogCity) {
		float fogData[2 * SCENE_FOG_ENTRIES];
		sceneFogLut(sceneFog,nearPlane,farPlane,fogData);
		FogLut_FromArray(&cityFogLut,fogData);
		sceneFogLut(sceneFog,0.5f,900.0f,fogData);   /* rear mirror lens (camera_3ds.c:338) */
		FogLut_FromArray(&mirrorFogLut,fogData);
		sceneFogLut(sceneFog,1.0f,10000.0f,fogData); /* pre-city Horizon fallback lens when far < 10000 */
		FogLut_FromArray(&horizonFogLut,fogData);
		C3D_FogColor(fogRgb);
		C3D_FogLutBind(&cityFogLut);
	}
}

u32 renderCityClearColor(void)
{
	return clearColor;
}

void renderCityBindMirrorFog(bool mirror)
{
	if (!fogCity) return;
	C3D_FogLutBind(mirror ? &mirrorFogLut : &cityFogLut);
}

static size_t opaqueEdgeChunkCount(const CityBatch *batch)
{
	if (!city.vtx || batch->mode > 1 || batch->count < 2 * OPAQUE_EDGE_CHUNK_CORNERS ||
	    batch->first % 3 || batch->count % 3 || batch->first > city.pages.corners ||
	    batch->count > city.pages.corners - batch->first) return 0;
	return 1 + (batch->count - 1) / OPAQUE_EDGE_CHUNK_CORNERS;
}

static DrawBounds *prepareOpaqueEdgeBounds(OpaqueChunkSpan spans[MAX_CITY_BATCHES], size_t *chunkCount)
{
	*chunkCount = 0;
	memset(spans, 0, sizeof(*spans) * MAX_CITY_BATCHES);
	size_t total = 0;
	for (u32 i = 0; i < cityBatchCount; i++) {
		size_t count = opaqueEdgeChunkCount(&cityBatches[i]);
		if (count > SIZE_MAX / sizeof(DrawBounds) - total) return NULL;
		total += count;
	}
	if (!total) return NULL;
	DrawBounds *bounds = malloc(total * sizeof *bounds);
	if (!bounds) return NULL;
	size_t next = 0;
	for (u32 i = 0; i < cityBatchCount; i++) {
		const CityBatch *batch = &cityBatches[i];
		const DrawBounds *coarse = &opaqueCityBounds[i];
		const size_t chunks = opaqueEdgeChunkCount(batch);
		if (!chunks) continue;
		if (aptShouldClose()) { free(bounds); return NULL; }
		bool safe = isfinite(coarse->scale);
		for (size_t j = 0; safe && j < chunks; j++) {
			const u32 offset = (u32)(j * OPAQUE_EDGE_CHUNK_CORNERS);
			const u32 left = batch->count - offset;
			const u32 count = left < OPAQUE_EDGE_CHUNK_CORNERS ? left : OPAQUE_EDGE_CHUNK_CORNERS;
			DrawBounds chunk = cityBounds(batch->first + offset, count);
			/* The mesh loader admits only finite positions. Check containment before
			 * reusing the material's conservative precision margin for a smaller bound. */
			safe = isfinite(chunk.scale) &&
			       coarse->minimum.x <= chunk.minimum.x && chunk.maximum.x <= coarse->maximum.x &&
			       coarse->minimum.y <= chunk.minimum.y && chunk.maximum.y <= coarse->maximum.y &&
			       coarse->minimum.z <= chunk.minimum.z && chunk.maximum.z <= coarse->maximum.z;
			chunk.scale = coarse->scale;
			bounds[next + j] = chunk;
		}
		if (safe) spans[i] = (OpaqueChunkSpan){next, chunks};
		next += chunks;
		diagProgress();
	}
	*chunkCount = total;
	return bounds;
}

/* Optional scratch (the sorted transparent indices) and the edge boxes. Call after the race's required linear
 * allocations. */
void renderCityPrepareScratch(void)
{
	if (transparentCityCount) {
		size_t indexBytes=transparentCityCount * 3 * sizeof *transparentIndices;
		transparentIndices=linearMemAlign(indexBytes,0x80);
		if (transparentIndices)
			diagLog("TRANSPARENT index scratch bytes=%lu pages=%lu",(unsigned long)indexBytes,(unsigned long)city.pages.pages);
		else diagLog("TRANSPARENT static index fallback: index scratch unavailable");
	}
	transparentIndexAvailable=transparentIndices!=NULL;
	transparentPlan=INDEX_PLAN_PENDING;
	if (transparentIndexAvailable) {
		const size_t n=transparentCityCount;
		blendedBox=malloc(n*sizeof *blendedBox);
		blendedKey=malloc(4*n*sizeof *blendedKey);
		blendedRun=malloc(n*sizeof *blendedRun);
		if (blendedBox && blendedKey && blendedRun) {
			blendedOrder=blendedKey+n;
			blendedNext=blendedKey+2*n;
			blendedSource=blendedKey+3*n;
		} else diagLog("TRANSPARENT not batched: no memory");
	}
	opaqueEdgeBounds=prepareOpaqueEdgeBounds(opaqueEdgeSpans,&stats.opaqueEdgeChunks);
	if (cells.nodes && opaqueTotalCorners && camMirrorOn()) {
		const u32 cap=opaqueTotalCorners<98304u ? opaqueTotalCorners : 98304u;
		mirrorCellSelected=malloc(cells.nodes*sizeof *mirrorCellSelected);
		mirrorCellFirst=malloc(cityBatchCount*sizeof *mirrorCellFirst);
		mirrorCellCount=malloc(cityBatchCount*sizeof *mirrorCellCount);
		mirrorCellSpans=malloc((size_t)cells.spanCapacity*sizeof *mirrorCellSpans);
		mirrorCellIndex=linearMemAlign(cap*sizeof *mirrorCellIndex,0x80);
		if (pvs.block && pvs.nodes) mirrorPvsHidden=calloc(pvs.nodes,1);
		if (mirrorCellSelected && mirrorCellFirst && mirrorCellCount && mirrorCellSpans && mirrorCellIndex &&
		    (!pvs.block || !pvs.nodes || mirrorPvsHidden)) {
			mirrorCellCapacity=cap;
			mirrorVisId=-2;
			diagLog("RENDER MIRROR CELLS ready index_buffer=%lu pvs=%u",
			        (unsigned long)(cap*sizeof *mirrorCellIndex),(unsigned)(mirrorPvsHidden!=NULL));
		} else {
			if (mirrorCellIndex) linearFree(mirrorCellIndex);
			mirrorCellIndex=NULL;
			free(mirrorCellSelected);mirrorCellSelected=NULL;
			free(mirrorCellFirst);mirrorCellFirst=NULL;
			free(mirrorCellCount);mirrorCellCount=NULL;
			free(mirrorCellSpans);mirrorCellSpans=NULL;
			free(mirrorPvsHidden);mirrorPvsHidden=NULL;
			mirrorCellCapacity=0;
			diagLog("RENDER MIRROR CELLS not used: no memory");
		}
	}
	/* Optional ordinary memory only. The original linear buffers are also the caches. */
	if (cellCapacity) cellHistory=cityCellsHistory(cityBatchCount,cellCapacity);
	if (mirrorCellCapacity) mirrorHistory=cityCellsHistory(cityBatchCount,mirrorCellCapacity);
}

/* ------------------------------------------------------------------ video memory (queue P7) */

void renderCityPlaceSky(void)
{
	if (skyTexOk) renderVramPlace(&skyTexture);
}

/* The city's textures in the order of the sidecar's ranks (pixels won per byte along the route,
 * city_cells_format.h), while there is room. Without a sidecar there is no ranking and they stay. */
void renderCityPlaceTextures(void)
{
	if (cells.vramRank) {
		for (unsigned rank=0;rank<CITY_VRAM_RANK_UNSEEN;rank++)
			for (u32 i=0;i<cityBatchCount;i++)
				if (cells.vramRank[i]==rank) renderVramPlace(cityBatches[i].texture);
	}
	for (u32 i=0;horizonOk && i<horizonBatchCount;i++) renderVramPlace(horizonBatches[i].texture);
}

/* ------------------------------------------------------------------ visibility */

static bool opaqueTrimPlanesValid(const C3D_FVec planes[DRAW_CLIP_PLANES], float eyeScale)
{
	if (!isfinite(eyeScale)) return false;
	for (unsigned p = 0; p < DRAW_CLIP_PLANES; p++) {
		const C3D_FVec v = planes[p];
		if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z) || !isfinite(v.w) ||
		    (v.x == 0.0f && v.y == 0.0f && v.z == 0.0f)) return false;
	}
	return true;
}

static void trimOpaqueEdges(OpaqueDraw *draw, OpaqueChunkSpan span, const DrawBounds *bounds,
                            size_t chunkCount, const C3D_FVec planes[DRAW_CLIP_PLANES], float eyeScale)
{
	if (span.count < 2 || span.offset > chunkCount || span.count > chunkCount - span.offset ||
	    !draw->count || draw->first % 3 || draw->count % 3 || draw->count > UINT32_MAX - draw->first ||
	    span.count != 1 + (draw->count - 1) / OPAQUE_EDGE_CHUNK_CORNERS) return;
	bounds += span.offset;
	size_t first = 0, end = span.count;
	while (first < end && drawBoundsOutside(&bounds[first], planes, eyeScale)) first++;
	if (first == end) { draw->count = 0; return; }
	/* Keep interior chunks, including invisible ones, to preserve a single draw. */
	while (end > first + 1 && drawBoundsOutside(&bounds[end - 1], planes, eyeScale)) end--;
	const u32 skip = (u32)(first * OPAQUE_EDGE_CHUNK_CORNERS);
	const u32 stop = end == span.count ? draw->count : (u32)(end * OPAQUE_EDGE_CHUNK_CORNERS);
	if (skip >= stop || stop > draw->count) return;
	draw->first += skip;
	draw->count = stop - skip;
}

/* The pixels of one unit of tangent, from the lens: its first row spans the 240 lines of the screen, its second the
 * 400 columns (800 in wide mode, where the smaller figure is only the more careful one). */
static float focalPixels(const C3D_Mtx *projection)
{
	const C3D_FVec a=projection->r[0],b=projection->r[1];
	return fminf(120.0f*sqrtf(a.x*a.x+a.y*a.y+a.z*a.z),200.0f*sqrtf(b.x*b.x+b.y*b.y+b.z*b.z));
}

/* Same for the non-tilted 128x32 rear-mirror target (camera_3ds.c). */
static float mirrorFocalPixels(const C3D_Mtx *projection)
{
	const C3D_FVec a=projection->r[0],b=projection->r[1];
	return fminf(64.0f*sqrtf(a.x*a.x+a.y*a.y+a.z*a.z),16.0f*sqrtf(b.x*b.x+b.y*b.y+b.z*b.z));
}

/* Reorders the view's draws (in mesh order on entry, none of them split), near before far. */
static void orderCityView(u32 nodes,const float eye[3])
{
	if (!visibleOpaqueCount) return;
	cityOrderDistances(&cells,cellSelected,nodes,eye,batchDistance,batchWeight);
	memset(groupOfBatch,0xff,cityBatchCount*sizeof *groupOfBatch);
	u32 group=0;
	float nearest=INFINITY;
	for (u32 i=0;i<opaqueBatchCount;i++) {
		const u16 id=opaqueBatchIds[i];
		if (!cellCount[id]) continue;
		/* The draws were merged from these materials in this order: the next draw starts at its first one. */
		if (group+1<visibleOpaqueCount && visibleOpaque[group+1].batch==id) {
			orderGroup[group].key=cityOrderKey(nearest);
			group++;
			nearest=INFINITY;
		}
		if (visibleOpaque[group].batch==id) orderGroup[group].lo=id;
		orderGroup[group].hi=id;
		groupOfBatch[id]=(u16)group;
		nearest=fminf(nearest,batchDistance[id]);
	}
	orderGroup[group].key=cityOrderKey(nearest);
	cityOrderSort(&pins,orderGroup,visibleOpaqueCount,groupOfBatch,drawOrder,orderScratch);
	memcpy(fileDraw,visibleOpaque,visibleOpaqueCount*sizeof *fileDraw);
	for (u32 i=0;i<visibleOpaqueCount;i++) {
		visibleOpaque[i]=fileDraw[drawOrder[i]];
		if (drawOrder[i]!=i) stats.orderMoved++;
	}
	stats.orderViews++;
}

/* Both views keep file order. Merge neighbours only if their retained indices also touch. */
static u32 opaqueDrawList(OpaqueDraw *out,const u32 *first,const u32 *count,u32 *corners,u32 *materials)
{
	u32 draws=0;
	*corners=0;
	if (materials) *materials=0;
	for (u32 i=0;i<opaqueBatchCount;i++) {
		const u16 id=opaqueBatchIds[i];
		if (!count[id]) continue;
		const CityBatch *batch=&cityBatches[id];
		if (materials) (*materials)++;
		*corners+=count[id];
		if (draws) {
			OpaqueDraw *previous=&out[draws-1];
			const CityBatch *material=&cityBatches[previous->batch];
			if (previous->first+previous->count==first[id] && material->texture==batch->texture &&
			    material->mode==batch->mode && material->twoSided==batch->twoSided &&
			    meshPageOf(&city.pages,material->first)==meshPageOf(&city.pages,batch->first)) {
				previous->count+=count[id];
				continue;
			}
		}
		out[draws++]=(OpaqueDraw){first[id],count[id],id};
	}
	return draws;
}

/* The visible opaque list from the box tree: the triangles of every node in view, material by material, planned for
 * the index buffer. viewer NULL keeps the back faces. False when this view cannot be gathered. Worker-safe. */
static bool gatherCityView(const C3D_FVec planes[DRAW_CLIP_PLANES],const CellViewer *viewer,float eyeScale,
    const CellCut *cut,const float *frontEye)
{
	_Static_assert((int)CITY_CELL_PLANES==(int)DRAW_CLIP_PLANES,"the cell walk takes the draw clip planes");
	float plane[CITY_CELL_PLANES][4];
	for (unsigned p=0;p<CITY_CELL_PLANES;p++) {
		plane[p][0]=planes[p].x; plane[p][1]=planes[p].y; plane[p][2]=planes[p].z; plane[p][3]=planes[p].w;
	}
	const u32 nodes=cityCellsSelectCut(&cells,plane,eyeScale,cut,cellSelected);
	uint32_t back=0;
	uint32_t outside=0;
	CellViewer clipped;
	if (viewer) {
		clipped=*viewer;
		clipped.plane=plane;
		clipped.outsideCorners=&outside;
	}
	if (!cityCellsPlan(&cells,cellSelected,nodes,cellSkip,viewer ? &clipped : NULL,cellCapacity,cellFirst,cellCount,&back))
		return false;
	stats.cellOutsideCorners+=outside;
	/* A skipped nonblocking frame didn't commit its writes. An unchanged camera keeps that
	 * pending plan intact, but a replacement plan must start from an empty history. */
	if (cellCopyPending) cityCellsDiscard(cellHistory);
	const u32 last=cityBatchCount-1;
	cellWrites=cityCellsReuse(cellHistory,cells.span,&cells.spans,cellFirst,cellCount,cellFirst[last]+cellCount[last]);
	visibleOpaqueCount=opaqueDrawList(visibleOpaque,cellFirst,cellCount,&visibleOpaqueCorners,&visibleOpaqueSpans);
	if (cut) {
		memset(nodeIn,0,cells.nodes);
		for (u32 i=0;i<nodes;i++) nodeIn[cellSelected[i]]=1;
	}
	if (frontEye && pins.batches) orderCityView(nodes,frontEye);
	cellCopyPending=true;
	stats.cellViews++;
	stats.cellNodes+=nodes;
	stats.cellCorners+=visibleOpaqueCorners;
	stats.cellBackCorners+=back;
	if (visibleOpaqueCorners>stats.cellPeakCorners) stats.cellPeakCorners=visibleOpaqueCorners;
	return true;
}

/* Builds the drawing list from the sorted visible triangles; true when it differs from the last one. Back faces that
 * cannot draw are left out (unless the view is two-sided) and the rest batched, which changes no pixel. Worker-safe. */
static bool buildBlendedList(const C3D_Mtx *clipMatrix,bool twoSided)
{
	u32 count=0;
	if (blendedSource) {
		float clip[3][4];
		const unsigned row[3]={0,1,3};
		for (unsigned r=0;r<3;r++) {
			const C3D_FVec v=clipMatrix->r[row[r]];
			clip[r][0]=v.x; clip[r][1]=v.y; clip[r][2]=v.z; clip[r][3]=v.w;
		}
		for (u32 i=0;i<visibleCount;i++) {
			const TransparentTriangle *t=&transparentCity[i];
			float corner[3][3];
			for (unsigned k=0;k<3;k++) cellCorner(NULL,t->first+k,corner[k]);
			const bool keepBoth=twoSided || cityBatches[t->batch].twoSided;
			if (!transparencyScreenBox(clip,corner,!keepBoth,&blendedBox[count])) continue;
			/* Include each triangle's vertex page so a single material spanning >65,536 vertices still batches per page. */
			blendedKey[count]=(u32)blendedState[t->batch]*MESH_PAGES + meshPageOf(&city.pages,t->first);
			blendedSource[count]=i;
			count++;
		}
		transparencyBatch(blendedBox,blendedKey,count,blendedOrder,blendedRun,blendedNext);
	} else count=visibleCount;
	bool changed=count!=blendedCount;
	for (u32 i=0;i<count;i++) {
		const TransparentTriangle *t=&transparentCity[blendedSource ? blendedSource[blendedOrder[i]] : i];
		blendedNew[i]=(BlendedTriangle){t->first,(u16)t->batch};
		if (!changed && blended[i].first!=t->first) changed=true;
	}
	BlendedTriangle *previous=blended;
	blended=blendedNew;
	blendedNew=previous;
	blendedCount=count;
	return changed;
}

/* The visible opaque spans and the sorted visible transparent triangles for this camera, kept while it does not move. */
void renderCityPrepare(const C3D_Mtx *projection,const C3D_Mtx *view,C3D_FVec eye,C3D_FVec at,float eyeScale,bool drawScene,
    bool twoSided,bool frontOrder,const CityViewer *who)
{
	const float cityCamera[6]={eye.x,eye.y,eye.z,at.x,at.y,at.z};
	/* The order's pins hold for culled faces only. */
	frontOrder=frontOrder && !twoSided;
	/* The visibility id is looked up every frame: a trackside camera can hold still while the car it follows takes
	 * the view to another set. */
	const bool pvsCut=pvs.hidden && roads && !who->freeCamera;
	/* The fly-by has no visibility sets, but the original draws it with the Presentation distance (E13 section 2). */
	const bool presentation=pvs.hidden && who->flyby && presentFar>0.0f;
	const bool cut=pvsCut || presentation;
	const float farScale=(!presentation && who->farScale>0.0f && who->farScale<1.0f) ? who->farScale : 1.0f;
	const int visId=pvsCut ? cityViewId(roads,cityCamera,who->car,who->tv) : -1;
	reuseCityView=cachedCityView && cachedTwoSided==twoSided && cachedFrontOrder==frontOrder && cachedCut==cut &&
	              cachedVisId==visId && cachedFarScale==farScale && !memcmp(cachedCityCamera,cityCamera,sizeof cityCamera);
	if (drawScene && cityBatchCount && !reuseCityView) {
		C3D_Mtx cityClip;
		C3D_FVec cityPlanes[DRAW_CLIP_PLANES];
		Mtx_Multiply(&cityClip,projection,view);
		makeDrawClipPlanes(cityPlanes,&cityClip);
		visibleOpaqueCount=visibleOpaqueSpans=visibleOpaqueCorners=visibleOpaqueTrimmed=visibleCount=0;
		const bool planesValid=opaqueTrimPlanesValid(cityPlanes,eyeScale);
		const bool trimOpaque=opaqueEdgeBounds && planesValid;
		const CellViewer viewer={{eye.x,eye.y,eye.z},eyeScale,focalPixels(projection),NULL,NULL};
		const CellCut original={{eye.x,eye.y,eye.z},presentation ? presentFar : selectFar*farScale,
		                        pvsCut ? cityPvsHidden(&pvs,&cells,visId) : NULL,NULL};
		visibleFromCells=cells.nodes && planesValid && cellCapacity &&
		                 gatherCityView(cityPlanes,twoSided ? NULL : &viewer,eyeScale,cut ? &original : NULL,
		                                frontOrder ? cityCamera : NULL);
		viewCut=cut && visibleFromCells;
		cachedTwoSided=twoSided;
		cachedFrontOrder=frontOrder;
		cachedCut=cut;
		cachedVisId=visId;
		cachedFarScale=farScale;
		if (cells.nodes && !visibleFromCells) stats.cellFallbacks++;
		/* Without the tree: whole materials, in original material order. */
		for (u32 i=0;i<opaqueBatchCount && !visibleFromCells;i++) {
			u16 id=opaqueBatchIds[i];
			if (drawBoundsOutside(&opaqueCityBounds[id],cityPlanes,eyeScale)) continue;
			const CityBatch *batch=&cityBatches[id];
			OpaqueDraw draw={batch->first,batch->count,id};
			if (trimOpaque) trimOpaqueEdges(&draw,opaqueEdgeSpans[id],opaqueEdgeBounds,stats.opaqueEdgeChunks,cityPlanes,eyeScale);
			visibleOpaqueTrimmed+=batch->count-draw.count;
			if (!draw.count) continue;
			visibleOpaqueSpans++;
			visibleOpaqueCorners+=draw.count;
			if (visibleOpaqueCount) {
				OpaqueDraw *previous=&visibleOpaque[visibleOpaqueCount-1];
				const CityBatch *material=&cityBatches[previous->batch];
				if (previous->first+previous->count==draw.first &&
				    material->texture==batch->texture && material->mode==batch->mode &&
				    material->twoSided==batch->twoSided &&
				    meshPageOf(&city.pages,previous->first)==meshPageOf(&city.pages,draw.first)) {
					previous->count+=draw.count;
					continue;
				}
			}
			visibleOpaque[visibleOpaqueCount++]=draw;
		}
		bool finiteDepths=true;
		if (transparentCityCount) {
			const float cameraForward[3]={at.x-eye.x,at.y-eye.y,at.z-eye.z};
			/* Keep the discarded suffix so triangles can return after camera motion. */
			for (u32 i=0;i<transparentCityCount;i++) {
				TransparentTriangle *t=&transparentCity[i];
				bool visible=!viewCut || nodeIn[t->node];
				for (unsigned p=0;visible && p<DRAW_CLIP_PLANES;p++) {
					C3D_FVec v=cityPlanes[p];
					if (v.x*t->x+v.y*t->y+v.z*t->z+v.w < -t->radius) {visible=false;break;}
				}
				if (!visible) continue;
				if (i!=visibleCount) {
					TransparentTriangle saved=transparentCity[visibleCount];
					transparentCity[visibleCount]=*t;
					*t=saved;
				}
				visibleCount++;
			}
			bool reordered;
			finiteDepths=transparencySortTracked(transparentCity,visibleCount,cityCamera,cameraForward,&reordered);
			/* An unchanged list names the same GPU indices. */
			if (buildBlendedList(&cityClip,twoSided) || !finiteDepths) transparentPlan=INDEX_PLAN_PENDING;
			if (visibleCount>1) {
				stats.transparentSortCalls++;
				if (!reordered) stats.transparentAlreadyOrdered++;
			}
		}
		cachedCityView=finiteDepths;
		for (unsigned i=0;i<sizeof cityCamera / sizeof cityCamera[0];i++) {
			if (!isfinite(cityCamera[i])) cachedCityView=false;
		}
		if (cachedCityView) memcpy(cachedCityCamera,cityCamera,sizeof cityCamera);
	}
}

void renderCityCountFrame(bool drawScene)
{
	if (drawScene && cityBatchCount) {
		if (reuseCityView) stats.cityViewReusedFrames++;
		else stats.cityViewRebuiltFrames++;
	}
}

/* ------------------------------------------------------------------ drawing */

/* City, barrier and route triangles are one-sided in the original, opaque, cut-out and blended alike: front is
 * counter-clockwise on screen (qa/evidence/E-P4-city-culling.md). Each city pass sets this and restores
 * GPU_CULL_NONE, which every other pass expects. twoSided: the render_exp "nocull" experiment. */
static void cullCityBackFaces(bool twoSided)
{
	C3D_CullFace(twoSided ? GPU_CULL_NONE : GPU_CULL_BACK_CCW);
}

void renderCityDrawSky(RenderState *rs,const C3D_Mtx *skyProjection,C3D_FVec eye,C3D_FVec at,C3D_FVec up,
    bool writeDepth)
{
	if (!skyTexOk) return;
	C3D_Mtx skyView;
	/* 0x8c0764f0 -> 0x8c093bb4(0, Sky): Sky stands in world space (1.5x dome covers all 9 cities) and
	 * writes depth (evidence: T8 TA parse of the reference frames: ISP word d8000008 = compare >= on 1/w, z-write on; the material table
	 * at 0x8c1adc5c is filled at run time, so its words are not readable from the executable) so Horizon faces beyond
	 * the 2250 m dome are occluded behind Sky while closer Horizon faces draw in front. */
	Mtx_LookAt(&skyView,eye,at,up,false);
	C3D_SetAttrInfo(&rs->attrs);
	renderSetProjection(rs->locProjection,skyProjection);
	renderSetModelView(rs->locModelView,&skyView);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,skyUvScale,skyUvScale,skyUvScale,skyUvScale);
	C3D_SetBufInfo(&skyBufs);
	setTexEnv();C3D_TexBind(0,&skyTexture);
	if (fogSky) {
		/* Sky draws in this profile clamp to the first PVR fog entry. */
		C3D_TexEnv *fogEnv=C3D_GetTexEnv(1);
		C3D_TexEnvInit(fogEnv);
		C3D_TexEnvSrc(fogEnv,C3D_RGB,GPU_CONSTANT,GPU_PREVIOUS,GPU_CONSTANT);
		C3D_TexEnvOpRgb(fogEnv,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);
		C3D_TexEnvFunc(fogEnv,C3D_RGB,GPU_INTERPOLATE);
		C3D_TexEnvColor(fogEnv,fogRgb|((u32)fogSkyAmount<<24));
	}
	const bool depth=writeDepth && skyWorldDepth;
	C3D_DepthTest(depth,depth ? GPU_GEQUAL : GPU_ALWAYS,depth ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
	C3D_DrawArrays(GPU_TRIANGLES,0,sky.vcount);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	if (fogSky) C3D_TexEnvInit(C3D_GetTexEnv(1));
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
}

/* Draws Horizon batches matching transparent==false (modes 0/1) or transparent==true (mode 2). Uses hardware
 * table fog (GPU_FOG, 0x8c093bb4 preset 0), CCW back-face culling (all 18 disc Horizons have strip high nibble 0
 * and inward-facing winding), and full 24-bit depth sorting (required by FISHERMANS Alcatraz vs Marin Headlands). */
static void drawHorizonBatches(RenderState *rs,const RenderExp *exp,bool transparent,bool testDepth)
{
	if (!horizonOk || (exp && exp->nohorizon) || (transparent && exp && exp->notransp)) return;   /* nohorizon: QA experiment */
	bool any=false;
	for (u32 i=0;i<horizonBatchCount;i++)
		if ((horizonBatches[i].mode==2)==transparent) { any=true; break; }
	if (!any) return;
	const bool nocull=exp && exp->nocull;
	const bool notex=exp && exp->notex && !transparent;
	C3D_SetAttrInfo(&rs->attrs);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	C3D_SetBufInfo(&horizonBufs);
	if (notex) setFlatEnv(); else setTexEnv();
	if (fogCity) C3D_FogGasMode((exp && exp->hznofog) ? GPU_NO_FOG : GPU_FOG,GPU_PLAIN_DENSITY,false);   /* hznofog: QA experiment */
	if (transparent) {
		C3D_AlphaTest(true,GPU_GREATER,0);
		C3D_DepthTest(testDepth,testDepth ? GPU_GEQUAL : GPU_ALWAYS,GPU_WRITE_COLOR);
		C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
	} else {
		C3D_DepthTest(testDepth,testDepth ? GPU_GEQUAL : GPU_ALWAYS,testDepth ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
	}
	cullCityBackFaces(nocull);
	bool curTwoSided=nocull;
	int alphaMode=-1;
	C3D_Tex *boundTexture=NULL;
	for (u32 i=0;i<horizonBatchCount;i++) {
		const CityBatch *batch=&horizonBatches[i];
		if ((batch->mode==2)!=transparent) continue;
		const bool wantTwoSided=nocull || batch->twoSided;
		if (wantTwoSided!=curTwoSided) {
			cullCityBackFaces(wantTwoSided);
			curTwoSided=wantTwoSided;
		}
		if (!transparent && (int)batch->mode!=alphaMode) {
			C3D_AlphaTest(batch->mode==1,GPU_GREATER,127);
			alphaMode=(int)batch->mode;
		}
		if (!notex && batch->texture!=boundTexture) {
			C3D_TexBind(0,batch->texture);
			boundTexture=batch->texture;
		}
		C3D_DrawArrays(GPU_TRIANGLES,batch->first,batch->count);
	}
	if (notex) setTexEnv();
	C3D_CullFace(GPU_CULL_NONE);
	if (fogCity) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
	if (transparent) C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
}

void renderCityDrawHorizonOpaque(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp)
{
	if (!horizonOk) return;
	renderSetProjection(rs->locProjection,&rs->projection);
	renderSetModelView(rs->locModelView,view);
	drawHorizonBatches(rs,exp,false,true);
}

void renderCityDrawHorizonTransparent(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp)
{
	if (!horizonOk) return;
	renderSetProjection(rs->locProjection,&rs->projection);
	renderSetModelView(rs->locModelView,view);
	drawHorizonBatches(rs,exp,true,true);
}

void renderCityDrawHorizonFallback(RenderState *rs,const C3D_Mtx *horizonProjection,const C3D_Mtx *view,
    const RenderExp *exp)
{
	if (!horizonOk) return;
	if (fogCity) C3D_FogLutBind(&horizonFogLut);
	renderSetProjection(rs->locProjection,horizonProjection);
	renderSetModelView(rs->locModelView,view);
	drawHorizonBatches(rs,exp,false,true);
	drawHorizonBatches(rs,exp,true,true);
	if (fogCity) C3D_FogLutBind(&cityFogLut);
}

/* Write back just the appended indices. Round the beginning down to a 128-byte boundary
 * inside the aligned linear allocation, keeping the end inside it too. */
static bool flushCityIndices(const u16 *index,MeshRange writes)
{
	if (!writes.count) return true;
	const u32 first=writes.first & ~63u;
	return R_SUCCEEDED(GSPGPU_FlushDataCache(index+first,(writes.first-first+writes.count)*sizeof *index));
}

/* On the main thread, after the frame has opened (the last one's reads are over): writes a newly planned list into the
 * index buffer. False: the cache write-back failed, and the tree is not used again this race. */
static bool copyCityView(bool flushRanges)
{
	if (!cellCopyPending) return true;
	cellCopyPending=false;
	cityCellsCopy(&cells,city.idx,cellIndex);
	stats.cellPlanned+=visibleOpaqueCorners;
	stats.cellWritten+=cellWrites.count;
	if (!flushRanges || flushCityIndices(cellIndex,cellWrites)) return true;
	diagLog("RENDER CELLS not used: index cache flush failed");
	cellCapacity=0;
	cachedCityView=false;
	return false;
}

/* Opaque and cut-out materials in file order. Expects the camera's projection and model view, and uv scale 1/64.
 * cutoutRef: the scene's punch-through reference, -1 for the default. */
void renderCityDrawOpaque(const RenderExp *exp,int cutoutRef,bool flushRanges)
{
	if (!cityOk) return;
	if (fogCity) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
	cullCityBackFaces(exp->nocull);
	if (cityBatchCount && visibleFromCells && !copyCityView(flushRanges)) {
		/* This once, every opaque material whole. */
		visibleFromCells=false;
		visibleOpaqueCount=visibleOpaqueSpans=visibleOpaqueCorners=0;
		for (u32 i=0;i<opaqueBatchCount;i++) {
			const CityBatch *batch=&cityBatches[opaqueBatchIds[i]];
			visibleOpaque[visibleOpaqueCount++]=(OpaqueDraw){batch->first,batch->count,opaqueBatchIds[i]};
			visibleOpaqueSpans++;
			visibleOpaqueCorners+=batch->count;
		}
	}
	if (cityBatchCount) {
		if (visibleOpaqueCount) {
			u32 boundPage=~0u;
			if (exp->notex) setFlatEnv(); else setTexEnv();
			int alphaMode=-1;
			unsigned alphaUpdates=0;
			C3D_Tex *boundTexture=NULL;
			bool curTwoSided=exp->nocull;
			for (u32 i=0;i<visibleOpaqueCount;i++) {
				const OpaqueDraw *draw=&visibleOpaque[i];
				const CityBatch *batch=&cityBatches[draw->batch];
				const bool wantTwoSided=exp->nocull || batch->twoSided;
				if (wantTwoSided!=curTwoSided) {
					cullCityBackFaces(wantTwoSided);
					curTwoSided=wantTwoSided;
				}
				if ((int)batch->mode!=alphaMode) {
					/* A bound scene can supply its observed PVR punch-through reference. */
					const bool boundCutout = cutoutRef >= 0;
					C3D_AlphaTest(batch->mode==1, boundCutout ? GPU_GEQUAL : GPU_GREATER,
					              boundCutout ? (unsigned)cutoutRef : 127);
					alphaMode=(int)batch->mode;
					alphaUpdates++;
				}
				if (!exp->notex && (i==0 || batch->texture!=boundTexture)) {
					C3D_TexBind(0,batch->texture);
					boundTexture=batch->texture;
					stats.opaqueTextureBinds++;
				}
				if (visibleFromCells) {
					/* first is a position in the gathered buffer; the page is the material's. */
					const u32 page=meshPageOf(&city.pages,batch->first);
					if (page!=boundPage) {
						C3D_SetBufInfo(&city.page[page]);
						boundPage=page;
					}
					C3D_DrawElements(GPU_TRIANGLES,draw->count,C3D_UNSIGNED_SHORT,cellIndex+draw->first);
				} else drawCityCorners(draw->first,draw->count,&boundPage);
			}
			if (exp->notex) setTexEnv();
			stats.opaqueAlphaUpdates+=alphaUpdates;
		}
		C3D_AlphaTest(false, GPU_ALWAYS, 0);
		stats.opaqueDraws+=visibleOpaqueSpans;
		stats.opaqueCulled+=opaqueBatchCount-visibleOpaqueSpans;
		stats.opaqueSubmissions+=visibleOpaqueCount;
		stats.opaqueCorners+=visibleOpaqueCorners;
		stats.opaqueCulledCorners+=opaqueTotalCorners-visibleOpaqueCorners;
		stats.opaqueEdgeTrimmedCorners+=visibleOpaqueTrimmed;
	} else {
		u32 boundPage=~0u;
		drawCityCorners(0,city.pages.corners,&boundPage);
	}
	C3D_CullFace(GPU_CULL_NONE);
	if (fogCity) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
}

static void sortedTransparentIndices(const BlendedTriangle *triangles, u32 count, u16 *indices)
{
	for (u32 i = 0; i < count; i++, indices += 3)
		memcpy(indices, city.idx + triangles[i].first, 3 * sizeof *indices);
}

/* Graded-alpha city surfaces follow all opaque geometry, including the car.
 * Triangles are sorted globally across materials, then batched where no overlapping pair changes order
 * (buildBlendedList); never write transparent depth. */
void renderCityDrawTransparent(RenderState *rs,const C3D_Mtx *view,const RenderExp *exp,bool flushRanges)
{
	if (transparentCityCount) stats.transparentCulled+=transparentCityCount-visibleCount;
	if (!blendedCount || exp->notransp) return;
	diagSub(DIAG_SUB_FX);
	if (transparentPlan==INDEX_PLAN_PENDING) {
		/* Blocking FrameBegin has retired the preceding frame's index reads. */
		transparentPlan=INDEX_PLAN_STATIC;
		if (transparentIndexAvailable) {
			sortedTransparentIndices(blended,blendedCount,transparentIndices);
			if (!flushRanges || R_SUCCEEDED(GSPGPU_FlushDataCache(transparentIndices,blendedCount * 3 * sizeof *transparentIndices)))
				transparentPlan=INDEX_PLAN_SORTED;
			else {
				diagLog("TRANSPARENT static index fallback: index cache flush failed");
				transparentIndexAvailable=false;
			}
		}
	} else if (transparentPlan==INDEX_PLAN_SORTED) {
		stats.transparentIndexReusedFrames++;
	}
	const bool sorted=transparentPlan==INDEX_PLAN_SORTED;
	if (sorted) stats.transparentIndexedFrames++;
	/* Car materials can leave their finer UV scale active. */
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	renderSetModelView(rs->locModelView,view);
	setTexEnv();
	if (fogCity) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
	C3D_AlphaTest(true,GPU_GREATER,0);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
	cullCityBackFaces(exp->nocull);
	bool curTwoSided=exp->nocull;
	u32 bound=~0u, boundPage=~0u;
	C3D_Tex *boundTexture=NULL;
	for (u32 i=0;i<blendedCount;) {
		const BlendedTriangle *t=&blended[i];
		u32 next=i+1;
		const u32 page=meshPageOf(&city.pages,t->first);
		/* A run stays in one texture and one vertex page. Without the sorted copy its corners must also follow each
		 * other in the city's indices. Both preserve the list's order. */
		while (next<blendedCount && blendedState[blended[next].batch]==blendedState[t->batch]) {
			u32 first=blended[next].first;
			if (meshPageOf(&city.pages,first)!=page || (!sorted && first != t->first + 3 * (next-i))) break;
			next++;
		}
		if (blendedState[t->batch]!=bound) {
			const bool wantTwoSided=exp->nocull || cityBatches[t->batch].twoSided;
			if (wantTwoSided!=curTwoSided) {
				cullCityBackFaces(wantTwoSided);
				curTwoSided=wantTwoSided;
			}
			C3D_Tex *texture=cityBatches[t->batch].texture;
			if (i==0 || texture!=boundTexture) {
				C3D_TexBind(0,texture);
				boundTexture=texture;
				stats.transparentTextureBinds++;
			}
			bound=blendedState[t->batch];
			stats.transparentMaterialRuns++;
		}
		if (page!=boundPage) {
			C3D_SetBufInfo(&city.page[page]);
			boundPage=page;
		}
		C3D_DrawElements(GPU_TRIANGLES,3 * (next-i),C3D_UNSIGNED_SHORT,
		                 sorted ? transparentIndices + 3*i : city.idx + t->first);
		stats.transparentSubmissions++;
		i=next;
	}
	stats.transparentDraws+=visibleCount;
	C3D_CullFace(GPU_CULL_NONE);
	if (fogCity) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
}

/* The rear-view job owns its own lists and PVS decode buffer. A dropped frame or a
 * failed target switch can leave a plan whose indices have never been submitted. */
void renderCityPrepareMirror(const C3D_Mtx *view,const C3D_Mtx *lens,C3D_FVec eye)
{
	if (mirrorPlan.pending) cityCellsDiscard(mirrorHistory);
	mirrorPlan.pending=false;
	C3D_Mtx clip;
	C3D_FVec *planes=mirrorPlan.planes;
	Mtx_Multiply(&clip,lens,view);
	makeDrawClipPlanes(planes,&clip);
	const float eyeScale=positionScale((fpos){eye.x,eye.y,eye.z});
	mirrorPlan.eyeScale=eyeScale;
	if (cells.nodes && mirrorCellCapacity && opaqueTrimPlanesValid(planes,eyeScale)) {
		static const float mirrorFactor[6]={0.9f,1.2f,2.6f,0.35f,10.0f,1.5f}; /* 0x8c114794 (E13 section 2, OBS) */
		float plane[CITY_CELL_PLANES][4];
		for (unsigned p=0;p<CITY_CELL_PLANES;p++) {
			plane[p][0]=planes[p].x; plane[p][1]=planes[p].y; plane[p][2]=planes[p].z; plane[p][3]=planes[p].w;
		}
		const bool useCut=mirrorPvsHidden && roads && selectFar>0.0f;
		CellCut mcut={{eye.x,eye.y,eye.z},selectFar*0.4f,NULL,mirrorFactor}; /* 0x8c109ffc = 0.4f (0x8c01d292, OBS) */
		if (useCut) {
			float mh;
			const int mid=cityVisId(roads,eye.x,eye.z,&mh);
			mcut.hidden=cityPvsDecode(&pvs,&cells,mid,&mirrorVisId,mirrorPvsHidden);
		}
		const u32 nodes=cityCellsSelectCut(&cells,plane,eyeScale,useCut ? &mcut : NULL,mirrorCellSelected);
		const CellViewer mviewer={{eye.x,eye.y,eye.z},eyeScale,mirrorFocalPixels(lens),plane,NULL};
		uint32_t mSpans=0;
		if (cityCellsPlanInto(&cells,mirrorCellSelected,nodes,cellSkip,&mviewer,mirrorCellCapacity,
		                      mirrorCellSpans,&mSpans,mirrorCellFirst,mirrorCellCount,NULL)) {
			const u32 last=cityBatchCount-1;
			const MeshRange writes=cityCellsReuse(mirrorHistory,mirrorCellSpans,&mSpans,mirrorCellFirst,mirrorCellCount,
			                                      mirrorCellFirst[last]+mirrorCellCount[last]);
			mirrorPlan.writes=writes;
			mirrorPlan.spans=mSpans;
			mirrorPlan.draws=opaqueDrawList(mirrorOpaque,mirrorCellFirst,mirrorCellCount,&mirrorPlan.corners,NULL);
			mirrorPlan.pending=true;
		}
	}
}

/* Sky and every opaque material, with scene fog (mirrorFogLut) and without the main camera's visible list. */
void renderCityDrawMirror(RenderState *rs,const C3D_Mtx *view,const C3D_Mtx *lens,const C3D_Mtx *skyLens,bool skyDepth,bool flushRanges)
{
	const bool depth=skyDepth && skyWorldDepth && skyTexOk && horizonOk;
	C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
	setTexEnv();
	if (skyTexOk) {
		/* 0x8c0764f0: Sky stands in world space in the mirror too. */
		renderSetProjection(rs->locProjection,skyLens);
		renderSetModelView(rs->locModelView,view);
		C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,skyUvScale,skyUvScale,skyUvScale,skyUvScale);
		C3D_SetBufInfo(&skyBufs);
		C3D_TexBind(0,&skyTexture);
		if (fogSky) {
			C3D_TexEnv *fogEnv=C3D_GetTexEnv(1);
			C3D_TexEnvInit(fogEnv);
			C3D_TexEnvSrc(fogEnv,C3D_RGB,GPU_CONSTANT,GPU_PREVIOUS,GPU_CONSTANT);
			C3D_TexEnvOpRgb(fogEnv,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);
			C3D_TexEnvFunc(fogEnv,C3D_RGB,GPU_INTERPOLATE);
			C3D_TexEnvColor(fogEnv,fogRgb|((u32)fogSkyAmount<<24));
		}
		if (depth) C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
		else C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
		C3D_DrawArrays(GPU_TRIANGLES,0,sky.vcount);
		C3D_FVUnifSet(GPU_VERTEX_SHADER,rs->locUvScale,1.0f/64,1.0f/64,1.0f/64,1.0f/64);
		if (fogSky) C3D_TexEnvInit(C3D_GetTexEnv(1));
		C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
	}
	if (horizonOk) {
		C3D_Mtx hLens;
		Mtx_Persp(&hLens,2.0f*atanf(CAM_MIRROR_TAN_Y),CAM_MIRROR_ASPECT,0.5f,10000.0f,false);
		renderSetProjection(rs->locProjection,&hLens);
		renderSetModelView(rs->locModelView,view);
		drawHorizonBatches(rs,NULL,false,depth);
		drawHorizonBatches(rs,NULL,true,depth);
		if (depth) camMirrorDepthClear(flushRanges);   /* the city below uses the 0.5/900 lens */
	}
	renderSetProjection(rs->locProjection,lens);
	renderSetModelView(rs->locModelView,view);
	/* The mirror's lens is not mirrored (camera_3ds shows the picture reversed), so the front side is the same. */
	if (fogCity) C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
	cullCityBackFaces(false);
	bool curTwoSided=false;
	u32 boundPage=~0u;
	bool usedCells=false;
	if (mirrorPlan.pending) {
		mirrorPlan.pending=false;
		cityCellsCopySpans(mirrorCellSpans,mirrorPlan.spans,city.idx,mirrorCellIndex);
		stats.mirrorPlanned+=mirrorPlan.corners;
		stats.mirrorWritten+=mirrorPlan.writes.count;
		if (!flushRanges || flushCityIndices(mirrorCellIndex,mirrorPlan.writes)) {
			int alphaMode=-1;
			C3D_Tex *boundTexture=NULL;
			for (u32 i=0;i<mirrorPlan.draws;i++) {
				const OpaqueDraw *draw=&mirrorOpaque[i];
				const CityBatch *batch=&cityBatches[draw->batch];
				if (batch->twoSided!=curTwoSided) {
					cullCityBackFaces(batch->twoSided);
					curTwoSided=batch->twoSided;
				}
				if ((int)batch->mode!=alphaMode) {
					C3D_AlphaTest(batch->mode==1,GPU_GREATER,127);
					alphaMode=(int)batch->mode;
				}
				if (batch->texture!=boundTexture) {
					C3D_TexBind(0,batch->texture);
					boundTexture=batch->texture;
				}
				const u32 page=meshPageOf(&city.pages,batch->first);
				if (page!=boundPage) {
					C3D_SetBufInfo(&city.page[page]);
					boundPage=page;
				}
				C3D_DrawElements(GPU_TRIANGLES,draw->count,C3D_UNSIGNED_SHORT,mirrorCellIndex+draw->first);
			}
			usedCells=true;
		} else {
			diagLog("RENDER MIRROR CELLS not used: index cache flush failed");
			mirrorCellCapacity=0;
		}
	}
	for (u32 i=0;!usedCells && i<opaqueBatchCount;i++) {
		const u16 id=opaqueBatchIds[i];
		if (drawBoundsOutside(&opaqueCityBounds[id],mirrorPlan.planes,mirrorPlan.eyeScale)) continue;
		if (cityBatches[id].twoSided!=curTwoSided) {
			cullCityBackFaces(cityBatches[id].twoSided);
			curTwoSided=cityBatches[id].twoSided;
		}
		C3D_AlphaTest(cityBatches[id].mode==1,GPU_GREATER,127);
		C3D_TexBind(0,cityBatches[id].texture);
		drawCityCorners(cityBatches[id].first,cityBatches[id].count,&boundPage);
	}
	if (fogCity) C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_AlphaTest(false,GPU_ALWAYS,0);
}

/* ------------------------------------------------------------------ session */

void renderCityReset(void)
{
	transparentCity=NULL;transparentCityCount=0;
	blended=blendedNew=NULL;blendedCount=0;
	blendedBox=NULL;blendedKey=blendedOrder=blendedNext=blendedSource=NULL;blendedRun=NULL;
	cityBatchCount=0;
	cityOk=skyTexOk=skyWorldDepth=false;
	skyUvScale=1.0f/64.0f;
	horizonOk=false;horizonBatchCount=0;
	opaqueBatchCount=opaqueTotalCorners=0;
	transparentIndices=NULL;opaqueEdgeBounds=NULL;
	transparentIndexAvailable=false;
	transparentPlan=INDEX_PLAN_PENDING;
	cachedCityView=reuseCityView=false;
	memset(cachedCityCamera,0,sizeof cachedCityCamera);
	visibleOpaqueCount=visibleOpaqueSpans=visibleOpaqueCorners=visibleOpaqueTrimmed=visibleCount=0;
	fogCity=fogSky=false;
	clearColor=0x000000ffu;
	stats=(CityStats){0};
	cells=(CityCells){0};
	pvs=(CityPvs){0};
	pvsPath[0]=0;
	roads=NULL;
	selectFar=presentFar=0.0f;
	nodeIn=NULL;
	cachedCut=viewCut=false;
	cachedVisId=-1;
	cachedFarScale=1.0f;
	pins=(CityPins){0};
	cellsPath[0]=0;
	cellIndex=NULL;
	cellSelected=NULL;cellFirst=cellCount=NULL;cellSkip=NULL;
	cellCapacity=0;
	cellHistory=mirrorHistory=NULL;
	mirrorPlan.pending=false;
	mirrorCellIndex=NULL;mirrorCellSelected=NULL;
	mirrorCellFirst=mirrorCellCount=NULL;mirrorCellCapacity=0;
	mirrorCellSpans=NULL;mirrorPvsHidden=NULL;mirrorVisId=-2;
	visibleFromCells=cellCopyPending=cachedTwoSided=cachedFrontOrder=false;
	grassCheatOn=grassCheatNight=false;
}

void renderCityInvalidate(void)
{
	cityCellsDiscard(cellHistory);
	cityCellsDiscard(mirrorHistory);
	cachedCityView=false;
	transparentPlan=INDEX_PLAN_PENDING;
}

bool renderCityReady(void)
{
	return cityOk;
}

bool renderCityFogged(void)
{
	return fogCity;
}

CityInfo renderCityInfo(void)
{
	return (CityInfo){
		.batches=cityBatchCount, .corners=city.pages.corners, .skyTriangles=sky.vcount/3,
		.transparentTriangles=transparentCityCount, .visibleOpaqueCorners=visibleOpaqueCorners,
		.visibleTransparentTriangles=visibleCount, .visibleOpaqueDraws=visibleOpaqueCount,
		.explicitModes=cityBatchCount && cityBatches[0].explicitMode, .skyReady=skyTexOk,
		.ready=cityOk, .fogged=fogCity,
	};
}

const CityStats *renderCityStats(void)
{
	return &stats;
}

void renderCityFree(void)
{
	free(cellHistory);cellHistory=NULL;
	free(mirrorHistory);mirrorHistory=NULL;
	free(opaqueEdgeBounds);opaqueEdgeBounds=NULL;
	free(transparentCity);transparentCity=NULL;
	free(blended);free(blendedNew);blended=blendedNew=NULL;
	free(blendedBox);blendedBox=NULL;
	free(blendedKey);blendedKey=blendedOrder=blendedNext=blendedSource=NULL;
	free(blendedRun);blendedRun=NULL;
	if (transparentIndices) linearFree(transparentIndices);
	transparentIndices=NULL;
	if (skyTexOk) C3D_TexDelete(&skyTexture);
	skyTexOk=false;
	cityCellsFree(&cells);
	cityPvsFree(&pvs);
	free(nodeIn);nodeIn=NULL;
	cityPinsFree(&pins);
	renderVramRelease();
	if (cellIndex) linearFree(cellIndex);
	cellIndex=NULL;
	free(cellSelected);cellSelected=NULL;
	free(cellFirst);cellFirst=NULL;
	free(cellCount);cellCount=NULL;
	free(cellSkip);cellSkip=NULL;
	if (mirrorCellIndex) linearFree(mirrorCellIndex);
	mirrorCellIndex=NULL;
	free(mirrorCellSelected);mirrorCellSelected=NULL;
	free(mirrorCellFirst);mirrorCellFirst=NULL;
	free(mirrorCellCount);mirrorCellCount=NULL;
	free(mirrorCellSpans);mirrorCellSpans=NULL;
	free(mirrorPvsHidden);mirrorPvsHidden=NULL;
	mirrorCellCapacity=0;mirrorVisId=-2;
	freeMaterials(cityBatches, &cityBatchCount);
	freeIndexedMesh(&city);
	freeMesh(&sky);
	freeMaterials(horizonBatches,&horizonBatchCount);
	freeMesh(&horizon);
	horizonOk=false;
}
#endif
