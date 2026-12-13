/* render_bounds.c: see render_bounds.h. */
#ifdef __3DS__
#include "render_bounds.h"
#include <math.h>
#include <string.h>

float positionScale(fpos position)
{
	return fmaxf(fabsf(position.x), fmaxf(fabsf(position.y), fabsf(position.z)));
}

DrawBounds boundDrawCorners(const fpos *corners, u32 count)
{
	DrawBounds bounds = { .minimum = corners[0], .maximum = corners[0] };
	for (u32 i = 1; i < count; i++) {
		fpos p = corners[i];
		if (p.x < bounds.minimum.x) bounds.minimum.x = p.x;
		if (p.y < bounds.minimum.y) bounds.minimum.y = p.y;
		if (p.z < bounds.minimum.z) bounds.minimum.z = p.z;
		if (p.x > bounds.maximum.x) bounds.maximum.x = p.x;
		if (p.y > bounds.maximum.y) bounds.maximum.y = p.y;
		if (p.z > bounds.maximum.z) bounds.maximum.z = p.z;
	}
	bounds.scale = fmaxf(positionScale(bounds.minimum), positionScale(bounds.maximum));
	return bounds;
}

DrawBounds boundDrawIndexed(const void *vertices, size_t stride, const u16 *indices, u32 count)
{
	fpos first;
	memcpy(&first, (const u8 *)vertices + stride * indices[0], sizeof first);
	DrawBounds bounds = { .minimum = first, .maximum = first };
	for (u32 i = 1; i < count; i++) {
		fpos p;
		memcpy(&p, (const u8 *)vertices + stride * indices[i], sizeof p);
		if (p.x < bounds.minimum.x) bounds.minimum.x = p.x;
		if (p.y < bounds.minimum.y) bounds.minimum.y = p.y;
		if (p.z < bounds.minimum.z) bounds.minimum.z = p.z;
		if (p.x > bounds.maximum.x) bounds.maximum.x = p.x;
		if (p.y > bounds.maximum.y) bounds.maximum.y = p.y;
		if (p.z > bounds.maximum.z) bounds.maximum.z = p.z;
	}
	bounds.scale = fmaxf(positionScale(bounds.minimum), positionScale(bounds.maximum));
	return bounds;
}

void includeDrawBounds(DrawBounds *total, const DrawBounds *part)
{
	total->minimum = (fpos){fminf(total->minimum.x, part->minimum.x), fminf(total->minimum.y, part->minimum.y),
	                        fminf(total->minimum.z, part->minimum.z)};
	total->maximum = (fpos){fmaxf(total->maximum.x, part->maximum.x), fmaxf(total->maximum.y, part->maximum.y),
	                        fmaxf(total->maximum.z, part->maximum.z)};
	total->scale = fmaxf(total->scale, part->scale);
}

void makeDrawClipPlanes(C3D_FVec planes[DRAW_CLIP_PLANES], const C3D_Mtx *clip)
{
	/* Use the shader's tilted clip space: four side planes and positive W. */
	planes[0] = FVec4_Add(clip->r[3], clip->r[0]);
	planes[1] = FVec4_Subtract(clip->r[3], clip->r[0]);
	planes[2] = FVec4_Add(clip->r[3], clip->r[1]);
	planes[3] = FVec4_Subtract(clip->r[3], clip->r[1]);
	planes[4] = clip->r[3];
	for (unsigned p = 0; p < DRAW_CLIP_PLANES; p++) {
		C3D_FVec v = planes[p];
		float length = sqrtf(v.x*v.x + v.y*v.y + v.z*v.z);
		planes[p] = length > 0.0f ? FVec4_Scale(v, 1.0f/length) : FVec4_New(0,0,0,0);
	}
}

bool drawBoundsOutside(const DrawBounds *bounds, const C3D_FVec planes[DRAW_CLIP_PLANES], float eyeScale)
{
	/* Leave slack for PICA's two lower-precision vertex transforms and plane boundaries. */
	float margin = 0.05f + (bounds->scale + eyeScale) * (1.0f / 1024.0f);
	for (unsigned p = 0; p < DRAW_CLIP_PLANES; p++) {
		C3D_FVec v = planes[p];
		float x = v.x >= 0 ? bounds->maximum.x : bounds->minimum.x;
		float y = v.y >= 0 ? bounds->maximum.y : bounds->minimum.y;
		float z = v.z >= 0 ? bounds->maximum.z : bounds->minimum.z;
		float furthest = v.x*x + v.y*y + v.z*z + v.w;
		if (furthest < -margin && isfinite(furthest)) return true;
	}
	return false;
}
#endif
