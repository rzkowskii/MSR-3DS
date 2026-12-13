#include "menus_fe_pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_HEADER 24
#define UI_PAGE 52
#define UI_BUTTON 12
#define UI_HINT 12
#define UI_OP 50
#define UI_GLOBAL (12 + 4 * 8 + 12 + 3 * 32 + 16 + 17 * 32 + 3 * 4)

/* A bounded little-endian reader; running off the end sets `bad` and reads zero. */
typedef struct { const uint8_t *p, *end; bool bad; } Reader;

static uint32_t take(Reader *r, unsigned n)
{
	uint32_t v = 0;
	if ((size_t)(r->end - r->p) < n) { r->bad = true; r->p = r->end; return 0; }
	for (unsigned i = 0; i < n; i++) v |= (uint32_t)r->p[i] << (8 * i);
	r->p += n;
	return v;
}
static int u8r(Reader *r) { return (int)take(r, 1); }
static int u16r(Reader *r) { return (int)take(r, 2); }
static int s8r(Reader *r) { return (int8_t)take(r, 1); }
static int s16r(Reader *r) { return (int16_t)take(r, 2); }
static float f32r(Reader *r)
{
	const uint32_t v = take(r, 4);
	float f;
	memcpy(&f, &v, sizeof f);
	return f;
}
static const char *strr(Reader *r, const char *strings, size_t size)
{
	const uint32_t at = take(r, 4);
	if (at >= size) { r->bad = true; return ""; }
	return strings + at;
}

static uint32_t crc32of(const uint8_t *d, size_t n)
{
	uint32_t table[16], c = 0xffffffffu;
	for (uint32_t i = 0; i < 16; i++) {
		uint32_t v = i;
		for (int b = 0; b < 4; b++) v = (v & 1) ? (v >> 1) ^ 0xedb88320u : v >> 1;
		table[i] = v;
	}
	for (size_t i = 0; i < n; i++) {
		c ^= d[i];
		c = (c >> 4) ^ table[c & 15];
		c = (c >> 4) ^ table[c & 15];
	}
	return ~c;
}

void fePackFree(FePack *p)
{
	free(p->pages);
	free(p->ops);
	free(p->buttons);
	free(p->hints);
	free(p->strings);
	memset(p, 0, sizeof *p);
}

const FePage *fePackPage(const FePack *p, const char *name)
{
	for (int i = 0; i < p->pageCount; i++)
		if (!strcmp(p->pages[i].name, name)) return &p->pages[i];
	return NULL;
}

static void globalBlock(Reader *r, FeGlobal *g, const char *s, size_t n)
{
	g->pressPeriod = u16r(r); g->pressOn = u16r(r);
	g->legalX = s16r(r); g->legalY = s16r(r); g->legalFont = u16r(r); u16r(r);
	for (int i = 0; i < 4; i++) { g->legalText[i] = strr(r, s, n); g->legalAt[i] = f32r(r); }
	g->hintGap = u16r(r); g->slideFrom = s16r(r); g->slideStep = s16r(r); g->slideStagger = s16r(r);
	g->helpDelay = u16r(r); g->helpFade = u16r(r);
	for (int i = 0; i < 3; i++) {
		g->city[i].gmt = s16r(r); g->city[i].dayA = s16r(r); g->city[i].dayB = s16r(r); u16r(r);
		g->city[i].dawnA = f32r(r); g->city[i].duskA = f32r(r);
		g->city[i].dawnB = f32r(r); g->city[i].duskB = f32r(r);
		g->city[i].name[0] = strr(r, s, n); g->city[i].name[1] = strr(r, s, n);
	}
	for (int i = 0; i < 3; i++) g->dialX[i] = s16r(r);
	g->dialY = s16r(r); g->nameY[0] = s16r(r); g->nameY[1] = s16r(r);
	g->nameFont = u16r(r); g->dialSprite = u16r(r);
	for (int i = 0; i < 2; i++) for (int k = 0; k < 8; k++) g->hands[i][k] = f32r(r);
	for (int i = 0; i < 3; i++) for (int k = 0; k < 8; k++) g->bigHands[i][k] = f32r(r);
	for (int i = 0; i < 12; i++) for (int k = 0; k < 8; k++) g->bigTicks[i][k] = f32r(r);
	for (int i = 0; i < 3; i++) g->nameDefault[i] = strr(r, s, n);
}

