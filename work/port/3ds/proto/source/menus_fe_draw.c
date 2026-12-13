#include "menus_fe_draw.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define HINT_ICON_FIRST 58
#define HINT_ICON_LAST 65
#define PI_F 3.14159265f

/* canvas -> screen: x' = ox + x * s, y' = oy + y * s */
typedef struct { float ox, oy, s; } Xf;

static Xf topXf(int anchor)
{
	return (Xf){anchor == FE_ANCHOR_LEFT ? 0.0f : anchor == FE_ANCHOR_RIGHT ? 80.0f : 40.0f, 0.0f, 0.5f};
}

static Xf placeTop(const FeFrame *f, int anchor)
{
	return f->canvas ? (Xf){0.0f, 0.0f, 1.0f} : topXf(anchor);
}

static uint32_t withAlpha(uint32_t rgb, float alpha)
{
	const int a = alpha <= 0 ? 0 : alpha >= 1 ? 255 : (int)(alpha * 255.0f + 0.5f);
	return rgb << 8 | (uint32_t)a;
}

/* A linear glyph mapper (0x8c061032): vertices move from rect src to rect dst. */
typedef struct { bool on; float sx, sy, sw, sh, dx, dy, dw, dh; } Map;

typedef struct {
	const FeGfx *g;
	int screen;
	Xf xf;
	Map map;
	float alpha, shadowAlpha;
} Glyphs;

static void emitGlyph(void *ctx, const MsrQuad *q)
{
	Glyphs *e = ctx;
	float x0 = (float)q->x, y0 = (float)q->y, x1 = x0 + (float)q->w, y1 = y0 + (float)q->h;
	if (e->map.on && e->map.sw && e->map.sh) {
		const float kx = e->map.dw / e->map.sw, ky = e->map.dh / e->map.sh;
		x0 = e->map.dx + (x0 - e->map.sx) * kx; x1 = e->map.dx + (x1 - e->map.sx) * kx;
		y0 = e->map.dy + (y0 - e->map.sy) * ky; y1 = e->map.dy + (y1 - e->map.sy) * ky;
	}
	const float x = e->xf.ox + x0 * e->xf.s, w = (x1 - x0) * e->xf.s, h = (y1 - y0) * e->xf.s;
	const float y = e->xf.oy + (h < 0 ? y1 : y0) * e->xf.s;
	if (w <= 0 || h == 0) return;
	e->g->image(e->g->ctx, e->screen, q->page, q->u, q->v, q->w, q->h, x, y, w, h,
	            withAlpha(q->rgb, q->shadow ? e->shadowAlpha : e->alpha));
}

typedef struct {
	int font, align, sdx, sdy;
	bool shadow;
	uint32_t rgb;
	float alpha, shadowAlpha;
} TextStyle;

static void drawText(const FePack *p, const FeGfx *g, int screen, Xf xf, const Map *map, int x, int y,
                     const char *s, const TextStyle *st)
{
	const MsrFont *f = &p->fonts[st->font];
	Glyphs e = {g, screen, xf, map ? *map : (Map){0}, st->alpha, st->shadowAlpha};
	MsrStyle style = {st->rgb, st->shadow, st->sdx, st->sdy, st->shadowAlpha};
	const int left = msr_font_align_x(f, x, s, (MsrAlign)st->align);
	msr_font_draw(f, left, y, s, &style, emitGlyph, &e);
}

static void report(const FeGfx *g, int screen, Xf xf, int x, int y, const char *s)
{
	if (g->text && *s) g->text(g->ctx, screen, xf.ox + (float)x * xf.s, xf.oy + (float)y * xf.s, s);
}

static void drawSprite(const FePack *p, const FeGfx *g, int screen, Xf xf, int id, int x, int y, int w, int h,
                       uint32_t rgba)
{
	if (id < 0 || id >= FE_SPRITES) return;
	const FeSprite *s = &p->sprites[id];
	if (!s->w) return;
	g->image(g->ctx, screen, s->page, s->x, s->y, s->w, s->h, xf.ox + (float)x * xf.s, xf.oy + (float)y * xf.s,
	         (float)(w ? w : s->w) * xf.s, (float)(h ? h : s->h) * xf.s, rgba);
}

