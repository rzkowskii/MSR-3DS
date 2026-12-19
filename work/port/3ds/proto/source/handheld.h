/* 3DS race preferences. Apply affects the session, Save also keeps them outside the VMU image. */
#ifndef MSR_HANDHELD_H
#define MSR_HANDHELD_H

#include "controls.h"
#include "dash_layout.h"

typedef struct {
	bool wide, screenSet;
	unsigned night, pad, pedals;
} HandheldPrefs;

enum { HH_SCREEN, HH_NIGHT, HH_PAD, HH_PEDALS, HH_ACTIONS };
enum { HH_CANCEL, HH_RESET, HH_APPLY, HH_SAVE };

typedef struct {
	HandheldPrefs draft;
	int focus;
	bool open, canWide, saveRequested, saveFailed;
} HandheldPanel;

HandheldPrefs *handheldSession(void);
void handheldControls(const HandheldPrefs *prefs, ControlsConfig *cfg);
void handheldOpen(HandheldPanel *panel, bool canWide, bool wide);
int handheldChoice(const HandheldPanel *panel, int row);
DashRect handheldRect(int row, int column);
/* One touch edge or one set of buttons. Save requests a write before applying the draft. */
bool handheldStep(HandheldPanel *panel, unsigned buttons, int x, int y);
bool handheldSaveFinished(HandheldPanel *panel, bool verified);

#endif
