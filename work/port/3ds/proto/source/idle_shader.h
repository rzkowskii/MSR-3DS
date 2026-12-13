#ifndef MSR_IDLE_SHADER_H
#define MSR_IDLE_SHADER_H

#include <stdbool.h>

bool idleShaderPrepare(void);
/* Bind before releasing a live scene shader. Requires an active C3D context. */
void idleShaderBind(void);
/* Release only when no further C3D contexts will open. */
void idleShaderRelease(void);

#endif
