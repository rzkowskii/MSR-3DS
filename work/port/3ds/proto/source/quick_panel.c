#include "quick_panel.h"
#include "modes_rules.h"
#include <stdio.h>

DashRect quickPanelRect(int cell)
{
	if (cell == QP_DONE) return (DashRect){210, 205, 104, 30};
	if (cell < 0 || cell >= QP_COUNT) return (DashRect){0};
	return (DashRect){cell < QP_RIVAL ? 6 : 162, 28 + (cell % 5) * 35, 152, 32};
}

bool quickPanelEnabled(const MenusFlow *flow, int cell)
{
	if (cell == QP_HANDICAP) return menusQuickOppCount(flow) == 1;
	if (cell == QP_FILL) return menusQuickOppCount(flow) < 5;
	return cell >= 0 && cell <= QP_DONE;
}

void quickPanelCaption(const MenusFlow *f, int cell, char label[32])
{
	switch (cell) {
	case QP_LAPS: snprintf(label, 32, "%d %s", f->quickLaps, f->quickLaps == 1 ? "lap" : "laps"); break;
	case QP_TIME: mrTimeOfDayName(f->quickTimeOfDay, label, 32); break;
	case QP_WEATHER: snprintf(label, 32, "%s", mrWeatherName(f->quickWeather)); break;
	case QP_HANDICAP:
		if (quickPanelEnabled(f, cell)) snprintf(label, 32, "%+d s", f->quickHandicapSec);
		else snprintf(label, 32, "1 rival only");
		break;
	case QP_FILL: snprintf(label, 32, "%s", quickPanelEnabled(f, cell) ? "Fill grid" : "Full grid"); break;
	case QP_DONE: snprintf(label, 32, "B   Done"); break;
	default: {
		const int car = cell >= QP_RIVAL && cell < QP_COUNT ? f->quickOppCar[cell - QP_RIVAL] : -1;
		const char *name = car >= 0 && f->pack && car < f->pack->carCount ? f->pack->cars[car].ident : NULL;
		snprintf(label, 32, "%s", name && *name ? name : "Add car");
		break;
	}
	}
}

void quickPanelStep(QuickPanel *panel, MenusFlow *f, unsigned buttons, int x, int y)
{
	if (!panel->open) return;
	if (!f->pack || f->state != MENUS_PRERACE || f->source != MENUS_SRC_QUICK ||
	    (buttons & (MENUS_BTN_B | MENUS_BTN_START | MENUS_BTN_Y))) {
		panel->open = false;
		return;
	}
	if (buttons & (MENUS_BTN_L | MENUS_BTN_R)) {
		panel->focus = (panel->focus + 5) % QP_COUNT;
		return;
	}
	if (buttons & (MENUS_BTN_UP | MENUS_BTN_DOWN)) {
		const int delta = buttons & MENUS_BTN_UP ? -1 : 1;
		panel->focus = (panel->focus + QP_COUNT + delta) % QP_COUNT;
		return;
	}
	if (!buttons) {
		if (x < 0 || y < 0) return;
		for (int cell = 0; cell <= QP_DONE; ++cell) {
			const DashRect r = quickPanelRect(cell);
			if (x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) continue;
			if (cell == QP_DONE) { panel->open = false; return; }
			if (!quickPanelEnabled(f, cell)) return;
			panel->focus = cell;
			if (cell == QP_FILL) buttons = MENUS_BTN_A;
			else if (x < r.x + QP_ARROW_WIDTH) buttons = MENUS_BTN_LEFT;
			else if (x >= r.x + r.w - QP_ARROW_WIDTH) buttons = MENUS_BTN_RIGHT;
			else buttons = MENUS_BTN_A;
			break;
		}
	}
	if (!(buttons & (MENUS_BTN_A | MENUS_BTN_LEFT | MENUS_BTN_RIGHT))) return;
	static const int rows[] = {
		MENUS_PRERACE_QUICK_LAPS, MENUS_PRERACE_QUICK_TIME,
		MENUS_PRERACE_QUICK_WEATHER, MENUS_PRERACE_QUICK_HANDICAP
	};
	const int cell = panel->focus;
	if (!quickPanelEnabled(f, cell) || cell >= QP_COUNT) return;
	if (cell == QP_FILL) {
		if (buttons & MENUS_BTN_A) menusQuickFill(f);
		return;
	}
	const int row = cell < QP_FILL ? rows[cell] : MENUS_PRERACE_QUICK_OPP1 + cell - QP_RIVAL;
	menusQuickAdjust(f, row, buttons);
}
