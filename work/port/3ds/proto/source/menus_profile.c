/* 3DS glue (like menus_3ds.c): host unit tests that link every source have no diag.c. */
#ifdef __3DS__
#include "menus_profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_settings.h"
#include "audio_cd_save.h"
#include "diag.h"
#include "saves_profile.h"

static FsessStore *g_store;
static const MenusPack *g_pack;

void menusProfileBind(FsessStore *store, const MenusPack *pack)
{
	g_store = store;
	g_pack = pack;
}

bool menusProfileBound(void) { return g_store && g_pack; }

void menusProfileReadStereo(AudioCdSettings *out)
{
	audioCdReadSave(g_store ? &g_store->profile : NULL, out);
}

bool menusProfileSetStereo(const AudioCdSettings *settings)
{
	if (!g_store || !settings) return false;
	AudioCdSettings previous;
	menusProfileReadStereo(&previous);
	if (previous.radioOn == settings->radioOn && previous.cdIndex == settings->cdIndex &&
	    previous.playMode == settings->playMode && previous.personalCount == settings->personalCount &&
	    !memcmp(previous.personalTracks, settings->personalTracks, AUDIO_CD_PERSONAL_MAX)) return false;
	audioCdWriteSave(&g_store->profile, settings);
	g_store->dirty = true;
	return true;
}

static void name12(const SavesProfile *p, size_t at, char out[13])
{
	memcpy(out, p->data + at, 12);
	out[12] = '\0';
}

void menusProfileScan(MenusFlow *f)
{
	f->profileFile = false;
	memset(&f->file, 0, sizeof f->file);
	if (!g_store) return;
	SavesProfile *p = malloc(sizeof *p);
	SavesSettings *s = malloc(sizeof *s);
	if (p && s) {
		SavesResult r = savesLoadForCatalog(&g_store->fs, &g_store->paths, g_store->catalogId, p, s);
		/* F1: this pack's set-aside save is what LOAD would bring back, so it is the file on the card. */
		if (r == SAVES_NOT_FOUND && savesLoadAside(&g_store->fs, &g_store->paths, g_store->catalogId, p, s)) r = SAVES_OK;
		if (r == SAVES_OK || r == SAVES_RECOVERED_TMP || r == SAVES_RECOVERED_BAK) {
			f->profileFile = true;
			name12(p, SAVES_OFF_SUMMARY_FIRST, f->file.first);
			name12(p, SAVES_OFF_SUMMARY_SECOND, f->file.last);
			name12(p, SAVES_OFF_SUMMARY_NICK, f->file.nick);
			f->file.kudos = savesGetF32(p, SAVES_OFF_SUMMARY_KUDOS);
			for (int i = 0; i < 6; i++) f->file.stamp[i] = savesGetU32(p, SAVES_OFF_STAMP + 4 * (size_t)i);
		}
	}
	free(p);
	free(s);
}

void menusProfileRun(MenusFlow *f)
{
	const MenusProfileRequest request = f->request;
	if (request == MENUS_PROF_NONE || !g_store) return;
	bool ok = true;
	const char *failure = "could not load the saved game";
	if (request == MENUS_PROF_LOAD) {
		const SavesResult r = fsessStoreLoad(g_store, g_pack);
		ok = r == SAVES_OK || r == SAVES_RECOVERED_TMP || r == SAVES_RECOVERED_BAK;
		if (ok) audioSettingsSeedAbsent(&g_store->profile);   /* A: before the settings page or a camera word reads or writes it */
		f->vehicleChoiceConfirmed = false;
		fsessSyncFlow(g_store, f);
		diagLog("PROFILE page load=%s kudos=%.1f", savesResultName(r), savesKudos(&g_store->profile));
	} else if (request == MENUS_PROF_NEW) {
		fsessNewGame(g_store, g_pack);
		audioSettingsNewProfile(&g_store->profile);
		f->vehicleChoiceConfirmed = false;
		fsessSyncFlow(g_store, f);
		diagLog("PROFILE page new game (held until saved)");
	} else if (request == MENUS_PROF_SAVE) {
		fsessPullFlow(g_store, f);
		if (f->fileSaveNew) {
			savesNameSet(&g_store->profile, 0, f->names[MENUS_NAME_FIRST]);
			savesNameSet(&g_store->profile, 1, f->names[MENUS_NAME_LAST]);
			savesNameSet(&g_store->profile, 2, f->names[MENUS_NAME_NICK]);
		}
		const bool wasHeld = g_store->held;
		g_store->held = false;
		const SavesResult r = fsessSaveNow(g_store);
		ok = r == SAVES_OK;
		if (!ok) {
			/* Keep the write error on File Save. A failed write must not enable autosaves. */
			failure = fsessSaveNoticeFor(g_store);
			g_store->held = wasHeld;
		}
		diagLog("PROFILE save (%s)=%s", f->fileSaveNew ? "new game" : "home", savesResultName(r));
		fsessSyncFlow(g_store, f);
		menusProfileScan(f);
	} else {   /* proceed without saving: the new names stay in RAM, the card is left alone */
		savesNameSet(&g_store->profile, 0, f->names[MENUS_NAME_FIRST]);
		savesNameSet(&g_store->profile, 1, f->names[MENUS_NAME_LAST]);
		savesNameSet(&g_store->profile, 2, f->names[MENUS_NAME_NICK]);
		g_store->held = true;
		diagLog("PROFILE page proceed without save");
	}
	menusFlowProfileDone(f, ok);
	if (ok && request == MENUS_PROF_SAVE && f->state == MENUS_HOME) f->message = "Game saved";   /* the port's own line */
	if (!ok) f->message = failure;
}
#endif
