#ifndef MSR_KUDOS_MOTION_H
#define MSR_KUDOS_MOTION_H
#include "kudos_style.h"
#include <string.h>
typedef struct { float x,y,z; } KudosVector;
/* Native vehicle +0x20 basis / +0x40 displacement per update, not m/s.
 * split=-1 before the first start crossing; finished is the native finish flag.
 * This does not generate contact timers or alter vehicle dynamics. */
bool kudosStyleMotion(KudosStyle *state,KudosVector basis,KudosVector velocity,
                       float refresh,bool contactActive,int16_t split,
                       int32_t sceneRunning,int32_t finished);
/* The two vectors 0x8c0531ea reads from a retail-layout car record: use these
 * when the native vehicle simulation is stepping the car, instead of vectors
 * derived from yaw and rendered positions. */
static inline void kudosMotionFromCar(const uint8_t *car,KudosVector *basis,KudosVector *velocity)
{
    memcpy(basis,car+0x20,sizeof *basis);
    memcpy(velocity,car+0x40,sizeof *velocity);
}
#endif
