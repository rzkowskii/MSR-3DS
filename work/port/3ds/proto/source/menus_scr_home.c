/* Retail screen 11, Home (builder 0x8c058920). The page's eight buttons are MenusHomeItem in order.
 * The flow's gates choose the enabled look. The original's X - INFO page is not ported, so that
 * hint is not shown. The builder adds SAVE GAME only while _DAT_8c1857ac == -1 (a profile bound to no
 * file); with a loaded or saved profile the page has seven buttons: the pack's "home_saved" page, whose
 * buttons are the flow's items without MENUS_HOME_SAVE. */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_HOME && menusHomeSaveShown(f); }
static bool matchesSaved(const MenusFlow *f) { return f->state == MENUS_HOME && !menusHomeSaveShown(f); }
static bool enabled(const MenusFlow *f, int button) { return menusHomeEnabled(f, (MenusHomeItem)button); }
static int savedItem(const MenusFlow *f, int button) { (void)f; return button >= MENUS_HOME_SAVE ? button + 1 : button; }
static int savedFocus(const MenusFlow *f) { return f->cursor > MENUS_HOME_SAVE ? f->cursor - 1 : f->cursor; }

const MenusFeScreen menusScrHome = {.page = "home", .matches = matches, .enabled = enabled,
                                    .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrHomeSaved = {.page = "home_saved", .matches = matchesSaved, .enabled = enabled,
                                         .item = savedItem, .focus = savedFocus, .hints = FE_HINT_A | FE_HINT_MOVE};
