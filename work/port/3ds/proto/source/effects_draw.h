/* The one place T5's world effects (shadows, skid marks, particles, scenery) touch citro3d.
 * A feature module builds plain triangle lists in world space (host testable) and hands them here.
 *
 * Draw state: effectsDrawBegin sets the view; effectsDrawTriangles sets blend, depth write and fog per
 * list and batches adjacent matches. Only these helpers may change draw state inside a block.
 * effectsDrawEnd restores what the race passes expect (opaque blend, depth write, UV scale 1/64). */
#ifndef MSR_EFFECTS_DRAW_H
#define MSR_EFFECTS_DRAW_H

#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include <stdint.h>
#include "effects_vertex.h"

/* Main-view triangle counters for the road effects report. */
enum { FX_OTHER, FX_SHADOW, FX_TREAD, FX_BEAM, FX_SMOKE, FX_ROAD_COUNT };
const unsigned *effectsRoadTriangles(void);

typedef struct {
    C3D_Tex tex;
    bool ready;
    u8 trace;
} EffectTexture;

/* A TEXF v1 or square mipmapped v2 file (the pack's two-byte texture format), clamped or repeating,
 * bilinear (with nearest mip level when mipmapped, matching PowerVR2 KM_FILTER_BILINEAR). */
bool effectsTextureLoad(EffectTexture *out, const char *path, bool repeat);
void effectsTextureFree(EffectTexture *texture);

/* One linear buffer for all effect geometry of a frame, with room for `views` views (2 with the rear mirror).
 * Falls back to one view; false if even that cannot be allocated. */
bool effectsDrawInit(unsigned views);
unsigned effectsDrawViews(void); /* what it got: 0, 1 or 2 */
void effectsDrawExit(void);

/* Start only inside a successful C3D_FrameBegin. Both views and every
 * Begin/End block in this frame append to the same range. */
void effectsDrawFrame(void);
/* One write-back after both views for a command-list-only frame. */
const EffectVertex *effectsDrawRange(u32 *bytes);
/* Before the main view, after the mirror if one was drawn: the main view gets its own full share, whatever the
 * mirror used. */
void effectsDrawNextView(void);
/* Since effectsDrawInit: the most vertex slots the mirror and main views used in one frame, and the lists
 * refused for lack of room. */
void effectsDrawPeaks(unsigned *mirror, unsigned *main, unsigned *refused);
/* modelViewLoc and uvScaleLoc are the shader's uniform locations; view is the world-to-eye matrix. */
void effectsDrawBegin(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc);
/* Override the vertex shader UV scale inside an open Begin/End block (default 1 / EFFECT_UV_ONE). */
void effectsDrawSetUvScale(float scale);
/* count is a multiple of 3. texture may be NULL (vertex colour only). fog applies the scene's fog table
 * when the scene has one. Returns false (draws nothing) when the frame's buffer is full. */
bool effectsDrawTriangles(const EffectVertex *vertices, unsigned count, const EffectTexture *texture,
                          EffectBlend blend, bool depthWrite, bool fog);
/* Indexed dark road mask. Copies vertices and indices into this view's
 * frame range, expanding sparse mirror selections when that takes less space. */
bool effectsDrawIndexedMask(const EffectVertex *vertices, unsigned count, const uint16_t *indices,
                            unsigned corners, const EffectTexture *texture);
void effectsDrawEnd(void);

#endif
