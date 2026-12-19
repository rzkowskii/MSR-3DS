#ifdef __3DS__
#include "car_rear.h"
#include <math.h>

/* The top screen in race view has two pixels-per-unit scales. Accept
 * lenses for which even the smaller clears this lower bound. */
#define REAR_FOCAL 208.0f

static inline float extent(float a,float b,float c)
{
	return fmaxf(fabsf(a),fmaxf(fabsf(b),fabsf(c)));
}

/* Test once at load. At fixed d, the largest facing dot over the camera
 * rectangle is d*slope minus offset. The squared distance bound is convex
 * in d, so checking both ends proves the inequality for the entire view.
 * Like city_cells.c, keep slivers that could flip when rasterised. */
bool carFacesAway(CarRearView view,fpos p,fpos a,fpos b)
{
	const C3D_FVec u=FVec3_New(a.x-p.x,a.y-p.y,a.z-p.z),v=FVec3_New(b.x-p.x,b.y-p.y,b.z-p.z);
	const C3D_FVec w=FVec3_Subtract(u,v),n=FVec3_Cross(u,v);
	const float edge=fmaxf(FVec3_Dot(u,u),fmaxf(FVec3_Dot(v,v),FVec3_Dot(w,w)));
	const float square=FVec3_Dot(n,n);
	if (!(square>1e-6f*edge*edge)) return false;
	const float slope=view.side*fabsf(n.x)+(n.y>0 ? view.high : view.low)*n.y-n.z;
	const float offset=n.x*p.x+n.y*p.y+n.z*p.z;
	const float d0=offset-view.from*slope,d1=offset-view.to*slope;
	/* Reserve at least 10 cm for errors in the pose, including its inverse. */
	if (!(d0>0 && d1>0 && d0*d0>0.01f*square && d1*d1>0.01f*square)) return false;
	const float x=extent(p.x,a.x,b.x),y=extent(p.y,a.y,b.y);
	const float lo=fminf(p.z,fminf(a.z,b.z)),hi=fmaxf(p.z,fmaxf(a.z,b.z));
	const float height=fmaxf(fabsf(view.high),fabsf(view.low));
	/* 0.20 pixels includes margin for the accepted near-rigid transforms. */
	const float need=sqrtf(edge)*(0.20f/REAR_FOCAL);
	for (int i=0;i<2;i++) {
		const float d=i ? view.to : view.from;
		const float dx=view.side*d+x,dy=height*d+y,dz=fmaxf(d+hi,-(d+lo));
		if (!((i ? d1 : d0)>need*(dx*dx+dy*dy+dz*dz))) return false;
	}
	return true;
}

static inline float radius(C3D_FVec axis,C3D_FVec half)
{
	return fabsf(axis.x)*half.x+fabsf(axis.y)*half.y+fabsf(axis.z)*half.z;
}

/* Only use the shortened list for a rigid, positively oriented body
 * and the normal right-handed perspective. Require the entire body in
 * front of the near plane. */
bool carRearViewActive(CarRearView view,const DrawBounds *bounds,const C3D_Mtx *m,const C3D_Mtx *lens)
{
	const C3D_FVec *r=lens->r;
	if (!(r[3].z==-1 && r[3].w==0 && r[0].y*120>=REAR_FOCAL && -r[1].x*200>=REAR_FOCAL &&
	      r[0].x==0 && r[1].y==0 && r[0].z==0 && r[1].z==0 && r[0].w==0 && r[1].w==0 &&
	      r[3].x==0 && r[3].y==0)) return false;
	const C3D_FVec a=m->r[0],b=m->r[1],c=m->r[2];
	const C3D_FVec x=FVec3_Cross(b,c);
	const float det=FVec3_Dot(a,x);
	if (!(det>0.98f && det<1.02f &&
	      fabsf(FVec3_Dot(a,a)-1)<0.02f && fabsf(FVec3_Dot(b,b)-1)<0.02f &&
	      fabsf(FVec3_Dot(c,c)-1)<0.02f && fabsf(FVec3_Dot(a,b))<0.02f &&
	      fabsf(FVec3_Dot(b,c))<0.02f && fabsf(FVec3_Dot(a,c))<0.02f)) return false;
	const C3D_FVec y=FVec3_Cross(c,a),z=FVec3_Cross(a,b);
	/* Cramer's rule, leaving the positive determinant on both sides. */
	const float d=a.w*x.z+b.w*y.z+c.w*z.z;
	const float ex=-(a.w*x.x+b.w*y.x+c.w*z.x),ey=-(a.w*x.y+b.w*y.y+c.w*z.y);
	if (!(d>=view.from*det && d<=view.to*det && fabsf(ex)<=view.side*d &&
	      ey>=view.low*d && ey<=view.high*d)) return false;
	const fpos lo=bounds->minimum,hi=bounds->maximum;
	const C3D_FVec centre=FVec4_New((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f,1);
	const C3D_FVec half=FVec3_New((hi.x-lo.x)*0.5f,(hi.y-lo.y)*0.5f,(hi.z-lo.z)*0.5f);
	const float middle=-FVec4_Dot(c,centre),dz=radius(c,half),depth=middle-dz;
	/* In this projection -w < clip.z < 0 between the near and far planes. */
	if (!(depth>0.5f && r[2].z<0 && r[2].w>depth*(r[2].z-1) &&
	      r[2].w<(middle+dz)*r[2].z)) return false;
	/* Keep the original indices when clipping might create a thin edge. */
	const float screenX=-r[1].x*(fabsf(FVec4_Dot(a,centre))+radius(a,half));
	const float screenY=r[0].y*(fabsf(FVec4_Dot(b,centre))+radius(b,half));
	return screenX<0.99f*depth && screenY<0.99f*depth;
}
#endif
