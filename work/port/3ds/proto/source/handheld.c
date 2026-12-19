#include "handheld.h"
#include "input_map.h"

static const HandheldPrefs defaults = {.night = 1, .pad = 1, .pedals = 2};

HandheldPrefs *handheldSession(void)
{
	static HandheldPrefs prefs;
	static bool ready;
	if (!ready) { prefs = defaults; ready = true; }
	return &prefs;
}

void handheldControls(const HandheldPrefs *prefs, ControlsConfig *cfg)
{
	static const int pad[] = {6, INPUT3DS_DEFAULT_DEAD_ZONE, 24};
	static const int pedals[] = {0, 3, CTL_PEDAL_RAMP_FRAMES};
	cfg->deadZone = pad[prefs->pad < 3 ? prefs->pad : defaults.pad];
	cfg->rampFrames = pedals[prefs->pedals < 3 ? prefs->pedals : defaults.pedals];
}

void handheldOpen(HandheldPanel *panel, bool canWide, bool wide)
{
	*panel = (HandheldPanel){.draft = *handheldSession(), .open = true, .canWide = canWide,
	                         .focus = canWide ? HH_SCREEN : HH_NIGHT};
	panel->draft.wide = canWide && wide;
}

int handheldChoice(const HandheldPanel *panel, int row)
{
	switch (row) {
	case HH_SCREEN: return panel->draft.wide;
	case HH_NIGHT: return panel->draft.night;
	case HH_PAD: return panel->draft.pad;
	case HH_PEDALS: return panel->draft.pedals;
	default: return -1;
	}
}

static int columns(int row)
{
	return row == HH_ACTIONS ? 4 : row == HH_SCREEN ? 2 : 3;
}

DashRect handheldRect(int row, int column)
{
	if (row < HH_SCREEN || row > HH_ACTIONS || column < 0 || column >= columns(row))
		return (DashRect){0};
	if (row == HH_ACTIONS) return (DashRect){6 + 78 * column, 204, 74, 30};
	const int span = row == HH_SCREEN ? 102 : 68;
	return (DashRect){114 + span * column, 25 + 34 * row, span - 4, 30};
}

static bool choose(HandheldPanel *p, int row, int col)
{
	p->saveFailed = false;
	if (row == HH_ACTIONS) {
		if (col == HH_RESET) p->draft = defaults;
		else if (col == HH_SAVE) {
			p->draft.screenSet = p->canWide;
			p->saveRequested = true;
		}
		else {
			p->open = false;
			if (col == HH_APPLY) {
				p->draft.screenSet = p->canWide;
				*handheldSession() = p->draft;
				return true;
			}
		}
		return false;
	}
	if (row == HH_SCREEN && !p->canWide) return false;
	p->focus = row;
	switch (row) {
	case HH_SCREEN: p->draft.wide = col != 0; break;
	case HH_NIGHT: p->draft.night = col; break;
	case HH_PAD: p->draft.pad = col; break;
	case HH_PEDALS: p->draft.pedals = col; break;
	}
	return false;
}

bool handheldSaveFinished(HandheldPanel *p, bool verified)
{
	if (!p->open || !p->saveRequested) return false;
	p->saveRequested = false;
	if (verified) return choose(p, HH_ACTIONS, HH_APPLY);
	p->saveFailed = true;
	return false;
}

bool handheldStep(HandheldPanel *p, unsigned buttons, int x, int y)
{
	if (!p->open || p->saveRequested) return false;
	if (buttons & MENUS_BTN_B) return choose(p, HH_ACTIONS, HH_CANCEL);
	if (buttons & MENUS_BTN_START) return choose(p, HH_ACTIONS, HH_APPLY);
	if (buttons & MENUS_BTN_X) return choose(p, HH_ACTIONS, HH_RESET);
	if (buttons & MENUS_BTN_Y) return choose(p, HH_ACTIONS, HH_SAVE);
	const int first = p->canWide ? HH_SCREEN : HH_NIGHT;
	if (buttons & MENUS_BTN_UP) p->focus = p->focus == first ? HH_PEDALS : p->focus - 1;
	else if (buttons & MENUS_BTN_DOWN) p->focus = p->focus == HH_PEDALS ? first : p->focus + 1;
	else if (buttons & (MENUS_BTN_LEFT | MENUS_BTN_RIGHT | MENUS_BTN_A)) {
		const int count = columns(p->focus);
		const int delta = buttons & MENUS_BTN_LEFT ? count - 1 : 1;
		choose(p, p->focus, (handheldChoice(p, p->focus) + delta) % count);
	} else if (!buttons && x >= 0 && y >= 0) {
		for (int row = first; row <= HH_ACTIONS; ++row)
			for (int col = 0; col < columns(row); ++col) {
				const DashRect r = handheldRect(row, col);
				if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h)
					return choose(p, row, col);
			}
	}
	return false;
}
