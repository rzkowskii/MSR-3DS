#ifdef __3DS__
#include "render_lens.h"

/* These lenses have one scale and one translation per output component.
 * The screen projection exchanges X and Y, but the offscreen mirror does
 * not. Exchange the view uniforms for the latter so that the same two
 * vector instructions work in both cases. CPU culling, lighting and
 * billboards continue to use the original camera matrices. */
static bool upright;
#ifndef MSR_HW_BUILD
/* The 2x2 reference capture shifts X and Y by a multiple of W.
 * In perspective W is proportional to eye Z. Fold that shear into
 * the uploaded affine rows. Ordinary lenses cost no extra shader ops. */
static float shearX, shearY;
#endif

void renderSetProjection(int location,const C3D_Mtx *projection)
{
	const C3D_FVec *p=projection->r;
	upright=p[0].y==0.0f;
#ifndef MSR_HW_BUILD
	shearX=p[1].z ? p[1].z/(upright ? p[1].y : p[1].x) : 0.0f;
	shearY=p[0].z ? p[0].z/(upright ? p[0].x : p[0].y) : 0.0f;
#endif
	C3D_FVUnifSet(GPU_VERTEX_SHADER,location,upright ? p[0].x : p[0].y,
	              upright ? p[1].y : p[1].x,p[2].z,p[3].z);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,location+1,p[0].w,p[1].w,p[2].w,p[3].w);
}

void renderSetModelView(int location,const C3D_Mtx *modelView)
{
	C3D_FVec *m=C3D_FVUnifWritePtr(GPU_VERTEX_SHADER,location,3);
	m[0]=modelView->r[upright ? 1 : 0];
	m[1]=modelView->r[upright ? 0 : 1];
	m[2]=modelView->r[2];
#ifndef MSR_HW_BUILD
	if (shearX) m[0]=FVec4_Add(m[0],FVec4_Scale(m[2],shearX));
	if (shearY) m[1]=FVec4_Add(m[1],FVec4_Scale(m[2],shearY));
#endif
}
#endif