static const char *parseUi(FePack *p, const uint8_t *ui, size_t size)
{
	if (size < UI_HEADER + UI_GLOBAL || memcmp(ui, "MSUI", 4)) return "fe_ui.bin is not a frontend list";
	Reader h = {ui + 4, ui + UI_HEADER, false};
	if (u16r(&h) != 2) return "fe_ui.bin has another version: rebuild with tools/fe_pack.py";
	const int pages = u16r(&h), buttons = u16r(&h), hints = u16r(&h);
	const uint32_t ops = take(&h, 4), strBytes = take(&h, 4), crc = take(&h, 4);
	if (!pages || pages > 256 || ops > 20000 || strBytes < 1 || strBytes > 1u << 20 ||
	    size != UI_HEADER + UI_GLOBAL + (size_t)pages * UI_PAGE + (size_t)buttons * UI_BUTTON +
	            (size_t)hints * UI_HINT + (size_t)ops * UI_OP + strBytes)
		return "fe_ui.bin has the wrong size";
	if (crc != crc32of(ui + UI_HEADER, size - UI_HEADER)) return "fe_ui.bin is damaged (CRC)";
	p->pages = calloc((size_t)pages, sizeof *p->pages);
	p->ops = calloc(ops ? ops : 1, sizeof *p->ops);
	p->buttons = calloc(buttons ? (size_t)buttons : 1, sizeof *p->buttons);
	p->hints = calloc(hints ? (size_t)hints : 1, sizeof *p->hints);
	p->strings = malloc(strBytes);
	if (!p->pages || !p->ops || !p->buttons || !p->hints || !p->strings) return "out of memory for the frontend lists";
	p->pageCount = pages;
	memcpy(p->strings, ui + size - strBytes, strBytes);
	if (p->strings[strBytes - 1]) return "fe_ui.bin string table is not terminated";

	Reader r = {ui + UI_HEADER, ui + size - strBytes, false};
	globalBlock(&r, &p->global, p->strings, strBytes);
	if (p->global.legalFont >= FE_FONTS || p->global.nameFont >= FE_FONTS || p->global.dialSprite >= FE_SPRITES ||
	    p->global.pressPeriod <= 0 || p->global.slideStep <= 0 || p->global.helpFade <= 0)
		return "fe_ui.bin global values are out of range";
	for (int i = 0; i < pages; i++) {
		FePage *g = &p->pages[i];
		if ((size_t)(r.end - r.p) < UI_PAGE) return "fe_ui.bin page table is cut short";
		memcpy(g->name, r.p, 23);
		r.p += 24;
		const uint32_t firstOp = take(&r, 4);
		g->opCount = u16r(&r);
		const int firstButton = u16r(&r), firstHint = u16r(&r);
		g->buttonCount = u8r(&r); g->hintCount = u8r(&r);
		g->clocks = s8r(&r); g->bigClock = s8r(&r);
		g->backdrop = s16r(&r); g->bottomDx = s16r(&r); g->bottomDy = s16r(&r);
		g->focus = u16r(&r);
		g->backdropRgba = take(&r, 4);
		g->bottomScale = u16r(&r);
		if (g->bottomScale < 250 || g->bottomScale > 1000) return "fe_ui.bin page scale is out of range";
		if (firstOp + (uint32_t)g->opCount > ops || firstButton + g->buttonCount > buttons ||
		    firstHint + g->hintCount > hints || g->backdrop >= FE_BACKDROPS)
			return "fe_ui.bin page ranges are out of range";
		g->ops = p->ops + firstOp;
		g->buttons = p->buttons + firstButton;
		g->hints = p->hints + firstHint;
	}
	for (int i = 0; i < buttons; i++) {
		FeButton *b = &p->buttons[i];
		b->x = (int16_t)s16r(&r); b->y = (int16_t)s16r(&r); b->tx = (int16_t)s16r(&r);
		b->ty = (int16_t)s16r(&r); b->tw = (int16_t)s16r(&r); b->th = (int16_t)s16r(&r);
	}
	for (int i = 0; i < hints; i++) {
		FeHint *k = &p->hints[i];
		k->sprite = (uint16_t)u16r(&r); k->ticks = (uint16_t)u16r(&r);
		k->text = strr(&r, p->strings, strBytes);
		k->focus = (uint16_t)u16r(&r); u16r(&r);
		if (k->sprite >= FE_SPRITES) return "fe_ui.bin hint sprite is out of range";
	}
	for (uint32_t i = 0; i < ops; i++) {
		FeOp *o = &p->ops[i];
		o->type = (uint8_t)u8r(&r); o->flags = (uint8_t)u8r(&r); o->font = (uint8_t)u8r(&r);
		o->anchor = (uint8_t)u8r(&r); o->role = (uint8_t)u8r(&r); o->button = (uint8_t)u8r(&r);
		o->state = (uint8_t)u8r(&r); o->stretch = (uint8_t)u8r(&r);
		o->id = (uint16_t)u16r(&r);
		o->x = (int16_t)s16r(&r); o->y = (int16_t)s16r(&r); o->w = (int16_t)s16r(&r); o->h = (int16_t)s16r(&r);
		o->rgba = take(&r, 4);
		take(&r, 4);   /* depth: the packer already sorted by it */
		o->sdx = (int8_t)s8r(&r); o->sdy = (int8_t)s8r(&r); o->salpha = (uint8_t)u8r(&r); o->cond = (uint8_t)u8r(&r);
		for (int k = 0; k < 8; k++) o->st[k] = (int16_t)s16r(&r);
		o->text = strr(&r, p->strings, strBytes);
		if (o->type < FE_OP_TEXT || o->type > FE_OP_QUAD || o->font >= FE_FONTS || o->role > FE_ROLE_BOX ||
		    o->cond >= 32 || (o->role == FE_ROLE_BOX && (o->st[1] < 0 || o->st[1] >= FE_FONTS)) ||
		    (o->type == FE_OP_SPRITE && o->id >= FE_SPRITES))
			return "fe_ui.bin draw op is out of range";
	}
	return r.bad ? "fe_ui.bin is cut short" : NULL;
}

