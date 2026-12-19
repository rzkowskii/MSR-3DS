#ifndef MSR_RENDER_LENS_H
#define MSR_RENDER_LENS_H
#include <3ds.h>
#include <citro3d.h>

/* Set a lens before its model-views, only from the render thread.
 * Supports the race's tilted perspective and orthographic screens, the
 * upright rear camera and the bring-up probe's identity matrix. */
void renderSetProjection(int location,const C3D_Mtx *projection);
void renderSetModelView(int location,const C3D_Mtx *modelView);
#endif
