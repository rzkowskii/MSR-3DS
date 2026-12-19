/* Retail screen 25, Options (builder 0x8c0585b8): SETTINGS, RECORDS, DEMOS, CD/RADIO PLAYER, CHEATS, BACK
 * in the flow's order. CD/RADIO PLAYER needs a radio pack. DEMOS and CHEATS are greyed while the
 * pack has no demos or no cheat is earned, as the port menu dims them. The port's Controls page is
 * opened by X and has no button here. */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_OPTIONS; }
static bool enabled(const MenusFlow *f, int item)
{
	int cheats[MENUS_MAX_CHEATS];
	switch (item) {
	case MENUS_OPT_RADIO: return f->stereoAvailable;
	case MENUS_OPT_DEMOS: return f->pack && f->pack->demoCount;
	case MENUS_OPT_CHEATS: return menusCheatList(f, cheats) > 0;
	default: return true;
	}
}

const MenusFeScreen menusScrOptions = {.page = "options", .matches = matches, .enabled = enabled,
                                       .hints = FE_HINT_A | FE_HINT_B | FE_HINT_MOVE};
