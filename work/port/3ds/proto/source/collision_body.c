#include "collision_body.h"
#include <math.h>
#include "portmath.h"
bool collisionBodyQuery(const CollisionGrid *grid,const ContactBody *body,
                          ContactPoint centre,float y,float orientationCos,
                          float orientationSin,CollisionBodyQuery *out)
{
    if (!grid || !body || !out || !grid->cells || !grid->vertices ||
        !isfinite(y) || !isfinite(grid->cellSize) || grid->cellSize<=0) return false;
    ContactPoint vertices[4];
    if (!contactWorldVertices(vertices,body->local,4,centre,orientationCos,orientationSin)) return false;
    ContactPolygon polygon={centre,orientationCos,orientationSin,body->extent[0],body->extent[2],4,vertices};
    /* Include the native half-unit query margin in the broad-phase bound. */
    float radius=pmHypotf(body->extent[0]+0.5f,body->extent[2]+0.5f);
    if (!isfinite(radius)) return false;
    CollisionBodyQuery query={0};
    const bool polygonValid=contactPolygonValid(&polygon);   /* polygon and vertices are not written in the loops */
    for (uint32_t ci=0;ci<grid->cellCount;ci++) {
        const CollisionCell *cell=&grid->cells[ci];
        float x=cell->x*grid->cellSize+grid->originX,z=cell->z*grid->cellSize+grid->originZ;
        if (centre.x+radius<x || centre.x-radius>x+grid->cellSize ||
            centre.z+radius<z || centre.z-radius>z+grid->cellSize) continue;
        for (uint32_t ei=0;ei<cell->edgeCount;ei++) {
            CollisionEdge edge=cell->edges[ei];
            if (edge.a>=grid->vertexCount || edge.b>=grid->vertexCount) return false;
            if (edge.a==edge.b) continue;
            CollisionVertex a=grid->vertices[edge.a],b=grid->vertices[edge.b];
            if (fmaxf(a.y,b.y)<y-0.4f || fminf(a.y,b.y)>y+1.8f) continue;
            ContactPoint pa={a.x+grid->originX,a.z+grid->originZ},pb={b.x+grid->originX,b.z+grid->originZ};
            if (pa.x==pb.x && pa.z==pb.z) continue;
            ContactOverlap overlap=contactEdgeOverlapPrepared(&polygon,polygonValid,pa,pb);
            if (overlap==CONTACT_OVERLAP_INVALID) return false;
            query.edgeReferences++;
            query.overlapReferences+=overlap==CONTACT_OVERLAP_HIT;
        }
    }
    *out=query;
    return true;
}
