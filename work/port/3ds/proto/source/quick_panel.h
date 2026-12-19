/* Optional Quick Race controls on the 3DS lower screen. */
#ifndef MSR_QUICK_PANEL_H
#define MSR_QUICK_PANEL_H

#include "dash_layout.h"

enum {
	QP_LAPS, QP_TIME, QP_WEATHER, QP_HANDICAP, QP_FILL,
	QP_RIVAL, QP_COUNT = QP_RIVAL + 5, QP_DONE = QP_COUNT
};
enum { QP_ARROW_WIDTH = 30 };
typedef struct {
	bool open;
	int focus;
} QuickPanel;

DashRect quickPanelRect(int cell);
bool quickPanelEnabled(const MenusFlow *flow, int cell);
void quickPanelCaption(const MenusFlow *flow, int cell, char label[32]);
/* Supply either pad buttons or a single touch edge. Use -1 for no touch. */
void quickPanelStep(QuickPanel *panel, MenusFlow *flow, unsigned buttons, int x, int y);

#endif