static const char *parseArt(FePack *p, const char *art, size_t size)
{
	if (size < 12 || memcmp(art, "MSRFEART 1\n", 11)) return "fe_art.txt is not a version 1 art index";
	int sprites = 0, backdrops = 0;
	for (size_t at = 0; at < size;) {
		const char *nl = memchr(art + at, '\n', size - at);
		const size_t n = nl ? (size_t)(nl - art) - at : size - at;
		char line[128];
		if (n >= sizeof line) return "fe_art.txt line is too long";
		memcpy(line, art + at, n);
		line[n] = '\0';
		at += n + 1;
		int id, page, x, y, w, h;
		char name[32];
		if (sscanf(line, "S %d %d %d %d %d %d", &id, &page, &x, &y, &w, &h) == 6) {
			if (id < 0 || id >= FE_SPRITES || page < 0 || page >= FE_PAGES_TEX || x < 0 || y < 0 || w <= 0 || h <= 0)
				return "fe_art.txt sprite is out of range";
			p->sprites[id] = (FeSprite){(uint8_t)page, (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h};
			sprites++;
		} else if (sscanf(line, "B %d %31s", &id, name) == 2) {
			if (id < 0 || id >= FE_BACKDROPS) return "fe_art.txt backdrop is out of range";
			snprintf(p->backdrop[id], sizeof p->backdrop[id], "%s", name);
			backdrops++;
		}
	}
	return sprites == FE_SPRITES && backdrops == FE_BACKDROPS ? NULL : "fe_art.txt is incomplete";
}

const char *fePackParse(FePack *p, const uint8_t *ui, size_t uiSize, const char *art, size_t artSize,
                        const uint8_t *fonts, size_t fontSize)
{
	memset(p, 0, sizeof *p);
	const char *error = NULL;
	if (fontSize != 8 + (size_t)FE_FONTS * MSR_FONT_RECORD + 4 || memcmp(fonts, "HUDF", 4) || fonts[4] != FE_FONTS)
		error = "fe_fonts.bin is not the eight frontend fonts";
	for (int i = 0; !error && i < FE_FONTS; i++)
		if (msr_font_parse(&p->fonts[i], fonts + 8 + (size_t)i * MSR_FONT_RECORD)) error = "fe_fonts.bin font is damaged";
	if (!error) error = parseArt(p, art, artSize);
	if (!error) error = parseUi(p, ui, uiSize);
	if (error) fePackFree(p);
	return error;
}
