#ifndef MSR_MENUS_FE_H
#define MSR_MENUS_FE_H
/* The original frontend on the 3DS: loads the frontend pack, finds the screen module of the menu
 * state and draws its original page on both screens. 3DS only. menus_flow.c stays the only source
 * of gates and transitions; a screen module only says how a state looks.
 *
 * Adding a screen:
 *   1. add its page to PAGES in tools/fe_pack.py,
 *   2. write menus_scr_<name>.c with one `const MenusFeScreen`,
 *   3. add its line to menus_fe_screens.h. */
#include <stdbool.h>
#include <stdint.h>
#include "menus_flow.h"

/* Hint icons (sprites 58..65) a screen's actions exist for. */
enum { FE_HINT_UP = 1, FE_HINT_DOWN = 2, FE_HINT_LEFT = 4, FE_HINT_RIGHT = 8,
       FE_HINT_A = 16, FE_HINT_B = 32, FE_HINT_X = 64, FE_HINT_Y = 128,
       FE_HINT_MOVE = FE_HINT_UP | FE_HINT_DOWN | FE_HINT_LEFT | FE_HINT_RIGHT };

typedef struct {
	const char *page;                                  /* page id in the pack */
	bool (*matches)(const MenusFlow *flow);
	bool (*enabled)(const MenusFlow *flow, int button);/* NULL: every button is enabled */
	int (*focus)(const MenusFlow *flow);               /* page button under the cursor; NULL: flow->cursor */
	int (*item)(const MenusFlow *flow, int button);    /* flow item of a page button; NULL: the same */
	bool fixed;                                        /* one undrawn button: arrows do nothing, a tap is A */
	bool sideways;                                     /* the original moves left and right here */
	uint32_t hints;
	uint32_t (*conds)(const MenusFlow *flow);          /* FE_COND_* bits; NULL: none */
	void (*values)(const MenusFlow *flow, const char *value[128]);   /* live strings; NULL: none */
	const char *(*under)(const MenusFlow *flow);       /* a message box: the page id it lies over */
	bool tapPresses;                                   /* one tap focuses and presses (the keyboard) */
} MenusFeScreen;

#ifdef __3DS__
#include <3ds.h>
#include <citro3d.h>

/* Needs Citro3D and citro2d up (dash3dsOpen). false: the pack has no frontend files or they are
 * unusable; the reason is logged and the port's own menus stay. */
bool menusFeOpen(const char *root);
/* Frees every frontend texture and list. Must run before a race loads. */
void menusFeClose(void);
bool menusFeReady(void);
/* The original's default first name, nickname and last name (0..2), or "". */
const char *menusFeNameDefault(int which);
/* True when the current state has an original screen. */
bool menusFeCovers(const MenusFlow *flow);
/* Pad input for this state (sideways screens turn left/right into the flow's up/down). */
unsigned menusFeButtons(const MenusFlow *flow, unsigned pressed);
/* A tap on the bottom screen: focus the button under it, or confirm the focused one. */
MenusAction menusFeTouch(MenusFlow *flow, int x, int y);
/* Draws both screens inside C3D_FrameBegin/End, one tick later than the last call. notice: a port
 * message (why something cannot be done); status: the port's own state line where the original page
 * has none to give it (Home: Kudos and Chapter). Both are drawn as port lines; either may be NULL.
 * Returns true when the frame was drawn; false when the page's art is still being read (or the page is not an original
 * one): nothing was drawn and the screens keep the last picture. */
bool menusFeDraw(const MenusFlow *flow, C3D_RenderTarget *top, C3D_RenderTarget *bottom, const char *notice,
                 const char *status);
#endif
#endif
