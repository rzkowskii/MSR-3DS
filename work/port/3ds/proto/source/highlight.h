#ifndef MSR_HIGHLIGHT_H
#define MSR_HIGHLIGHT_H
#include <stdint.h>
#include <stdbool.h>
typedef struct {uint32_t first,count,normalFirst,normalCount;} HighlightGroup;
typedef struct {HighlightGroup *groups;float *normals;uint32_t count,normalCount;} HighlightGroups;
bool highlightLoad(HighlightGroups *groups,const char *path,uint32_t expectedCorners);
void highlightFree(HighlightGroups *groups);
bool highlightSelected(const HighlightGroups *groups,uint32_t index,const float basis[9]);
#endif
