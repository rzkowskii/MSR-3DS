#ifndef MSR_RENDER_COURSE_H
#define MSR_RENDER_COURSE_H
/* The built-in test course (ground, road, hills and a textured sign) drawn when no city is being driven. */
#include "render_assets.h"

void renderCourseReset(void);
/* Builds the vertex buffers. False when linear memory runs out. */
bool renderCourseBuild(void);
/* The sign's texture. */
void renderCourseLoadSign(const char *path,bool *cacheRangesReady,RaceLoadControl *load);
bool renderCourseSignReady(void);
/* Quads built, and the first quad of the sign (for the session signature log). */
u32 renderCourseQuads(void);
u32 renderCourseSignFirst(void);
/* Flat-coloured quads. Expects the flat texture environment and the camera's model view. */
void renderCourseDrawGround(void);
void renderCourseDrawSign(void);
void renderCourseFree(void);

#endif
