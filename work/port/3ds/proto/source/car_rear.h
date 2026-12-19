/* Extra indices for the common view from behind a car. All other
 * viewpoints, including the mirror, keep the original index ranges. */
#ifndef MSR_CAR_REAR_H
#define MSR_CAR_REAR_H
#ifdef __3DS__
#include "render_bounds.h"

typedef struct {
	float from,to;           /* d = -eye.z in the car's local coordinates */
	float side,low,high;  /* |eye.x| <= side*d, low*d <= eye.y <= high*d */
} CarRearView;

bool carFacesAway(CarRearView view,fpos p,fpos a,fpos b);
bool carRearViewActive(CarRearView view,const DrawBounds *bounds,const C3D_Mtx *m,const C3D_Mtx *lens);
#endif
#endif
