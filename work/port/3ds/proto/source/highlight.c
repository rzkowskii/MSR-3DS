#include "highlight.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void highlightFree(HighlightGroups *groups)
{
    free(groups->groups);free(groups->normals);*groups=(HighlightGroups){0};
}
bool highlightLoad(HighlightGroups *groups,const char *path,uint32_t expectedCorners)
{
    struct {char magic[4];uint16_t version,stride;uint32_t count,normals;} h;
    _Static_assert(sizeof(h)==16,"highlight header");
    _Static_assert(sizeof(HighlightGroup)==16,"highlight group");
    FILE *f=fopen(path,"rb");if (!f) return false;
    bool ok=fread(&h,sizeof h,1,f)==1 && !memcmp(h.magic,"MSHG",4) && h.version==1 && h.stride==16 &&
        h.count && h.count<=20000 && h.normals>=3 && h.normals<=60000 && expectedCorners && expectedCorners<=60000;
    HighlightGroups next={0};
    if (ok) {
        next.count=h.count;next.normalCount=h.normals;
        next.groups=malloc(h.count*sizeof(*next.groups));next.normals=malloc(h.normals*3*sizeof(float));
        ok=next.groups && next.normals && fread(next.groups,sizeof(*next.groups),h.count,f)==h.count &&
            fread(next.normals,12,h.normals,f)==h.normals && fgetc(f)==EOF && !ferror(f);
    }
    fclose(f);
    uint32_t corner=0,normal=0;
    for (uint32_t i=0;ok && i<next.count;i++) {
        HighlightGroup g=next.groups[i];
        ok=g.first==corner && g.normalFirst==normal && g.count%3==0 && g.count<=expectedCorners-corner &&
            g.normalCount>=3 && g.normalCount<=next.normalCount-normal;
        if (ok) {corner+=g.count;normal+=g.normalCount;}
    }
    ok=ok && corner==expectedCorners && normal==next.normalCount;
    for (uint32_t i=0;ok && i<next.normalCount;i++) {
        float squared=0;
        for (unsigned k=0;k<3;k++) {float v=next.normals[i*3+k];squared+=v*v;if (!isfinite(v)) ok=false;}
        if (squared<.98f || squared>1.01f) ok=false;
    }
    if (!ok) {highlightFree(&next);return false;}
    highlightFree(groups);*groups=next;return true;
}
bool highlightSelected(const HighlightGroups *groups,uint32_t index,const float basis[9])
{
    if (index>=groups->count) return false;
    HighlightGroup g=groups->groups[index];
    for (uint32_t i=0;i<g.normalCount;i++) {
        const float *n=groups->normals+(g.normalFirst+i)*3;
        float dot=basis[0]*n[0]+basis[1]*n[1]+basis[2]*n[2];
        if (dot>0.85f) return true;
    }
    return false;
}
