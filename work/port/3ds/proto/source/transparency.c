#include "transparency.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
static int compare(const void *left,const void *right)
{
    const TransparentTriangle *a=left,*b=right;
    if (a->depth>b->depth) return -1;
    if (a->depth<b->depth) return 1;
    if (a->first<b->first) return -1;
    return a->first>b->first;
}
bool transparencySortTracked(TransparentTriangle *triangles,size_t count,
                             const float eye[3],const float forward[3],bool *reordered)
{
    bool finiteDepths=true;
    bool ordered=true;
    for (size_t i=0;i<count;i++) {
        TransparentTriangle *t=&triangles[i];
        t->depth=(t->x-eye[0])*forward[0]+(t->y-eye[1])*forward[1]+(t->z-eye[2])*forward[2];
        if (!isfinite(t->depth)) {
            finiteDepths=false;
            /* Keep ordering defined even when extreme or invalid inputs produce NaN. */
            if (isnan(t->depth)) t->depth=-INFINITY;
        }
        /* Camera motion can change every depth while preserving the order. */
        if (ordered && i && compare(t-1,t)>0) ordered=false;
    }
    if (reordered) *reordered=!ordered;
    if (!ordered) qsort(triangles,count,sizeof(*triangles),compare);
    return finiteDepths;
}

bool transparencySort(TransparentTriangle *triangles,size_t count,
                      const float eye[3],const float forward[3])
{
    return transparencySortTracked(triangles,count,eye,forward,NULL);
}

/* Half a pixel of the 400x240 screen, whose 240 lines run along x here. */
#define HALF_PIXEL_X (0.5f/120.0f)
#define HALF_PIXEL_Y (0.5f/200.0f)
#define THIN_PIXELS 0.15f

bool transparencyScreenBox(const float clip[3][4],const float corner[3][3],bool cullBack,ScreenBox *box)
{
    float at[3][2];
    *box=(ScreenBox){{-1.0f,-1.0f},{1.0f,1.0f}};
    for (unsigned v=0;v<3;v++) {
        float c[3];
        for (unsigned r=0;r<3;r++)
            c[r]=clip[r][0]*corner[v][0]+clip[r][1]*corner[v][1]+clip[r][2]*corner[v][2]+clip[r][3];
        if (!(c[2]>0.1f)) return true;
        at[v][0]=c[0]/c[2];
        at[v][1]=c[1]/c[2];
        if (!isfinite(at[v][0]) || !isfinite(at[v][1])) return true;
    }
    if (cullBack) {
        /* In pixels: twice the area over the longest edge is the smallest height. */
        float edge[3][2],longest=0.0f;
        for (unsigned v=0;v<3;v++) {
            edge[v][0]=(at[(v+1)%3][0]-at[v][0])*120.0f;
            edge[v][1]=(at[(v+1)%3][1]-at[v][1])*200.0f;
            longest=fmaxf(longest,edge[v][0]*edge[v][0]+edge[v][1]*edge[v][1]);
        }
        const float twice=edge[2][0]*edge[0][1]-edge[2][1]*edge[0][0];
        if (twice<0.0f && twice*twice>THIN_PIXELS*THIN_PIXELS*longest) return false;
    }
    for (unsigned k=0;k<2;k++) {
        const float half=k ? HALF_PIXEL_Y : HALF_PIXEL_X;
        box->lo[k]=fmaxf(-1.0f,fminf(at[0][k],fminf(at[1][k],at[2][k]))-half);
        box->hi[k]=fminf(1.0f,fmaxf(at[0][k],fmaxf(at[1][k],at[2][k]))+half);
    }
    return true;
}

static bool overlap(const ScreenBox *a,const ScreenBox *b)
{
    return a->lo[0]<b->hi[0] && b->lo[0]<a->hi[0] && a->lo[1]<b->hi[1] && b->lo[1]<a->hi[1];
}

/* How far back a triangle looks for a run of its state: it bounds the work, not the correctness. */
enum { LOOK_BACK = 96 };

size_t transparencyBatch(const ScreenBox *box,const uint32_t *state,size_t count,uint32_t *order,
                         TransparentRun *run,uint32_t *next)
{
    size_t runs=0;
    for (size_t i=0;i<count;i++) {
        size_t join=SIZE_MAX;
        for (size_t back=0;back<LOOK_BACK && back<runs;back++) {
            const TransparentRun *r=&run[runs-1-back];
            if (r->state==state[i]) {join=runs-1-back;break;}
            if (!overlap(&r->box,&box[i])) continue;
            uint32_t j=r->head;
            while (j!=UINT32_MAX && !overlap(&box[j],&box[i])) j=next[j];
            if (j!=UINT32_MAX) break;     /* it must stay behind this one */
        }
        next[i]=UINT32_MAX;
        if (join==SIZE_MAX) {
            run[runs++]=(TransparentRun){box[i],state[i],(uint32_t)i,(uint32_t)i};
            continue;
        }
        TransparentRun *r=&run[join];
        next[r->tail]=(uint32_t)i;
        r->tail=(uint32_t)i;
        for (unsigned k=0;k<2;k++) {
            r->box.lo[k]=fminf(r->box.lo[k],box[i].lo[k]);
            r->box.hi[k]=fmaxf(r->box.hi[k],box[i].hi[k]);
        }
    }
    size_t done=0;
    for (size_t r=0;r<runs;r++)
        for (uint32_t j=run[r].head;j!=UINT32_MAX;j=next[j]) order[done++]=j;
    return runs;
}
