#include "hud_text.h"
#include <math.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int hud_fontset_load(HudFontSet *fs, const uint8_t *b, size_t len)
{
    memset(fs, 0, sizeof *fs);
    if (len < 12 || memcmp(b, "HUDF", 4)) return -1;
    uint32_t nf = rd32(b + 4); size_t o = 8;
    if (nf == 0 || nf > HUD_MAX_FONTS || o + (size_t)nf * 780 + 4 > len) return -1;
    for (uint32_t i = 0; i < nf; i++, o += 780) {
        const uint8_t *r = b + o; HudFont *f = &fs->fonts[i];
        memcpy(f->map, r, 128); memcpy(f->w, r + 0x80, 128);
        for (int g = 0; g < 128; g++) { f->pos[g] = rd16(r + 0x100 + 2 * g); f->page[g] = rd16(r + 0x200 + 2 * g); }
        f->h = (int)(int16_t)rd16(r + 0x300); f->x0 = rd16(r + 0x304); f->y0 = rd16(r + 0x306);
        f->def_page = (int)rd32(r + 0x308);
        if (f->h <= 0 || f->h > 128) return -1;
    }
    fs->nfonts = (int)nf;
    uint32_t np = rd32(b + o); o += 4;
    if (np > HUD_MAX_PAGES) return -1;
    for (uint32_t i = 0; i < np; i++) {
        if (o + 12 > len) return -1;
        HudPage *p = &fs->pages[i]; p->fmt = (int)rd32(b + o); p->w = (int)rd32(b + o + 4); p->h = (int)rd32(b + o + 8);
        o += 12;
        size_t n = (size_t)p->w * (size_t)p->h * 2;
        if (p->w <= 0 || p->h <= 0 || p->w > 1024 || p->h > 1024 || o + n > len) return -1;
        p->px = b + o; o += n;
    }
    fs->npages = (int)np;
    return 0;
}

/* FUN_8c091190 */
int hud_font_adv(const HudFont *f, int c)
{
    if (c == 0x20) c = 'i';
    if ((c & 0x80) && c < 0xA0) return 0;           /* colour escape: no advance */
    return f->w[f->map[c & 127]];
}

int hud_text_width(const HudFont *f, const char *s)
{
    int w = 0;
    for (; *s; s++) w += hud_font_adv(f, (uint8_t)*s);
    return w;
}

/* twiddled ARGB4444 / RGB565 texel (Morton, y in even bits) -> 0xAARRGGBB */
static uint16_t pvr_word(const HudPage *p, int x, int y)
{
    uint32_t t = 0;
    for (int b = 0; b < 10; b++) t |= (uint32_t)((y >> b) & 1) << (2 * b) | (uint32_t)((x >> b) & 1) << (2 * b + 1);
    if ((size_t)t * 2 + 2 > (size_t)p->w * (size_t)p->h * 2) return 0;
    return rd16(p->px + 2 * t);
}

static uint32_t texel4444(const HudPage *p, int x, int y)
{
    uint16_t v = pvr_word(p, x, y);
    return (uint32_t)((v >> 12) * 17) << 24 | (uint32_t)(((v >> 8) & 15) * 17) << 16 |
           (uint32_t)(((v >> 4) & 15) * 17) << 8 | (uint32_t)((v & 15) * 17);
}

