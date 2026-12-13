#ifndef MSR_AI_START_H
#define MSR_AI_START_H
/* Race-start passes of the CARS init 0x8c03b3e2 that are not per-car AI setup. See notes/glue.md. */
#include "aimem.h"

void ai_8c07e890(AiMem *m);   /* rank list G+0x1d9e8 and the driver rank fields D+0x1f4..+0x210 */
void ai_8c09de00(AiMem *m);   /* after the per-car init: lap count of cars split by the line */
#endif