/* FUN_8c02fc08, the generator behind the focus highlight. */
static int msrRand(uint32_t *state)
{
	*state = *state * 0x41c64e6du + 12345u;
	return (int)((*state >> 16) & 0x7fff);
}

/* Item k starts moving on tick 6k+1 from x 640 and moves 48 a tick (measured on the original). */
static int slideOffset(const FeGlobal *gl, int button, int targetX, unsigned tick)
{
	const int start = gl->slideStagger * button;
	const int moved = (int)tick > start ? ((int)tick - start) * gl->slideStep : 0;
	const int left = gl->slideFrom - targetX - moved;
	return left > 0 ? left : 0;
}

typedef struct { Map last; } Stretch;

/* The packed string with its tokens filled in. false: a value is not there, draw nothing. */
static bool expand(const FeFrame *f, const char *s, char *out, size_t size)
{
	size_t n = 0;
	for (; *s && n + 1 < size; s++) {
		if (*s != FE_TOKEN || !s[1]) { out[n++] = *s; continue; }
		const char *v = f->value[*++s & 127];
		if (!v || !*v) return false;
		while (*v && n + 1 < size) out[n++] = *v++;
	}
	out[n] = '\0';
	return true;
}

static void drawOp(const FePack *p, const FeFrame *f, const FeGfx *g, int screen, const FeOp *o, Xf xf,
                   Stretch *stretch)
{
	float alpha = (float)(o->rgba & 255) / 255.0f, shadow = (float)o->salpha / 255.0f;
	const uint32_t rgb = o->rgba >> 8;
	int x = o->x, y = o->y, w = o->w;
	char line[128];
	const char *text = o->text;
	if (o->type == FE_OP_TEXT && strchr(text, FE_TOKEN)) {
		if (!expand(f, text, line, sizeof line)) return;
		text = line;
	}
	if (o->role == FE_ROLE_KUDOS) {   /* the original centres the K and the number together */
		const char *v = f->value['K'];
		const int font = o->type == FE_OP_TEXT ? o->font : 6;
		if (!v) return;
		x += o->st[0] - (38 + msr_font_measure(&p->fonts[font], v)) / 2;
	} else if (o->role == FE_ROLE_BOX) {   /* the box grows when the live line is wider than st[0] */
		if (!expand(f, o->text, line, sizeof line)) return;
		const int over = msr_font_measure(&p->fonts[o->st[1]], line) - o->st[0];
		const int grow = over > 0 ? over / 2 : 0;
		if (x < 320 && x + w > 320) { x -= grow; w += 2 * grow; }
		else x += x < 320 ? -grow : grow;
	}
	bool sliding = false;
	if (o->role == FE_ROLE_ITEM) {
		const int off = slideOffset(&p->global, o->button, o->x, f->tick);
		sliding = off != 0;
		/* The original's coloured trail while an item slides is not ported: only its opaque pass is drawn. */
		if (sliding && (o->state & FE_STATE_FOCUSED) && (o->rgba & 255) != 255) return;
		x += off;
	} else if (o->role == FE_ROLE_HELP) {
		const float fade = ((float)f->tick - (float)p->global.helpDelay) / (float)p->global.helpFade;
		const float k = fade <= 0 ? 0 : fade >= 1 ? 1 : fade;
		if (k <= 0) return;
		alpha *= k;
		shadow *= k;
	}
	if (o->type == FE_OP_QUAD) {
		g->rect(g->ctx, screen, xf.ox + (float)x * xf.s, xf.oy + (float)y * xf.s, (float)w * xf.s,
		        (float)o->h * xf.s, withAlpha(rgb, alpha));
		return;
	}
	if (o->type == FE_OP_SPRITE) {
		drawSprite(p, g, screen, xf, o->id, x, y, o->w, o->h, withAlpha(rgb, alpha));
		return;
	}
	const MsrFont *font = &p->fonts[o->font];
	Map map = {0};
	if (!sliding && o->stretch == FE_STRETCH_RAND && o->st[0] > 0 && o->st[2] > 0) {
		/* 0x8c061430: a new rectangle around the string every frame */
		const int w = msr_font_measure(font, text), h = font->height;
		const int left = msr_font_align_x(font, x, text, (MsrAlign)(o->flags & FE_FLAG_ALIGN));
		const int r1 = msrRand(f->rand), r2 = msrRand(f->rand);
		const int rx = r1 % o->st[0] + o->st[1], ry = r2 % o->st[2] + o->st[3];
		map = (Map){true, (float)left, (float)y, (float)w, (float)h, (float)(left - rx / 2), (float)(y - ry / 2),
		            (float)(w + rx), (float)(h + ry)};
		stretch->last = map;
	} else if (!sliding && o->stretch == FE_STRETCH_REUSE) {
		map = stretch->last;
	} else if (!sliding && o->stretch == FE_STRETCH_RECT) {
		map = (Map){true, o->st[0] * 0.5f, o->st[1] * 0.5f, o->st[2] * 0.5f, o->st[3] * 0.5f,
		            o->st[4] * 0.5f, o->st[5] * 0.5f, o->st[6] * 0.5f, o->st[7] * 0.5f};
	}
	const TextStyle st = {o->font, o->flags & FE_FLAG_ALIGN, o->sdx, o->sdy, (o->flags & FE_FLAG_SHADOW) != 0,
	                      rgb, alpha, shadow};
	drawText(p, g, screen, xf, &map, x, y, text, &st);
	if (o->role != FE_ROLE_ITEM && o->role != FE_ROLE_CELL && o->role != FE_ROLE_HELP && text == line)
		report(g, screen, xf, x, y, text);
}