static uint32_t texel565(const HudPage *p, int x, int y)
{
    uint16_t v = pvr_word(p, x, y);
    uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

typedef struct { HudCanvas *cv; const HudFontSet *fs; int clip_on; int cx0, cy0, cx1, cy1; } CanvasCtx;
static CanvasCtx g_cc_store;   /* single-owner convenience: hud_gfx_canvas keeps ctx here (host use only) */

static void blend(const CanvasCtx *c, int x, int y, uint32_t rgb, uint32_t a)
{
    HudCanvas *cv = c->cv;
    if (x < 0 || y < 0 || x >= cv->w || y >= cv->h || !a) return;
    if (c->clip_on && (x < c->cx0 || x >= c->cx1 || y < c->cy0 || y >= c->cy1)) return;
    uint32_t d = cv->px[y * cv->w + x], o = 0xFF000000u;
    for (int sh = 0; sh < 24; sh += 8) {
        uint32_t sc = (rgb >> sh) & 255, dc = (d >> sh) & 255;
        o |= ((sc * a + dc * (255 - a) + 127) / 255) << sh;
    }
    cv->px[y * cv->w + x] = o;
}

/* ---- ARGB canvas backend ---- */
static void cv_glyph(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                     uint32_t rgb, int alpha)
{
    CanvasCtx *c = ctx;
    if (page < 0 || page >= c->fs->npages || c->fs->pages[page].fmt != 2 || dw <= 0.0f || dh <= 0.0f) return;
    const HudPage *pg = &c->fs->pages[page];
    int ix0 = (int)floorf(dx), iy0 = (int)floorf(dy);
    int ix1 = (int)ceilf(dx + dw), iy1 = (int)ceilf(dy + dh);
    for (int y = iy0; y < iy1; y++) for (int x = ix0; x < ix1; x++) {
        float u = ((float)x + 0.5f - dx) * (float)sw / dw;
        float v = ((float)y + 0.5f - dy) * (float)sh / dh;
        if (u < 0.0f || v < 0.0f || u >= (float)sw || v >= (float)sh) continue;
        int tx = sx + (int)u, ty = sy + (int)v;
        if (tx >= pg->w || ty >= pg->h) continue;
        uint32_t t = texel4444(pg, tx, ty);
        uint32_t r = ((t >> 16) & 255) * ((rgb >> 16) & 255) / 255;
        uint32_t g = ((t >> 8) & 255) * ((rgb >> 8) & 255) / 255;
        uint32_t b = (t & 255) * (rgb & 255) / 255;
        uint32_t a = (t >> 24) * (uint32_t)alpha / 255;
        blend(c, x, y, (r << 16) | (g << 8) | b, a);
    }
}
static void cv_sprite(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                      uint32_t rgb, int alpha)
{
    CanvasCtx *c = ctx;
    if (page < 0 || page >= c->fs->npages || dw <= 0.0f || dh <= 0.0f) return;
    const HudPage *pg = &c->fs->pages[page];
    if (pg->fmt != 2 && pg->fmt != 0) return;
    int ix0 = (int)floorf(dx), iy0 = (int)floorf(dy);
    int ix1 = (int)ceilf(dx + dw), iy1 = (int)ceilf(dy + dh);
    for (int y = iy0; y < iy1; y++) for (int x = ix0; x < ix1; x++) {
        float u = ((float)x + 0.5f - dx) * (float)sw / dw;
        float v = ((float)y + 0.5f - dy) * (float)sh / dh;
        if (u < 0.0f || v < 0.0f || u >= (float)sw || v >= (float)sh) continue;
        int tx = sx + (int)u, ty = sy + (int)v;
        if (tx >= pg->w || ty >= pg->h) continue;
        uint32_t t = pg->fmt == 0 ? texel565(pg, tx, ty) : texel4444(pg, tx, ty);
        uint32_t r = ((t >> 16) & 255) * ((rgb >> 16) & 255) / 255, g = ((t >> 8) & 255) * ((rgb >> 8) & 255) / 255,
                 bl = (t & 255) * (rgb & 255) / 255;
        blend(c, x, y, r << 16 | g << 8 | bl, (int)((t >> 24) * (uint32_t)alpha / 255));
    }
}
static void cv_triangle(void *ctx, const float v[6], const uint32_t rgb[3])
{
    CanvasCtx *c = ctx;
    const float area = (v[2] - v[0]) * (v[5] - v[1]) - (v[4] - v[0]) * (v[3] - v[1]);
    if (area == 0.0f) return;
    int x0 = (int)v[0], x1 = x0, y0 = (int)v[1], y1 = y0;
    for (int i = 1; i < 3; i++) {
        int x = (int)v[2 * i], y = (int)v[2 * i + 1];
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        const float px = x + 0.5f, py = y + 0.5f;
        float w[3];
        w[0] = ((v[2] - px) * (v[5] - py) - (v[4] - px) * (v[3] - py)) / area;
        w[1] = ((v[4] - px) * (v[1] - py) - (v[0] - px) * (v[5] - py)) / area;
        w[2] = 1.0f - w[0] - w[1];
        if (w[0] < 0.0f || w[1] < 0.0f || w[2] < 0.0f) continue;
        uint32_t out = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            float channel = 0.0f;
            for (int i = 0; i < 3; i++) channel += w[i] * (float)((rgb[i] >> shift) & 255);
            out |= (uint32_t)(channel + 0.5f) << shift;
        }
        blend(c, x, y, out, 255);
    }
}
static void cv_rect(void *ctx, float dx, float dy, float dw, float dh, uint32_t rgb, int alpha)
{
    CanvasCtx *c = ctx;
    if (dw <= 0.0f || dh <= 0.0f || alpha <= 0) return;
    int ix0 = (int)floorf(dx), iy0 = (int)floorf(dy);
    int ix1 = (int)ceilf(dx + dw), iy1 = (int)ceilf(dy + dh);
    for (int y = iy0; y < iy1; y++) for (int x = ix0; x < ix1; x++) blend(c, x, y, rgb, (uint32_t)alpha);
}
static void cv_clip(void *ctx, int on, float x0, float y0, float x1, float y1)
{
    CanvasCtx *c = ctx;
    c->clip_on = on != 0;
    c->cx0 = (int)floorf(x0); c->cy0 = (int)floorf(y0);
    c->cx1 = (int)ceilf(x1);  c->cy1 = (int)ceilf(y1);
}
void hud_gfx_canvas(HudGfx *g, const HudFontSet *fs, HudCanvas *cv)
{
    memset(&g_cc_store, 0, sizeof g_cc_store);
    g_cc_store.cv = cv; g_cc_store.fs = fs;
    g->fs = fs; g->ctx = &g_cc_store;
    g->glyph = cv_glyph; g->sprite = cv_sprite; g->triangle = cv_triangle;
    g->text = 0; g->rect = cv_rect; g->clip = cv_clip;
}

