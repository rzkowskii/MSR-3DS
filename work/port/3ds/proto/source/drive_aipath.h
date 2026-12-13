#ifndef MSR_DRIVE_AIPATH_H
#define MSR_DRIVE_AIPATH_H
#include <stdbool.h>
#include "aidriver_path.h"
#include "route.h"
/* Host/QA aid for MSRDRIVE1. Give the car clearance along stretches where the AI line hugs a road edge.
 * A zero half-width keeps the raw line. Returns false (out untouched) for fewer than 3 finite segments. Free with routeFree. */
bool driveRouteFromAiPath(Route *out, const AiPath *path, float halfWidth);
#endif