/* 0x8c0bfe28: the typed name centred over its dashes; a dash is 20 apart, the next one is marked. */
static void drawEntry(const FePack *p, const FeFrame *f, const FeGfx *g, int screen, const FeOp *o, Xf xf)
{
	const char *name = f->value['E'] ? f->value['E'] : "";
	const FeOp *words = NULL;
	for (int i = 0; i < f->page->opCount; i++)
		if (f->page->ops[i].role == FE_ROLE_ENTRY_TEXT) words = &f->page->ops[i];
	if (!words) return;
	const int len = (int)strlen(name), max = words->st[0], width = msr_font_measure(&p->fonts[words->font], name);
	const int start = 320 - (width + (max - len) * 20) / 2;
	const uint32_t rgba = withAlpha(o->rgba >> 8, (float)(o->rgba & 255) / 255.0f);
	if (o->role == FE_ROLE_ENTRY_TEXT) {
		const TextStyle st = {o->font, MSR_ALIGN_LEFT, o->sdx, o->sdy, (o->flags & FE_FLAG_SHADOW) != 0, o->rgba >> 8,
		                      (float)(o->rgba & 255) / 255.0f, (float)o->salpha / 255.0f};
		drawText(p, g, screen, xf, NULL, start, o->y, name, &st);
		report(g, screen, xf, start, o->y, name);
		return;
	}
	if (o->role == FE_ROLE_ENTRY_CURSOR) {
		if (len < max)
			g->rect(g->ctx, screen, xf.ox + (float)(start + width + 2) * xf.s, xf.oy + (float)o->y * xf.s,
			        (float)o->w * xf.s, (float)o->h * xf.s, rgba);
		return;
	}
	/* under the typed part one line; under an empty name it runs backwards, as the original draws it */
	int x = start + 2, w = width - 3;
	if (w < 0) { x += w; w = -w; }
	g->rect(g->ctx, screen, xf.ox + (float)x * xf.s, xf.oy + (float)o->y * xf.s, (float)w * xf.s, (float)o->h * xf.s, rgba);
	for (int i = len; i < max; i++)
		g->rect(g->ctx, screen, xf.ox + (float)(start + width + 2 + 20 * (i - len)) * xf.s, xf.oy + (float)o->y * xf.s,
		        (float)o->w * xf.s, (float)o->h * xf.s, rgba);
}

