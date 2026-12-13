#if !defined(__3DS__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "collision.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include <math.h>
#include "portmath.h"
#include <stdlib.h>
#include <string.h>

void collisionFree(CollisionGrid *g) {
    if (g->cells) for (uint32_t i=0;i<g->cellCount;i++) {
        free(g->cells[i].triangles);free(g->cells[i].edges);
    }
    free(g->cells); free(g->vertices); memset(g,0,sizeof *g);
}

/* Grid packets normally group cells by the low four bits of each coordinate. */
static unsigned cellBucket(int x, int z) {
    return (((unsigned)z & 15u) << 4) | ((unsigned)x & 15u);
}

CollisionLoadResult collisionLoadGrid(CollisionGrid *out, const char *path) {
    return collisionLoadGridWithProgress(out,path,NULL,NULL);
}

CollisionLoadResult collisionLoadGridWithProgress(CollisionGrid *out, const char *path,
                                                  LoadContinue keepGoing, void *context) {
    return collisionLoadGridMatchingWithProgress(out,path,NULL,keepGoing,context);
}

static bool readCollisionBytes(FILE *file, void *data, size_t size, uint32_t *hash) {
    if (fread(data,1,size,file)!=size) return false;
    if (hash) *hash=assetFnv32(*hash,data,size);
    return true;
}

CollisionLoadResult collisionLoadGridMatchingWithProgress(CollisionGrid *out, const char *path,
                                                          const uint32_t *expectedHash,
                                                          LoadContinue keepGoing, void *context) {
    if (!loadContinue(keepGoing,context)) return COLLISION_LOAD_CANCELLED;
    FILE *f;
    AssetPacketStatus openStatus=assetPacketOpen(path,&f);
    if (openStatus!=ASSET_PACKET_READY)
        return openStatus==ASSET_PACKET_MISSING ? COLLISION_LOAD_MISSING : COLLISION_LOAD_IO;
#ifdef __3DS__
    /* Batch the small cell, triangle and edge reads while loading from SD. */
    const size_t bufferSize=16*1024;
    char *buffer=malloc(bufferSize);
    if (buffer) setvbuf(f,buffer,_IOFBF,bufferSize);
#endif
    struct { char magic[4]; uint32_t version,nv,nc; float originX,originZ,size,inverse; } h;
    CollisionGrid g={0};
    CollisionLoadResult result=COLLISION_LOAD_INVALID;
    uint32_t hash=ASSET_FNV32_INIT;
    uint32_t *fingerprint=expectedHash ? &hash : NULL;
    if (!readCollisionBytes(f,&h,sizeof h,fingerprint) || memcmp(h.magic,"MSCG",4) || h.version!=1 ||
        !h.nv || h.nv>32768 || !h.nc || h.nc>65536 ||
        !isfinite(h.originX) || !isfinite(h.originZ) || h.size!=16 || h.inverse!=1.0f/16) goto done;
    if (!loadContinue(keepGoing,context)) goto cancelled;
    g.vertexCount=h.nv; g.cellCount=h.nc; g.originX=h.originX;g.originZ=h.originZ;g.cellSize=h.size;
    g.vertices=calloc(h.nv,sizeof *g.vertices);g.cells=calloc(h.nc,sizeof *g.cells);
    if (!g.vertices || !g.cells) goto noMemory;
    if (!readCollisionBytes(f,g.vertices,h.nv*sizeof *g.vertices,fingerprint)) goto done;
    for (uint32_t i=0;i<h.nv;i++) if (!isfinite(g.vertices[i].x)||!isfinite(g.vertices[i].y)||!isfinite(g.vertices[i].z)) goto done;
    uint32_t budget=0;
    unsigned previousBucket=0;
    g.cellsInBucketOrder=true;
    for (uint32_t i=0;i<h.nc;i++) {
        if (!loadContinue(keepGoing,context)) goto cancelled;
        struct { int16_t x,z; uint32_t nt,ne; } cell;
        if (!readCollisionBytes(f,&cell,sizeof cell,fingerprint) || cell.nt>65536 || cell.ne>65536 ||
            budget+cell.nt+cell.ne>1000000) goto done;
        budget+=cell.nt+cell.ne;
        CollisionCell *c=&g.cells[i]; c->x=cell.x;c->z=cell.z;c->count=cell.nt;
        unsigned bucket=cellBucket(c->x,c->z);
        if (bucket<previousBucket) g.cellsInBucketOrder=false;
        previousBucket=bucket;
        if (cell.nt) {
            c->triangles=calloc(cell.nt,sizeof *c->triangles);
            if (!c->triangles) goto noMemory;
            if (!readCollisionBytes(f,c->triangles,cell.nt*sizeof *c->triangles,fingerprint)) goto done;
            for (uint32_t j=0;j<cell.nt;j++) for (int k=0;k<3;k++)
                if ((c->triangles[j].index[k]&32767)>=h.nv) goto done;
        }
        c->edgeCount=cell.ne;
        if (cell.ne) {
            if (!loadContinue(keepGoing,context)) goto cancelled;
            c->edges=calloc(cell.ne,sizeof *c->edges);
            if (!c->edges) goto noMemory;
            if (!readCollisionBytes(f,c->edges,cell.ne*sizeof *c->edges,fingerprint)) goto done;
            for (uint32_t j=0;j<cell.ne;j++)
                if (c->edges[j].a>=h.nv || c->edges[j].b>=h.nv) goto done;
        }
    }
    if (!loadContinue(keepGoing,context)) goto cancelled;
    if (fgetc(f)==EOF) result=COLLISION_LOAD_OK;
    goto done;
noMemory:
    result=COLLISION_LOAD_MEMORY;
    goto done;
cancelled:
    result=COLLISION_LOAD_CANCELLED;
done:
    if (ferror(f)) result=COLLISION_LOAD_IO;
    if (fclose(f)!=0) result=COLLISION_LOAD_IO;
#ifdef __3DS__
    free(buffer);
#endif
    if (result==COLLISION_LOAD_OK && !loadContinue(keepGoing,context)) result=COLLISION_LOAD_CANCELLED;
    if (result==COLLISION_LOAD_OK && expectedHash && hash!=*expectedHash) result=COLLISION_LOAD_MISMATCH;
    if (result!=COLLISION_LOAD_OK) { collisionFree(&g);return result; }
    collisionFree(out);*out=g;return COLLISION_LOAD_OK;
}

