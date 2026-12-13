#ifndef MSR_MENUS_FE_PACK_H
#define MSR_MENUS_FE_PACK_H
/* The frontend pack of tools/fe_pack.py: the original pages' draw lists (fe_ui.bin), the art index
 * (fe_art.txt) and the original fonts (fe_fonts.bin). Pure C, no platform calls.
 * Formats and rules: qa/integration/tracks/T6-render.md and tools/fe_pack.py. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "font_msr.h"

#define FE_FONTS 8
#define FE_SPRITES 116
#define FE_PAGES_TEX 33
#define FE_BACKDROPS 54
#define FE_PAGES_MAX 64                /* pages in fe_ui.bin */
#define FE_NONE 0xFF

enum { FE_OP_TEXT = 1, FE_OP_SPRITE, FE_OP_QUAD };
enum { FE_ROLE_PAGE, FE_ROLE_ITEM, FE_ROLE_HELP, FE_ROLE_HINT_BOX, FE_ROLE_HINT_ICON, FE_ROLE_HINT_TEXT, FE_ROLE_PRESS,
       FE_ROLE_CELL,          /* a button drawn in place, without the slide */
       FE_ROLE_KUDOS,         /* the file panel's K and number, centred together on st[0] */
       FE_ROLE_ENTRY_TEXT, FE_ROLE_ENTRY_LINE, FE_ROLE_ENTRY_CURSOR,   /* the typed name */
       FE_ROLE_BOX };         /* a message box that grows with its live line: text; it grows past st[0] wide in font st[1] */
/* Conditions an op is drawn under (bits of FeFrame.conds). */
enum { FE_COND_ALWAYS, FE_COND_FILE, FE_COND_NO_FILE };
/* A '\x01' and a letter in a packed string stand for a live value (FeFrame.value[letter]). */
#define FE_TOKEN '\x01'
enum { FE_STRETCH_NONE, FE_STRETCH_RAND, FE_STRETCH_RECT, FE_STRETCH_REUSE };
enum { FE_ANCHOR_LEFT, FE_ANCHOR_CENTRE, FE_ANCHOR_RIGHT };
enum { FE_STATE_FOCUSED = 1, FE_STATE_ENABLED = 2 };
enum { FE_FLAG_ALIGN = 3, FE_FLAG_SHADOW = 4 };

typedef struct {
	uint8_t type, flags, font, anchor, role, button, state, stretch;
	uint16_t id;
	int16_t x, y, w, h;
	uint32_t rgba;           /* 0xRRGGBBAA */
	int8_t sdx, sdy;
	uint8_t salpha, cond;
	int16_t st[8];
	const char *text;
} FeOp;

typedef struct { int16_t x, y, tx, ty, tw, th; } FeButton;   /* canvas anchor; bottom screen touch box */
typedef struct { uint16_t sprite, ticks, focus; const char *text; } FeHint;

typedef struct {
	char name[24];
	const FeOp *ops;
	const FeButton *buttons;
	const FeHint *hints;
	int opCount, buttonCount, hintCount;
	int clocks, bigClock;    /* 1 on, 0 off, -1 as the page before */
	int backdrop;            /* BACK_IMAGE.PAK index, -1 none */
	uint32_t backdropRgba;   /* the vertex colour the original draws it with */
	int bottomDx, bottomDy;  /* canvas to bottom screen for the buttons */
	int focus;               /* the button the original focuses on entry */
	int bottomScale;         /* thousandths; 1000 except for the name keyboard */
} FePage;

typedef struct {
	int pressPeriod, pressOn;
	int legalX, legalY, legalFont;
	const char *legalText[4];
	float legalAt[4];
	int hintGap, slideFrom, slideStep, slideStagger, helpDelay, helpFade;
	struct { int gmt, dayA, dayB; float dawnA, duskA, dawnB, duskB; const char *name[2]; } city[3];
	int dialX[3], dialY, nameY[2], nameFont, dialSprite;
	float hands[2][8];       /* city clock: minute, hour; corners about the centre at 00:00 */
	float bigHands[3][8];    /* background clock: minute, hour, second */
	float bigTicks[12][8];
	const char *nameDefault[3];   /* first, nickname, last: put back by END on an empty field */
} FeGlobal;

typedef struct { uint8_t page; uint16_t x, y, w, h; } FeSprite;

typedef struct {
	FeGlobal global;
	FePage *pages;
	int pageCount;
	FeOp *ops;
	FeButton *buttons;
	FeHint *hints;
	char *strings;
	MsrFont fonts[FE_FONTS];
	FeSprite sprites[FE_SPRITES];
	char backdrop[FE_BACKDROPS][32];   /* bg/<name>.t.msbg and .b.msbg */
} FePack;

/* Parses the three files. NULL on success, else why (a string literal); the pack is left freed. */
const char *fePackParse(FePack *p, const uint8_t *ui, size_t uiSize, const char *art, size_t artSize,
                        const uint8_t *fonts, size_t fontSize);
void fePackFree(FePack *p);
const FePage *fePackPage(const FePack *p, const char *name);

#endif
