#include "kudos_motion.h"
#include <math.h>

static float dot(KudosVector a,KudosVector b)
{
    volatile float x=a.x*b.x,y=a.y*b.y,z=a.z*b.z;
    return ((0.0f+x)+y)+z;
}
static bool normal(KudosVector *v)
{
    float length=sqrtf(dot(*v,*v));
    if (!isfinite(length) || length<=0) return false;
    float inverse=1.0f/length;
    v->x*=inverse;v->y*=inverse;v->z*=inverse;
    return true;
}
bool kudosStyleMotion(KudosStyle *state,KudosVector basis,KudosVector velocity,
                       float refresh,bool contactActive,int16_t split,
                       int32_t sceneRunning,int32_t finished)
{
    if (!isfinite(refresh) || refresh<20 || refresh>120 ||
        !isfinite(velocity.x) || !isfinite(velocity.y) || !isfinite(velocity.z) ||
        !isfinite(basis.x) || !isfinite(basis.y) || !isfinite(basis.z)) return false;
    KudosVector horizontal={velocity.x,0,velocity.z};
    float speed=sqrtf(dot(horizontal,horizontal));
    float unit=1609.300048828125f/(refresh*3600.0f);
    if (speed<unit*20.0f) speed=0;
    if (speed>unit*100.0f) speed=unit*100.0f;
    float fraction=speed/(unit*100.0f),slip=0;
    if (speed>0) {
        /* The executable normalizes twice: first XYZ, then after clearing Y.
         * Retain both rounds rather than replacing them with an XZ shortcut. */
        if (!normal(&basis) || !normal(&velocity)) return false;
        basis.y=0;velocity.y=0;
        if (!normal(&basis) || !normal(&velocity)) return false;
        slip=fabsf(dot(basis,velocity)+1.0f);
        if (slip>1.5707963705062866f) slip=0;
    }
    return kudosStyleStep(state,fraction,slip,refresh,contactActive,
                           split!=-1 && sceneRunning!=0 && finished==0);
}
