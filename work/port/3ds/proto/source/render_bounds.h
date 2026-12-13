#ifndef MSR_RENDER_BOUNDS_H
#define MSR_RENDER_BOUNDS_H
/* Boxes and view clip planes, shared by the city and car culling. */
#include "render_assets.h"

typedef struct { fpos minimum, maximum; float scale; } DrawBounds;
enum { DRAW_CLIP_PLANES = 5 };

/* Largest absolute coordinate: the size that sets the precision margin of drawBoundsOutside. */
float positionScale(fpos position);
DrawBounds boundDrawCorners(const fpos *corners, u32 count);
/* The same over an indexed range. vertices: the page's vertex array, stride bytes apart, position first. */
DrawBounds boundDrawIndexed(const void *vertices, size_t stride, const u16 *indices, u32 count);
/* Grows *total to hold *part. */
void includeDrawBounds(DrawBounds *total, const DrawBounds *part);
void makeDrawClipPlanes(C3D_FVec planes[DRAW_CLIP_PLANES], const C3D_Mtx *clip);
bool drawBoundsOutside(const DrawBounds *bounds, const C3D_FVec planes[DRAW_CLIP_PLANES], float eyeScale);

#endif