/* An item is drawn several times for its highlight: report it once, by its opaque white or only pass. */
static bool reportable(const FeOp *o)
{
	return o->type == FE_OP_TEXT && o->role != FE_ROLE_HINT_TEXT && o->role != FE_ROLE_HINT_ICON &&
	       o->role != FE_ROLE_ENTRY_TEXT && o->role != FE_ROLE_KUDOS && !strchr(o->text, FE_TOKEN) &&
	       (o->rgba & 255) > 60 && (o->rgba >> 8) != 0 &&
	       !(o->stretch == FE_STRETCH_RAND && (o->rgba & 255) != 255);
}

static bool active(const FeFrame *f, const FeOp *o)
{
	if (o->cond && !(f->conds >> o->cond & 1)) return false;
	if (o->button == FE_NONE) return true;
	if (o->role != FE_ROLE_ITEM && o->role != FE_ROLE_CELL && o->role != FE_ROLE_HELP)
		return o->button == f->focus;   /* part of the page that only this focus shows */
	const bool focused = o->button == f->focus, enabled = o->button >= 32 || (f->enabled >> o->button & 1) != 0;
	return focused == ((o->state & FE_STATE_FOCUSED) != 0) && enabled == ((o->state & FE_STATE_ENABLED) != 0);
}

static void rotated(const float base[8], float degrees, float cx, float cy, Xf xf, float out[8])
{
	const float a = degrees * PI_F / 180.0f, c = cosf(a), s = sinf(a);
	for (int i = 0; i < 4; i++) {
		const float x = base[2 * i], y = base[2 * i + 1];
		out[2 * i] = xf.ox + (cx + x * c - y * s) * xf.s;
		out[2 * i + 1] = xf.oy + (cy + x * s + y * c) * xf.s;
	}
}

/* 0x8c01b344: the large clock behind the page, grey 0x606060. Its vertex alpha is 0, yet it is on
 * screen; 0.3 under the 0.4 picture gives the captures' grey (measured on r05/h, not read). */
#define BIG_CLOCK_RGBA 0x6060604du
static void drawBigClock(const FePack *p, const FeFrame *f, const FeGfx *g, int screen, Xf xf)
{
	const FeGlobal *gl = &p->global;
	const int h = f->now.hour % 12, m = f->now.minute, s = f->now.second;
	const float angle[3] = {(float)(m * 60 + s) * 0.1f, (float)(((h * 60 + m) * 60 + s) / 12) * 0.1f, (float)s * 6.0f};
	float xy[8];
	for (int i = 0; i < 12; i++) {
		rotated(gl->bigTicks[i], 0.0f, 320, 240, xf, xy);
		g->quad(g->ctx, screen, xy, BIG_CLOCK_RGBA);
	}
	for (int i = 0; i < 3; i++) {
		rotated(gl->bigHands[i], angle[i], 320, 240, xf, xy);
		g->quad(g->ctx, screen, xy, BIG_CLOCK_RGBA);
	}
}

