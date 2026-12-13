#ifndef MSR_TRANSPARENCY_H
#define MSR_TRANSPARENCY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {
    float x,y,z,depth;
    unsigned first,batch;
    float radius;
    unsigned node;   /* of the city cell tree (city_cells.h) */
} TransparentTriangle;
/* Sort by view-space depth with source-range tie breaking. Return whether every depth is finite. */
bool transparencySort(TransparentTriangle *triangles,size_t count,
                      const float eye[3],const float forward[3]);
/* Also report whether the refreshed order required a sort. */
bool transparencySortTracked(TransparentTriangle *triangles,size_t count,
                             const float eye[3],const float forward[3],bool *reordered);

/* Blended batching. Blending gives another picture only when the order of two triangles that share a pixel changes, so
 * a triangle may join an earlier draw of its own state when it overlaps nothing drawn between. Boxes are in normalised
 * device coordinates, cut to the screen, with half a pixel added on every side. */
typedef struct {float lo[2],hi[2];} ScreenBox;
/* clip: the x, y and w rows of projection times view, each (x,y,z,1). A triangle reaching behind the eye gets the
 * whole screen. cullBack: false when the triangle faces away (clockwise on screen) so clearly that rounding its corners
 * to the rasteriser's sixteenth of a pixel cannot turn it over (as CELL_THIN_PIXELS of city_cells.h); it draws
 * nothing and is left out. */
bool transparencyScreenBox(const float clip[3][4],const float corner[3][3],bool cullBack,ScreenBox *box);

typedef struct {ScreenBox box;uint32_t state,head,tail;} TransparentRun;
/* box[i], state[i] describe triangle i of a back to front list. Writes the drawing order (count entries) and returns
 * the number of runs of one state. run and next are scratch of count entries each. */
size_t transparencyBatch(const ScreenBox *box,const uint32_t *state,size_t count,uint32_t *order,
                         TransparentRun *run,uint32_t *next);
#endif