bool collisionLoad(CollisionGrid *out, const char *path) {
    return collisionLoadGrid(out,path)==COLLISION_LOAD_OK;
}

/* HEIGHT_GAME is the original's rule (qa/evidence/E9-stacked-roads.md): walk the cell's list and keep the
 * last triangle that covers x/z, never looking at any height (probes 0x8c09a2c4 and 0x8c099c2c).
 * HEIGHT_BELOW is for the offline tools only. */
typedef enum { HEIGHT_BELOW, HEIGHT_GAME } HeightSearch;

static uint32_t firstBucketCell(const CollisionGrid *g, unsigned bucket) {
    uint32_t lo=0, hi=g->cellCount;
    while (lo<hi) {
        uint32_t mid=lo+(hi-lo)/2;
        const CollisionCell *cell=&g->cells[mid];
        if (cellBucket(cell->x,cell->z)<bucket) lo=mid+1;
        else hi=mid;
    }
    return lo;
}

static bool findHeight(const CollisionGrid *g,float x,float z,float ceiling,HeightSearch search,float *height) {
    if (!g->cells || !isfinite(x)||!isfinite(z)||!isfinite(ceiling)) return false;
    x-=g->originX;z-=g->originZ;
    float cx=floorf(x/g->cellSize),cz=floorf(z/g->cellSize);
    if (!(cx>=-32768 && cx<=32767 && cz>=-32768 && cz<=32767)) return false;
    unsigned bucket=cellBucket((int)cx,(int)cz);
    uint32_t first=g->cellsInBucketOrder ? firstBucketCell(g,bucket) : 0;
    float below=-INFINITY,last=0;
    bool covered=false;
    for (uint32_t i=first;i<g->cellCount;i++) {
        const CollisionCell *cell=&g->cells[i];
        if (g->cellsInBucketOrder && cellBucket(cell->x,cell->z)!=bucket) break;
        if (cell->x!=(int)cx || cell->z!=(int)cz) continue;
        for (uint32_t j=0;j<cell->count;j++) {
            const CollisionTriangle *t=&cell->triangles[j];
            CollisionVertex a=g->vertices[t->index[0]&32767],b=g->vertices[t->index[1]&32767],c=g->vertices[t->index[2]&32767];
            float den=(b.z-c.z)*(a.x-c.x)+(c.x-b.x)*(a.z-c.z);
            if (fabsf(den)<1e-8f) continue;
            float u=((b.z-c.z)*(x-c.x)+(c.x-b.x)*(z-c.z))/den;
            float v=((c.z-a.z)*(x-c.x)+(a.x-c.x)*(z-c.z))/den;
            if (u < -1e-5f || v < -1e-5f || 1-u-v < -1e-5f) continue;
            float y=u*a.y+v*b.y+(1-u-v)*c.y;
            if (y<=ceiling && y>below) below=y;
            last=y;covered=true;
        }
    }
    if (search==HEIGHT_GAME) {
        if (covered) *height=last;
        return covered;
    }
    if (below>-INFINITY) {*height=below;return true;}
    return false;
}

bool collisionHeight(const CollisionGrid *g,float x,float z,float ceiling,float *height) {
    return findHeight(g,x,z,ceiling,HEIGHT_BELOW,height);
}

bool collisionProbeHeight(const CollisionGrid *g,float x,float z,float *height) {
    return findHeight(g,x,z,0,HEIGHT_GAME,height);
}