/* 0x8c057238: San Francisco, London and Tokyo; dimmed while it is night there (0x8c04619c). */
static void drawCityClocks(const FePack *p, const FeFrame *f, const FeGfx *g, int screen)
{
	const FeGlobal *gl = &p->global;
	const Xf xf = placeTop(f, FE_ANCHOR_RIGHT);
	for (int i = 0; i < 3; i++) {
		const int hour = (f->now.hour + gl->city[i].gmt - f->homeGmt + 48) % 24;
		const CityDaylightRecord rec = {.gmt = gl->city[i].gmt, .dayA = gl->city[i].dayA, .dawnA = gl->city[i].dawnA,
		                                .duskA = gl->city[i].duskA, .dayB = gl->city[i].dayB,
		                                .dawnB = gl->city[i].dawnB, .duskB = gl->city[i].duskB};
		int32_t dawn, dusk, keys[CITYTIME_KEYS];
		citytimeDaylight(&rec, f->now.month, f->now.day, &dawn, &dusk, keys);
		const bool night = citytimeIsNight(keys, hour, f->now.minute, f->now.second) != 0;
		const uint32_t dial = night ? 0x888888u : 0xe0e0e0u;
		const int cx = gl->dialX[i], cy = gl->dialY;
		const FeSprite *d = &p->sprites[gl->dialSprite];
		drawSprite(p, g, screen, xf, gl->dialSprite, cx - d->w / 2, cy - d->h / 2, 0, 0, dial << 8 | 255u);
		const float angle[2] = {(float)(f->now.minute * 60) * 0.1f,
		                        (float)(((hour % 12 * 60 + f->now.minute) * 60) / 12) * 0.1f};
		for (int k = 0; k < 2; k++) {
			float xy[8], base[8];
			/* about 1.4 and 1.9 pixels wide in the original; at half size they would break up, so
			 * they keep that width in screen pixels */
			for (int j = 0; j < 8; j++) base[j] = (j & 1) ? gl->hands[k][j] : gl->hands[k][j] / xf.s;
			rotated(base, angle[k], (float)cx, (float)cy, xf, xy);
			g->quad(g->ctx, screen, xy, dial << 8 | 128u);
		}
		const TextStyle st = {gl->nameFont, MSR_ALIGN_CENTRE, 2, 2, true, night ? 0xa0a0a0u : 0xe0e0e0u, 0.5f, 1.0f};
		for (int k = 0; k < 2; k++) {
			drawText(p, g, screen, xf, NULL, cx, gl->nameY[k], gl->city[i].name[k], &st);
			report(g, screen, xf, cx, gl->nameY[k], gl->city[i].name[k]);
		}
	}
}

/* 0x8c05a33c: the four legal lines of the title page, each fading in and out in turn. */
static void drawLegal(const FePack *p, const FeFrame *f, const FeGfx *g, int screen, Xf xf)
{
	const FeGlobal *gl = &p->global;
	const float t = (float)f->tick / 60.0f;
	const char *line = NULL;
	float alpha = 1.0f;
	for (int i = 0; i < 4; i++) {
		const float d = t - gl->legalAt[i];
		if (i == 3 && d >= 1.5f) { line = gl->legalText[i]; alpha = 1.0f; }
		else if (d >= 0.0f && d < 6.0f) { line = gl->legalText[i]; alpha = d < 1.5f ? d / 1.5f : d > 4.5f ? (6.0f - d) / 1.5f : 1.0f; }
	}
	if (!line) return;
	const TextStyle st = {gl->legalFont, MSR_ALIGN_CENTRE, 1, 1, true, 0xc0c0c0u, alpha, alpha * 0.75f};
	drawText(p, g, screen, xf, NULL, gl->legalX, gl->legalY, line, &st);
	if (alpha > 0.5f) report(g, screen, xf, gl->legalX, gl->legalY, line);
}

/* The strip shows one hint at a time and cycles (about 85 ticks on, 36 off); between hints it is
 * gone, box and all (0x8c054a58 returns early). Hints whose action the port does not have are left out. */
static void drawHint(const FePack *p, const FeFrame *f, const FeGfx *g, Xf xf, const FeOp *icon, const FeOp *words,
                     Stretch *stretch)
{
	const FeHint *list[8];
	int n = 0;
	unsigned period = 0;
	for (int i = 0; i < f->page->hintCount && n < 8; i++) {
		const FeHint *h = &f->page->hints[i];
		if (h->focus != f->focus && h->focus != 0xffff) continue;
		if (h->sprite >= HINT_ICON_FIRST && h->sprite <= HINT_ICON_LAST &&
		    !(f->hintMask >> (h->sprite - HINT_ICON_FIRST) & 1)) continue;
		list[n++] = h;
		period += h->ticks + (unsigned)p->global.hintGap;
	}
	if (!period) return;
	unsigned t = f->tick % period;
	for (int i = 0; i < n; i++) {
		if (t < list[i]->ticks) {
			const int screen = f->canvas ? FE_TOP : FE_BOTTOM;
			for (int k = 0; k < f->page->opCount; k++)
				if (f->page->ops[k].role == FE_ROLE_HINT_BOX) drawOp(p, f, g, screen, &f->page->ops[k], xf, stretch);
			if (icon) drawSprite(p, g, screen, xf, list[i]->sprite, icon->x, icon->y, 0, 0, 0xc0c0c0ffu);
			if (words) {
				const TextStyle st = {words->font, MSR_ALIGN_LEFT, words->sdx, words->sdy, true,
				                      words->rgba >> 8, 1.0f, 1.0f};
				drawText(p, g, screen, xf, NULL, words->x, words->y, list[i]->text, &st);
				report(g, screen, xf, words->x, words->y, list[i]->text);
			}
			return;
		}
		t -= list[i]->ticks;
		if (t < (unsigned)p->global.hintGap) return;
		t -= (unsigned)p->global.hintGap;
	}
}

