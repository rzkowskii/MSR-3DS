#ifndef MSR_COLLISION_BODY_H
#define MSR_COLLISION_BODY_H
#include "collision.h"
#include "contact_asset.h"
typedef struct {
    unsigned edgeReferences,overlapReferences;
} CollisionBodyQuery;
/* Selected-grid polygon candidates only. Uses the existing bring-up vertical
 * band; not native manifold generation or response. Counts references, since
 * area cells can repeat an edge. Output is unchanged on invalid input. */
bool collisionBodyQuery(const CollisionGrid *grid,const ContactBody *body,
                          ContactPoint centre,float y,float orientationCos,
                          float orientationSin,CollisionBodyQuery *query);
#endif
