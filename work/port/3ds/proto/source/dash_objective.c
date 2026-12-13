#include "dash_objective.h"
#include <stdio.h>
#include <stdlib.h>
static void fmt(int32_t ms, char *o, size_t n)
{
	if (ms < 0) ms = 0;
	snprintf(o, n, "%d:%02d.%03d", (int)(ms / 60000), (int)(ms / 1000 % 60), (int)(ms % 1000));
}
void dashObjectiveText(unsigned mode, int32_t targetMs, int gapValid, int32_t gapMs, char *out, size_t cap)
{
	static const char *const names[9] = {"HOTLAP","TIMED RUN","TIME ATTACK","ONE ON ONE","HEAD TO HEAD",
	    "STREET RACE","CHALLENGE","CHAMPIONSHIP","CAR CHALLENGE"};
	const char *name = mode < 9 ? names[mode] : "EVENT";
	char t[16], g[24] = "";
	fmt(targetMs, t, sizeof t);
	if (gapValid) snprintf(g, sizeof g, " %c%d.%03d", gapMs >= 0 ? '+' : '-', abs(gapMs) / 1000, abs(gapMs) % 1000);
	switch (mode) {
	case 1: snprintf(out, cap, "%s  LIMIT %s", name, t); break;
	case 3: case 4: snprintf(out, cap, "%s  BEAT OPPONENT%s", name, g); break;
	case 5: case 7: snprintf(out, cap, "%s  FINISH FIRST%s", name, g); break;
	default:
		if (targetMs > 0) snprintf(out, cap, "%s  TARGET %s", name, t);
		else snprintf(out, cap, "%s%s", name, mode == 6 ? "  COMPLETE OBJECTIVE" : "");
	}
}
