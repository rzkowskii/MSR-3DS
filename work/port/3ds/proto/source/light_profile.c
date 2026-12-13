/* See light_profile.h. */
#include "light_profile.h"
#include "msr_trig.h"
void lightProfileDefault(float out[3]){out[0]=out[1]=out[2]=1.0f;}
void lightProfileFromSpin(float spin,float out[3])
{
    out[0]=msrSinf(spin,0);   /* 0x8c099b14 */
    out[1]=1.0f;              /* fldi1 */
    out[2]=msrCosf(spin,0);   /* 0x8c099998 */
}
float lightProfileDisplayStep(float spin){return spin+LIGHT_PROFILE_DISPLAY_STEP;}   /* fadd fr4,fr3 in 0x8c0c51e2 */
static float worldLight[3]={1.0f,1.0f,1.0f};
void lightWorldReset(void){lightProfileDefault(worldLight);}
void lightWorldSetFromSpin(float spin){lightProfileFromSpin(spin,worldLight);}
const float *lightWorld(void){return worldLight;}
