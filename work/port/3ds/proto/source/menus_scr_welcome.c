/* Retail screen 16, the Street Racing welcome page (builder 0x8c0af918): one button, A continues to the
 * chapter list (0x8c0afcac), B goes back to Home (0x8c058920). The flow's two items are CONTINUE and
 * BACK; the page draws only CONTINUE as its one button. Not compared with a capture: Street Racing was
 * locked in every retail capture of lane 1.4. */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_WELCOME; }
static int focus(const MenusFlow *f) { (void)f; return 0; }

const MenusFeScreen menusScrWelcome = {.page = "welcome", .matches = matches, .focus = focus, .fixed = true,
                                       .hints = FE_HINT_A | FE_HINT_B};
