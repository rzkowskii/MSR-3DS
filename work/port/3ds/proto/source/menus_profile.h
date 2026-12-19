#ifndef MSR_MENUS_PROFILE_H
#define MSR_MENUS_PROFILE_H
/* What the profile pages (retail screens 8 to 10) do with the SD card: scan the save for the file
 * panel, load it, start a new game and save it. The flow (menus_flow.c) only asks; this carries the
 * request out through frontend_session.h. */
#include <stdbool.h>
#include "frontend_session.h"
#include "audio_cd.h"

/* main.c, once the store is loaded. Without it the profile pages stay off. */
void menusProfileBind(FsessStore *store, const MenusPack *pack);
bool menusProfileBound(void);
/* The existing save policy writes a changed disc or source on the next commit. */
void menusProfileReadStereo(AudioCdSettings *out);
bool menusProfileSetStereo(const AudioCdSettings *settings);
/* Reads the card into flow->profileFile and flow->file. */
void menusProfileScan(MenusFlow *flow);
/* Carries out flow->request, if any, and reports back to the flow. */
void menusProfileRun(MenusFlow *flow);

#endif
