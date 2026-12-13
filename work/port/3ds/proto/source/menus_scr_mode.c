/* Retail screen 7, game mode select (builder 0x8c05a7bc). MULTI PLAYER has the original's own greyed
 * look: the port has no multiplayer yet (docs/DECISIONS.md D10). */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_MODE; }
static bool enabled(const MenusFlow *f, int button) { (void)f; return button == 0; }

const MenusFeScreen menusScrModeSelect = {.page = "mode_select", .matches = matches, .enabled = enabled,
                                          .hints = FE_HINT_A | FE_HINT_MOVE};
