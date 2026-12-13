/* Retail screen 5, title (builder 0x8c05a5ba). The logo is the disc picture the page draws. A, START
 * or a tap start, as the flow says; the attract timer stays with the flow. */
#include "menus_fe.h"

static bool matches(const MenusFlow *f) { return f->state == MENUS_TITLE; }

const MenusFeScreen menusScrTitle = {.page = "title", .matches = matches};
