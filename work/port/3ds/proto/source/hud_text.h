/* r2-hud: retail HUD text rules (MSR.BIN 0x8c09178e/0x8c091948/0x8c091190/0x8c0912b6), lane-local port.
   Facts (decoded + oracle-checked, see README): advance of char c = width[map[c]]; space uses
   width[map['i']]; the glyph quad is width x height(+0x300); left-aligned draw = FUN_8c091948,
   right-aligned = FUN_8c09178e (x - string width); high-bit chars 0x80..0x9f are colour escapes. */
#ifndef R2_HUD_TEXT_H
#define R2_HUD_TEXT_H
#include <stdint.h>
#include <stddef.h>

#define HUD_MAX_FONTS 12
#define HUD_MAX_PAGES 8

typedef struct {
    uint8_t  map[128], w[128];
    uint16_t pos[128], page[128];   /* page[] = record +0x200: per-glyph TPAG index, 0xFFFF = no glyph */
    int      h, x0, y0, def_page;   /* +0x300 height, +0x304/306 origin, +0x308 default page */
} HudFont;

typedef struct { int fmt, w, h; const uint8_t *px; } HudPage;

typedef struct {
    int nfonts, npages;
    HudFont fonts[HUD_MAX_FONTS];
    HudPage pages[HUD_MAX_PAGES];
} HudFontSet;

typedef struct { uint32_t *px; int w, h; } HudCanvas;   /* ARGB8888 */

/* Drawing backend. The composer never touches pixels: it emits glyph/sprite/line calls, so the same code
   drives the host ARGB canvas (tests, PNG renders) and the 3DS citro2d adapter. Source rects are in TPAG
   page texels. alpha 0..255 multiplies the texel alpha (used for the shadow pass); rgb tints glyphs only. */
typedef struct HudGfx {
    const HudFontSet *fs;
    void *ctx;
    void (*glyph)(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                  uint32_t rgb, int alpha);
    /* a piece of art: texel colour multiplied by rgb / 255, texel alpha by alpha / 255 (as the original's vertex colour) */
    void (*sprite)(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                   uint32_t rgb, int alpha);
    /* one shaded triangle: xy = x0 y0 x1 y1 x2 y2 */
    void (*triangle)(void *ctx, const float xy[6], const uint32_t rgb[3]);
    /* Optional (may be NULL): told each HUD string the composer draws, with the anchor it was placed by
       (HudAnchor: left, right edge or centre) and that anchor's x. For tests and the game log. */
    void (*text)(void *ctx, int anchor, int x, int y, const char *s);
    /* Optional (may be NULL): solid blended rectangle (position backing box 0x8c07b4a0 -> 0x8c0627b8). */
    void (*rect)(void *ctx, float dx, float dy, float dw, float dh, uint32_t rgb, int alpha);
    /* Optional (may be NULL): clip rectangle for subsequent glyph/sprite draws (odometer 0x8c0ad564). */
    void (*clip)(void *ctx, int on, float x0, float y0, float x1, float y1);
} HudGfx;
/* ARGB canvas backend (host). */
void hud_gfx_canvas(HudGfx *g, const HudFontSet *fs, HudCanvas *cv);

/* Parse a 'HUDF' blob (see hud_export.py). The blob must outlive the set. 0 = ok. */
int  hud_fontset_load(HudFontSet *fs, const uint8_t *blob, size_t len);
int  hud_font_adv(const HudFont *f, int c);
int  hud_text_width(const HudFont *f, const char *s);
/* Draw. scale_num/scale_den scales glyph quads. shadow_dx/dy (0,0 = none) draw a black
   0.9f-alpha (230/255) copy first (MSR.BIN 0x8c079704, 0x8c079728, 0x8c091948). rgb = 0xRRGGBB.
   Returns advance in source pixels. */
int  hud_text_draw(HudGfx *g, int font, int x, int y, const char *s,
                   uint32_t rgb, int shadow_dx, int shadow_dy, int scale_num, int scale_den);
/* Draw with independent horizontal/vertical scale and explicit shadow alpha (230 = 0.9f HUD, 191 = 0.75f flyby). */
int  hud_text_draw_ex(HudGfx *g, int font, int x, int y, const char *s, uint32_t rgb,
                      int shadow_dx, int shadow_dy, int shadow_alpha,
                      int sx_num, int sx_den, int sy_num, int sy_den);
/* Draw with explicit foreground and shadow alpha (0..255; e.g. 0x8c078bd4 attract demo overlay at 0..0.5f). */
int  hud_text_draw_alpha(HudGfx *g, int font, int x, int y, const char *s, uint32_t rgb,
                         int fg_alpha, int shadow_dx, int shadow_dy, int shadow_alpha,
                         int sx_num, int sx_den, int sy_num, int sy_den);
int  hud_text_draw_right(HudGfx *g, int font, int xr, int y, const char *s,
                         uint32_t rgb, int shadow_dx, int shadow_dy);
int  hud_text_draw_center(HudGfx *g, int font, int xc, int y, const char *s,
                          uint32_t rgb, int shadow_dx, int shadow_dy, int scale_num, int scale_den);
/* retail colour escape table (0x80..0x9f) from MSR.BIN 0x8c113a18, RGB only. */
uint32_t hud_escape_rgb(int c);
#endif
