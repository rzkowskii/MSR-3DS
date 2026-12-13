/* Retail screen 31, quit (message box built by the Home QUIT button, 0x8c057fe4): Yes and No side by
 * side, No focused first, as the flow also does. */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_CONFIRM && f->confirm == MENUS_CONFIRM_QUIT_GAME; }

const MenusFeScreen menusScrQuit = {.page = "quit_confirm", .matches = matches, .sideways = true,
                                    .hints = FE_HINT_A | FE_HINT_MOVE};