static int draw_pass(HudGfx *g, const HudFont *f, float x, float y, const char *s,
                     uint32_t rgb, int shadow, int pass_alpha, int sxn, int sxd, int syn, int syd)
{
    const HudFontSet *fs = g->fs;
    int adv_total = 0;
    for (; *s; s++) {
        int c = (uint8_t)*s;
        if ((c & 0x80) && c < 0xA0) { if (!shadow) rgb = hud_escape_rgb(c); continue; }   /* 8c0912b6 */
        int gl = f->map[c & 127], w = f->w[gl], adv = hud_font_adv(f, c);
        if (c != 0x20 && w != 0xFE && f->page[gl] < (unsigned)fs->npages && fs->pages[f->page[gl]].fmt == 2) {
            int gx = f->x0 + (f->pos[gl] & 255), gy = f->pos[gl] >> 8;
            float dw = (float)w * (float)sxn / (float)sxd;
            float dh = (float)f->h * (float)syn / (float)syd;
            /* 0x8c079704 / 0x8c079728 set shadow alpha 0.9f (230/255); 0x8c0740c4 sets 0.75f (191/255). */
            g->glyph(g->ctx, f->page[gl], gx, gy, w, f->h, x, y, dw, dh, rgb, pass_alpha);
        }
        x += (float)adv * (float)sxn / (float)sxd;
        adv_total += adv;
    }
    return adv_total;
}

