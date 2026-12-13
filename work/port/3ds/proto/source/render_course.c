/* render_course.c: see render_course.h. */
#ifdef __3DS__
#include "render_course.h"
#include "portmath.h"
#include "race.h"
#include "render_state.h"
#include <math.h>

/* ------------------------------------------------------------------ course geometry */

#define MAXQ 400
static fpos *g_spos;
static fuv  *g_suv;
static fcol *g_scol;
static u32  g_nquad = 0;       /* quads written so far               */
static u32  g_signFirst = 0;   /* first quad of the textured sign    */
static const float quadUv[4][2] = {{0,1},{1,1},{1,0},{0,0}};
static C3D_BufInfo sceneBufs;
static C3D_Tex g_tex;
static bool texOk;

static void pushQuad(const fpos p[4], const float uv[4][2], float r, float g, float b)
{
	static const int o[6] = {0, 1, 2, 0, 2, 3};
	u32 base = g_nquad * 6;
	for (int k = 0; k < 6; k++) {
		int j = o[k];
		g_spos[base + k] = p[j];
		g_suv[base + k].u = lroundf(uv[j][0] * 64.0f);
		g_suv[base + k].v = lroundf(uv[j][1] * 64.0f);
		g_scol[base + k].r = lroundf(r * 255.0f); g_scol[base + k].g = lroundf(g * 255.0f);
		g_scol[base + k].b = lroundf(b * 255.0f); g_scol[base + k].a = 255;
	}
	g_nquad++;
}

static fpos courseVertex(CoursePoint p, float across, float height)
{
	return (fpos){p.x + across * p.rightX, height, p.z + across * p.rightZ};
}

static void pushStrip(CoursePoint a, CoursePoint b, float left, float right,
                      float height, float r, float g, float blue)
{
	fpos corners[4] = {
		courseVertex(a, left, height), courseVertex(a, right, height),
		courseVertex(b, right, height), courseVertex(b, left, height),
	};
	pushQuad(corners, quadUv, r, g, blue);
}

static bool buildScene(void)
{
	/* PICA cannot fetch vertices from the executable's data segment. */
	g_spos = linearAlloc(MAXQ * 6 * sizeof *g_spos);
	g_suv  = linearAlloc(MAXQ * 6 * sizeof *g_suv);
	g_scol = linearAlloc(MAXQ * 6 * sizeof *g_scol);
	if (!g_spos || !g_suv || !g_scol) return false;

	enum { segments = 64, checks = 12, hills = 13 };
	_Static_assert(1 + 4 * segments + 2 * checks + hills + 2 <= MAXQ, "course fits vertex buffers");
	const float half = COURSE_ROAD_HALF;
	fpos ground[4] = {{-180,-0.12f,-180},{180,-0.12f,-180},{180,-0.12f,180},{-180,-0.12f,180}};
	pushQuad(ground, quadUv, 0.29f, 0.55f, 0.41f);

	for (int i = 0; i < segments; i++) {
		CoursePoint a = raceCoursePoint(COURSE_LENGTH * i / segments);
		CoursePoint b = raceCoursePoint(COURSE_LENGTH * (i + 1) / segments);
		pushStrip(a, b, -half, half, 0.0f, 0.21f, 0.26f, 0.29f);
		float edgeR = i % 2 ? 0.92f : 0.86f;
		float edgeG = i % 2 ? 0.91f : 0.38f;
		float edgeB = i % 2 ? 0.75f : 0.25f;
		pushStrip(a, b, -half - 0.32f, -half + 0.08f, 0.025f, edgeR, edgeG, edgeB);
		pushStrip(a, b, half - 0.08f, half + 0.32f, 0.025f, edgeR, edgeG, edgeB);
		if (i % 2 == 0)
			pushStrip(a, b, -0.065f, 0.065f, 0.022f, 0.82f, 0.74f, 0.47f);
	}

	for (int row = 0; row < 2; row++) {
		CoursePoint a = raceCoursePoint(0.55f * (row - 1));
		CoursePoint b = raceCoursePoint(0.55f * row);
		for (int tile = 0; tile < checks; tile++) {
			float left = -half + 2.0f * half * tile / checks;
			float right = -half + 2.0f * half * (tile + 1) / checks;
			float light = (tile + row) % 2 ? 0.90f : 0.12f;
			pushStrip(a, b, left, right, 0.04f, light, light, light);
		}
	}

	/* Low-poly ridges around the field frame the course from any heading. */
	for (int i = 0; i < hills; i++) {
		float angle = 2.0f * COURSE_PI * i / hills;
		float x = pmSinf(angle) * 106.0f, z = pmCosf(angle) * 106.0f;
		float dx = pmCosf(angle) * 26.0f, dz = -pmSinf(angle) * 26.0f;
		float height = 13.0f + 5.0f * ((i * 3) % 4);
		fpos ridge[4] = {{x-dx,-0.1f,z-dz},{x+dx,-0.1f,z+dz},
		                  {x+dx*0.2f,height,z+dz*0.2f},{x-dx*0.48f,height*0.65f,z-dz*0.48f}};
		pushQuad(ridge, quadUv, 0.29f, 0.45f + 0.05f * (i % 3), 0.45f);
	}

	const float signX = -COURSE_RADIUS + half + 0.85f;
	fpos post[4] = {{signX+2.2f,0,11},{signX+2.45f,0,11},
	                {signX+2.45f,1.5f,11},{signX+2.2f,1.5f,11}};
	pushQuad(post, quadUv, 0.25f, 0.31f, 0.32f);
	g_signFirst = g_nquad;
	/* Read from the start looking +z, where screen right is -x: the first (left-hand) corner is at the larger x. */
	fpos sign[4] = {{signX+4.6f,1.35f,10.98f},{signX,1.35f,10.98f},
	                {signX,3.65f,10.98f},{signX+4.6f,3.65f,10.98f}};
	pushQuad(sign, quadUv, 1.0f, 1.0f, 1.0f);
	return true;
}

void renderCourseReset(void)
{
	g_spos=NULL;g_suv=NULL;g_scol=NULL;g_nquad=0;g_signFirst=0;
	texOk=false;
}

bool renderCourseBuild(void)
{
	return buildScene() && setupBufInfo(&sceneBufs, g_spos, g_suv, g_scol, g_nquad * 6);
}

void renderCourseLoadSign(const char *path,bool *cacheRangesReady,RaceLoadControl *load)
{
	texOk = loadTexf(path, &g_tex, cacheRangesReady, load);
}

bool renderCourseSignReady(void)
{
	return texOk;
}

u32 renderCourseQuads(void)
{
	return g_nquad;
}

u32 renderCourseSignFirst(void)
{
	return g_signFirst;
}

void renderCourseDrawGround(void)
{
	C3D_SetBufInfo(&sceneBufs);
	C3D_DrawArrays(GPU_TRIANGLES, 0, g_signFirst * 6);
}

void renderCourseDrawSign(void)
{
	if (!texOk || g_nquad <= g_signFirst) return;
	C3D_SetBufInfo(&sceneBufs);
	setTexEnv();
	C3D_TexBind(0, &g_tex);
	C3D_DrawArrays(GPU_TRIANGLES, (s32)(g_signFirst * 6), (s32)((g_nquad - g_signFirst) * 6));
}

void renderCourseFree(void)
{
	if (texOk) C3D_TexDelete(&g_tex);
	texOk=false;
	if (g_spos) linearFree(g_spos);
	if (g_suv) linearFree(g_suv);
	if (g_scol) linearFree(g_scol);
	g_spos=NULL;g_suv=NULL;g_scol=NULL;g_nquad=0;
}
#endif
