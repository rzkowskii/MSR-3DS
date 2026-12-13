/* MSR text rules for the PAK FONT records (frontend and race), renderer independent.
 *
 * Ported from MSR.BIN (SHA-256 7780f031...d9888): FUN_8c091190 (advance used for measuring),
 * FUN_8c091884 (string width), FUN_8c0912b6 (one glyph), FUN_8c091948 (left draw with shadow),
 * FUN_8c09178e (right), FUN_8c0916b4 (centre), FUN_8c085d6c (page numbers).
 * Evidence: qa/evidence/E11-font-and-widgets.md. Differential test: tools/oracle_font_msr.py.
 *
 * Not ported: the Japanese two-byte mode (global 0x8c53fbde, 24 px cells), the second renderer
 * selected by global 0x8c53fbdd, and the typewriter reveal counter (0x8c53fbe0). */
#ifndef FONT_MSR_H
#define FONT_MSR_H
#include <stdint.h>

#define MSR_FONT_RECORD 780

typedef struct {
    uint8_t  map[128];      /* +0x000 ASCII -> glyph index */
    uint8_t  width[128];    /* +0x080 advance in pixels, per glyph index */
    uint16_t pos[128];      /* +0x100 low byte = u, high byte = v, in page texels */
    uint16_t page[128];     /* +0x200 TPAG index within the PAK, 0xFFFF = none */
    int      height;        /* +0x300 */
} MsrFont;

/* 0 = ok. */
int msr_font_parse(MsrFont *f, const uint8_t rec[MSR_FONT_RECORD]);

/* String width as the original measures it. Every byte with the top bit set counts 0, so a
   string with accented letters measures short (original behaviour, kept). */
int msr_font_measure(const MsrFont *f, const char *s);

typedef enum { MSR_ALIGN_LEFT, MSR_ALIGN_RIGHT, MSR_ALIGN_CENTRE } MsrAlign;

/* Pen x after alignment: x, x - width, x - width/2 (toward zero). */
int msr_font_align_x(const MsrFont *f, int x, const char *s, MsrAlign a);

/* One textured quad. The original maps texels (u, v, w, h) 1:1 onto (x, y, w, h);
   w = advance + 1 and h = font height + 1. */
typedef struct {
    int x, y, w, h;
    int u, v, page;
    uint32_t rgb;           /* 0xRRGGBB vertex colour */
    int shadow;             /* 1 = shadow pass quad (use the style's shadow alpha) */
} MsrQuad;

typedef struct {
    uint32_t rgb;           /* current text colour; colour escapes change it and it stays changed */
    int shadow;             /* draw the shadow pass first */
    int shadow_dx, shadow_dy;
    float shadow_alpha;     /* HUD and frontend setup 0.9, menu item 0.85 */
} MsrStyle;

typedef void (*MsrEmit)(void *ctx, const MsrQuad *q);

/* Draws s with its left edge at (x, y). Returns the pen x after the last character.
   A glyph whose page is 0xFFFF emits no quad but still advances (port guard: the original
   has no such check). */
int msr_font_draw(const MsrFont *f, int x, int y, const char *s, MsrStyle *st,
                  MsrEmit emit, void *ctx);

/* Colour of escape byte 0x80..0x9f (table at MSR.BIN 0x8c113a18). */
uint32_t msr_font_escape_rgb(int c);

/* Glyph index of a byte >= 0xA0 (table at MSR.BIN 0x8c0f7164, via pointer 0x8c1147c4). */
int msr_font_high_glyph(int c);

/* One texel of a twiddled ARGB4444 page (TPAG format 2) as 0xAARRGGBB; 0 outside the page.
   The page is w x h, square and a power of two. */
uint32_t msr_font_texel4444(const uint8_t *px, int w, int h, int x, int y);
#endif