int hud_text_draw_alpha(HudGfx *g, int font, int x, int y, const char *s, uint32_t rgb,
                        int fg_alpha, int sdx, int sdy, int shadow_alpha,
                        int sxn, int sxd, int syn, int syd)
{
    if (font < 0 || font >= g->fs->nfonts || sxn <= 0 || sxd <= 0 || syn <= 0 || syd <= 0) return 0;
    if (fg_alpha <= 0) return 0;
    if (fg_alpha > 255) fg_alpha = 255;
    if (shadow_alpha < 0) shadow_alpha = 0;
    if (shadow_alpha > 255) shadow_alpha = 255;
    const HudFont *f = &g->fs->fonts[font];
    if ((sdx || sdy) && shadow_alpha > 0)
        draw_pass(g, f, (float)(x + sdx), (float)(y + sdy), s, 0x000000, 1, shadow_alpha, sxn, sxd, syn, syd);
    return draw_pass(g, f, (float)x, (float)y, s, rgb, 0, fg_alpha, sxn, sxd, syn, syd);
}

int hud_text_draw_ex(HudGfx *g, int font, int x, int y, const char *s, uint32_t rgb,
                     int sdx, int sdy, int shadow_alpha, int sxn, int sxd, int syn, int syd)
{
    return hud_text_draw_alpha(g, font, x, y, s, rgb, 255, sdx, sdy, shadow_alpha, sxn, sxd, syn, syd);
}

int hud_text_draw(HudGfx *g, int font, int x, int y, const char *s, uint32_t rgb,
                  int sdx, int sdy, int sn, int sd)
{
    return hud_text_draw_ex(g, font, x, y, s, rgb, sdx, sdy, 230, sn, sd, sn, sd);
}

int hud_text_draw_right(HudGfx *g, int font, int xr, int y, const char *s,
                        uint32_t rgb, int sdx, int sdy)
{
    if (font < 0 || font >= g->fs->nfonts) return 0;
    return hud_text_draw(g, font, xr - hud_text_width(&g->fs->fonts[font], s), y, s, rgb, sdx, sdy, 1, 1);
}

int hud_text_draw_center(HudGfx *g, int font, int xc, int y, const char *s,
                         uint32_t rgb, int sdx, int sdy, int sn, int sd)
{
    if (font < 0 || font >= g->fs->nfonts) return 0;
    int w = hud_text_width(&g->fs->fonts[font], s) * sn / sd;
    return hud_text_draw(g, font, xc - w / 2, y, s, rgb, sdx, sdy, sn, sd);
}

/* MSR.BIN 0x8c113a18, 32 x {r,g,b,pad} (OBSERVED bytes) */
static const uint8_t esc[32][3] = {
    {0x80,0x60,0x00},{0xe0,0xe0,0xe0},{0xe0,0xc0,0x10},{0xc0,0x20,0x20},{0x50,0x70,0x90},{0x80,0xa0,0xc0},
    {0xc0,0x90,0x00},{0xc0,0xa0,0x30},{0xc0,0xc0,0xc0},{0xa0,0xa0,0xa0},{0x50,0x50,0x50},{0x00,0x00,0x00},
    {0x30,0x30,0x30},{0xc0,0x90,0x00},{0xc0,0x00,0x00},{0xc0,0xc0,0xc0},{0x80,0x40,0xc0},{0x60,0x60,0xc0},
    {0x90,0xa0,0x90},{0x00,0x00,0x00},{0xc0,0xc0,0xc0},{0x08,0x00,0x00},{0xc0,0x30,0x00},{0x40,0x00,0x00},
    {0xc0,0xc0,0xc0},{0x20,0x38,0x40},{0x30,0x40,0x50},{0x00,0x00,0xc0},{0x80,0x80,0x80},{0x80,0x80,0x70},
    {0x90,0x90,0x80},{0xa0,0xb0,0xb0}};
uint32_t hud_escape_rgb(int c)
{
    if (c < 0x80 || c > 0x9f) return 0xC0C0C0;
    const uint8_t *e = esc[c - 0x80];
    return (uint32_t)e[0] << 16 | (uint32_t)e[1] << 8 | e[2];
}
