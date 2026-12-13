#ifndef MSR_LOAD_VIEW_H
#define MSR_LOAD_VIEW_H
/* 3DS-native race loading screen drawn in software straight into the bottom framebuffer (no GPU, no console):
 * dimmed original art from <root>bg/PIC_LOAD.b.msbg (tools/frontend_bg_pack.py) when present, glass panel,
 * circuit name, stage text and a progress bar. Returns false if the framebuffer cannot be drawn (caller falls back). */
#include <stdbool.h>

#define LOAD_VIEW_STAGE_TOTAL 7
bool loadViewDraw(const char *root, const char *circuit, const char *name, const char *stage, int stageIndex,
                  const char *detail, bool touchHint);
/* Release the cached background. */
void loadViewRelease(void);
#endif
