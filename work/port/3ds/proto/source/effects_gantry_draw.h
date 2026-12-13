/* Start-line gantry loader and draw pass: overhead beam + chevron boards (effects/gantry_*.tex) and
 * vertical StartLine side posts (models/startline.msh + textures/startline_000.tex), both Preset 1 opaque,
 * depth write, table fog. Either half draws independently when its pack files are present. */
#ifndef MSR_EFFECTS_GANTRY_DRAW_H
#define MSR_EFFECTS_GANTRY_DRAW_H

#include <stdbool.h>
#include "collision.h"

/* Load the three overhead gantry textures for the current phase from <topRoot>effects/.
 * Always records the phase so effectsGantryPrepare can still load StartLine posts if beam textures are absent. */
bool effectsGantryLoad(const char *topRoot, bool night);
/* Build gantry beam/boards and/or StartLine posts for Gate 0 (gate0 = 6 floats A.xyz, B.xyz, or NULL to read
 * from circuitRoot's event packet). Returns true if either the beam/boards or the posts are ready to draw. */
bool effectsGantryPrepare(const char *circuitRoot, const float *gate0, const CollisionGrid *grid);
/* Draw inside an open effectsDrawBegin/End block. Restores UV scale to 1 / EFFECT_UV_ONE. */
void effectsGantryDraw(bool sceneFog);
void effectsGantryUnload(void);

#endif
