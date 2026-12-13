#include "kudos_setup.h"
#include <math.h>

static float slowThresholdMs(int32_t targetMs, int32_t chapter, float base, float fast)
{
    float seconds=(float)targetMs/1000.0f;
    float fraction=(float)chapter*(1.0f/24.0f);
    float reference=base-(base-fast)*fraction;
    float lapScale=reference/base;
    float margin=15.0f-(15.0f-2.0f)*fraction;
    float extra=margin*(seconds/60.0f);
    volatile float lap=lapScale*seconds;
    return ((extra+lap)+0.5f)*1000.0f;
}

static int32_t requestedDefaultMs(int32_t targetMs, int32_t chapter, float base, float fast,
                                  int32_t stepMs)
{
    if (targetMs <= 0 || targetMs >= 36000000 || chapter < 0 || chapter > 127 ||
        !isfinite(base) || !isfinite(fast) || fast <= 0 || base < fast || base > 36000) return 0;
    float milliseconds = slowThresholdMs(targetMs, chapter, base, fast);
    if (!isfinite(milliseconds) || milliseconds < 1000 || milliseconds >= 3276800) return 0;
    return ((int32_t)milliseconds / stepMs) * stepMs;
}

int32_t kudosTimedRunDefaultMs(int32_t targetMs, int32_t chapter, float base, float fast)
{
    return requestedDefaultMs(targetMs,chapter,base,fast,1000);
}

int32_t kudosHotlapDefaultMs(int32_t targetMs, int32_t chapter, float base, float fast)
{
    return requestedDefaultMs(targetMs,chapter,base,fast,100);
}

bool kudosContextInit(KudosContext *out,int32_t targetMs,int32_t chapter,
                      int32_t chapterCount,float carScale,float base,float fast)
{
    if (!out || targetMs<=0 || targetMs>=36000000 || chapter<0 || chapter>127 ||
        chapterCount<1 || chapterCount>127 || !isfinite(carScale) ||
        carScale<0.1f || carScale>16 || !isfinite(base) || !isfinite(fast) ||
        fast<=0 || base<fast || base>36000) return false;
    /* Original boot references at 0x8c109f74..8c109f8c are
     * chapter bounds 0/24, lap reference 60, margins 15/2, times 86/65.
     * 0x8c019bf2 derives adjustments BEFORE replacing 86/65 with GENERALCAR. */
    KudosContext c={.targetMs=targetMs,.chapter=chapter,.chapterCount=chapterCount,
        .carScale=carScale,.chapterAdjustment=1.0f/24.0f,
        .timeAdjustment=(1.0f-65.0f/86.0f)/4.0f};
    float milliseconds=slowThresholdMs(targetMs,chapter,base,fast);
    if (!isfinite(milliseconds) || milliseconds<=0 || milliseconds>=36000000) return false;
    /* 0x8c019cb4 integer-divides HOTLAP thresholds into 100 ms units. */
    c.slowMs=((int32_t)milliseconds/100)*100;
    float adjusted=(float)targetMs-((float)targetMs*c.timeAdjustment)*(carScale-1.0f);
    if (adjusted<=0 || (float)c.slowMs==adjusted) return false;
    *out=c;
    return true;
}

int32_t kudosChapterByte(int32_t chapter, KudosChapterBase base)
{
    if (base==KUDOS_CHAPTER_NUMBER) {
        if (chapter<1 || chapter>128) return KUDOS_CHAPTER_INVALID;
        return chapter-1;
    }
    if (chapter==KUDOS_CHAPTER_NONE) return KUDOS_CHAPTER_NONE;
    return chapter>=0 && chapter<=127 ? chapter : KUDOS_CHAPTER_INVALID;
}
