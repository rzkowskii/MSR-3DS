#include "collision_wall.h"
#include <math.h>
#include <stddef.h>
static int32_t ftrcSat(float f)
{
    if (f!=f) return INT32_MIN;
    if (f>=2147483648.0f) return INT32_MAX;
    if (f<=-2147483648.0f) return INT32_MIN;
    return (int32_t)f;
}
static const CollisionCell *findCell(const CollisionGrid *g,int32_t x,int32_t z)
{
    if (x<0 || z<0 || x>32767 || z>32767) return NULL;
    for (uint32_t i=0;i<g->cellCount;i++) if (g->cells[i].x==x && g->cells[i].z==z) return &g->cells[i];
    return NULL;
}
bool collisionWallScan(const CollisionGrid *grid,const ContactPolygon *body,ContactPoint reference,
                         float radius,bool disabled,bool build,ContactWall *out,uint32_t capacity,
                         CollisionWallScan *result)
{
    if (!grid || !body || !result || !grid->cells || !grid->vertices || (build && capacity && !out) ||
        !isfinite(body->centre.x) || !isfinite(body->centre.z) || !isfinite(radius) ||
        !isfinite(grid->originX) || !isfinite(grid->originZ) || grid->cellSize!=16 ||
        body->count<3 || body->count>8 || !body->vertices) return false;
    CollisionWallScan scan={0};
    if (!disabled) {
        const float scale=0.0625f;
        int32_t xmin=ftrcSat(((body->centre.x-radius)-grid->originX)*scale);
        int32_t zmin=ftrcSat(((body->centre.z-radius)-grid->originZ)*scale);
        int32_t xmax=ftrcSat(((body->centre.x+radius)-grid->originX)*scale);
        int32_t zmax=ftrcSat(((body->centre.z+radius)-grid->originZ)*scale);
        ContactWallBody wallBody={body->centre,reference,body->count,body->vertices};
        const bool bodyValid=contactPolygonValid(body);   /* *body is const and not written in the loops */
        for (int64_t z=zmin;!(z>zmax);z++) for (int64_t x=xmin;!(x>xmax);x++) {
            const CollisionCell *cell=findCell(grid,(int32_t)x,(int32_t)z);
            if (!cell) continue;
            scan.cells++;
            for (uint32_t i=0;i<cell->edgeCount;i++) {
                CollisionEdge e=cell->edges[i];
                if (e.unknownA&1u) continue;
                if (e.a>=grid->vertexCount || e.b>=grid->vertexCount) return false;
                scan.edges++;
                ContactPoint a={grid->vertices[e.a].x+grid->originX,grid->vertices[e.a].z+grid->originZ};
                ContactPoint b={grid->vertices[e.b].x+grid->originX,grid->vertices[e.b].z+grid->originZ};
                ContactOverlap o=contactEdgeOverlapPrepared(body,bodyValid,a,b);
                if (o==CONTACT_OVERLAP_INVALID){scan.rejected++;continue;}
                if (o!=CONTACT_OVERLAP_HIT) continue;
                scan.overlaps++;scan.hit=true;
                if (!build) continue;
                if (scan.built>=capacity){scan.rejected++;continue;}
                ContactWall w={0};
                if (contactWallBuild(&w,&wallBody,a,b)){out[scan.built++]=w;} else scan.rejected++;
            }
        }
    }
    *result=scan;return true;
}
