#ifndef MSR_RENDER_STATE_H
#define MSR_RENDER_STATE_H
/* What every draw pass needs: the counted draw calls, the shader state and the two texture environments.
 * Include this after any other header that includes citro3d in a file that draws. */
#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include "diag.h"

/* Phase 0 perf telemetry: count every GPU submission and texture bind per frame (see diag.c PERF line). */
#define C3D_DrawArrays(prim,first,cnt) (diagCountDraw((unsigned)(cnt)/3u),C3D_DrawArrays(prim,first,cnt))
#define C3D_DrawElements(prim,cnt,type,idx) (diagCountDraw((unsigned)(cnt)/3u),C3D_DrawElements(prim,cnt,type,idx))
#define C3D_TexBind(unit,tex) (diagCountBind(),C3D_TexBind(unit,tex))

/* The game's one vertex shader as the passes see it. render_frame owns the instance. */
typedef struct {
	int locProjection, locModelView, locUvScale;
	C3D_Mtx projection;      /* the race camera's projection (right-handed, tilted) */
	C3D_AttrInfo attrs;      /* position float3, uv short2, colour ubyte4 */
} RenderState;

/* GPU-time experiments, off unless sdmc:/3ds/msr3ds/render_exp.txt names them or the perf lab sets them. nocull: the
 * city drawn two-sided (the default culls its back faces, as the original does; visibly wrong, QA only: it measures
 * what culling saves). notex: opaque city drawn flat-coloured (texture-fetch cost; visibly wrong, QA only). notransp: no city
 * transparent pass. opaqueonly: city and sky only (no car, glass, highlights, opponents). scissor2: the 3D scene limited
 * to the centre half in each axis. far: projection far plane (far300/far450/far600), 0 = the default 900. frontorder:
 * the opaque city's draws near first instead of in mesh order (city_order.h; off by default, queue P5). hznofog: the Horizon drawn
 * without table fog (QA only: tests whether the original fogs it; off by default). nohorizon: the Horizon not drawn at all
 * (QA only: tests whether the original hides it behind the sky and city; off by default). skynodepth: the Sky writes no
 * depth, the behaviour before the depth rule (QA A/B only: the original's Sky is opaque, z-written geometry that hides the
 * Horizon behind it; the default is depth written). */
typedef struct {
	bool nocull, notex, notransp, opaqueonly, scissor2, frontorder, hznofog, nohorizon, skynodepth;
	float far;
} RenderExp;

static inline C3D_FVec fv(float x, float y, float z)
{
	C3D_FVec v;
	v.x = x; v.y = y; v.z = z; v.w = 1.0f;
	return v;
}

static inline void setFlatEnv(void)
{
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
}

static inline void setTexEnv(void)
{
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_TEXTURE0, 0);
	C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
}

static inline void flushRenderRange(bool *commandListOnly, const void *data, u32 bytes)
{
	if (*commandListOnly && R_FAILED(GSPGPU_FlushDataCache(data, bytes))) *commandListOnly = false;
}

#endif
