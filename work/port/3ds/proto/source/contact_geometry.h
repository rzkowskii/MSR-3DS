#ifndef MSR_CONTACT_GEOMETRY_H
#define MSR_CONTACT_GEOMETRY_H
#include <stdbool.h>
#include <stdint.h>
typedef struct { float x,z; } ContactPoint;
typedef struct {
    float distanceSquared;
    ContactPoint bodyOffset,worldOffset,normal;
} ContactManifold;
typedef enum { CONTACT_INVALID=-1,CONTACT_UNCHANGED,CONTACT_UPDATED } ContactUpdate;

/* Reviewed point-pair candidate helper 0x8c0dfcb0. The native manifold keeps
 * offsets relative to the body centre and a direction from body to world.
 * Coincident candidates that would produce a nonfinite native normal reject
 * transactionally; other manifold-building branches must handle that case. */
ContactUpdate contactNearest(ContactManifold *manifold,ContactPoint centre,
                              ContactPoint bodyPoint,ContactPoint worldPoint);
typedef struct {
    ContactPoint centre;
    float orientationCos,orientationSin,extentX,extentZ;
    uint32_t count;
    const ContactPoint *vertices; /* Convex, counterclockwise world-space polygon. */
} ContactPolygon;
typedef enum { CONTACT_OVERLAP_INVALID=-1,CONTACT_OVERLAP_MISS,CONTACT_OVERLAP_HIT } ContactOverlap;
/* Original 0x8c0df8d0: local bounds plus polygon/segment separating axes,
 * including the executable's 0.5-unit margin and strict final-axis tests. */
ContactOverlap contactEdgeOverlap(const ContactPolygon *body,ContactPoint a,ContactPoint b);
/* The body-only checks of contactEdgeOverlap (finite fields, 3..8 vertices, positive extents, convex non-reversed polygon). */
bool contactPolygonValid(const ContactPolygon *body);
/* contactEdgeOverlap with the body checks done once by the caller (bodyValid = contactPolygonValid(body), body unchanged since). */
ContactOverlap contactEdgeOverlapPrepared(const ContactPolygon *body,bool bodyValid,ContactPoint a,ContactPoint b);
/* Original 0x8c09cac0; source polygon order is retained. Transactional, and
 * permits local/world aliasing. Body definition and orientation remain inputs. */
bool contactWorldVertices(ContactPoint *world,const ContactPoint *local,uint32_t count,
                            ContactPoint centre,float orientationCos,float orientationSin);
/* Original 0x8c032828 reads extents at car record +0x288/+0x290. Their loader
 * and units are separate from this construction. Requires a nonempty body. */
bool contactLocalRectangle(ContactPoint vertices[4],float extentX,float extentZ);
/* Original 0x8c0dfd0e. Supplied segment normal/centre, inclusive projection
 * endpoints, and equal-distance replacement (unlike contactNearest). Stores
 * projected offset in bodyOffset and point offset in worldOffset; callers
 * can swap those native output pointers for the reciprocal manifold branch. */
ContactUpdate contactSegment(ContactManifold *manifold,ContactPoint centre,
                              ContactPoint normal,ContactPoint a,ContactPoint b,ContactPoint point);
#endif