void feFrameFlags(const FePage *page, bool *clocks, bool *bigClock)
{
	if (page->clocks >= 0) *clocks = page->clocks != 0;
	if (page->bigClock >= 0) *bigClock = page->bigClock != 0;
}

void feDrawPage(const FePack *p, const FeFrame *f, const FeGfx *g, int screen)
{
	const FePage *page = f->page;
	const bool pressOn = f->tick >= 59 && f->tick % (unsigned)p->global.pressPeriod < (unsigned)p->global.pressOn;
	Stretch stretch = {{0}};
	const FeOp *icon = NULL, *words = NULL;
	/* The large clock is behind the picture (depth 1000.1 against 1000), which is drawn translucent. */
	if (screen == FE_TOP && f->bigClock) drawBigClock(p, f, g, screen, placeTop(f, FE_ANCHOR_CENTRE));
	if (page->backdrop >= 0) g->backdrop(g->ctx, screen, page->backdrop, page->backdropRgba);
	if (screen == FE_TOP && f->clocks) drawCityClocks(p, f, g, screen);
	const Xf items = {(float)page->bottomDx, (float)page->bottomDy, (float)page->bottomScale / 1000.0f};
	const Xf strip = {-320.0f, -220.0f, 1.0f};
	for (int i = 0; i < page->opCount; i++) {
		const FeOp *o = &page->ops[i];
		if (o->role == FE_ROLE_HINT_ICON) { icon = o; continue; }
		if (o->role == FE_ROLE_HINT_TEXT) { words = o; continue; }
		if (o->role == FE_ROLE_HINT_BOX) continue;   /* drawn with the hint */
		if (!active(f, o)) continue;
		if (o->role == FE_ROLE_PRESS && !pressOn) continue;
		const bool entry = o->role >= FE_ROLE_ENTRY_TEXT && o->role <= FE_ROLE_ENTRY_CURSOR;
		Xf xf;
		if (screen == FE_TOP) {
			xf = placeTop(f, o->anchor);
		} else if (o->role == FE_ROLE_ITEM || o->role == FE_ROLE_CELL || entry) xf = items;
		/* where it sits on the picture, which is an exact half of the original on this screen */
		else if (o->role == FE_ROLE_PRESS) xf = (Xf){-160.0f, -185.0f, 1.0f};
		else continue;
		if (entry) { drawEntry(p, f, g, screen, o, xf); continue; }
		drawOp(p, f, g, screen, o, xf, &stretch);
		if (reportable(o)) report(g, screen, xf, o->x, o->y, o->text);
	}
	if (screen == FE_TOP && page->buttonCount == 0 && !strcmp(page->name, "title")) drawLegal(p, f, g, screen, placeTop(f, FE_ANCHOR_CENTRE));
	if (f->noHint) return;
	if (screen == FE_BOTTOM) drawHint(p, f, g, strip, icon, words, &stretch);
	else if (f->canvas) drawHint(p, f, g, placeTop(f, FE_ANCHOR_LEFT), icon, words, &stretch);
}

int feTouchButton(const FePage *page, int x, int y)
{
	for (int i = 0; i < page->buttonCount; i++) {
		const FeButton *b = &page->buttons[i];
		if (x >= b->tx && x < b->tx + b->tw && y >= b->ty && y < b->ty + b->th) return i;
	}
	return -1;
}
