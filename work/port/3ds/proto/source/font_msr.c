#include "font_msr.h"
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int msr_font_parse(MsrFont *f, const uint8_t rec[MSR_FONT_RECORD])
{
    memcpy(f->map, rec, 128);
    memcpy(f->width, rec + 0x80, 128);
    for (int i = 0; i < 128; i++) {
        f->pos[i] = rd16(rec + 0x100 + 2 * i);
        f->page[i] = rd16(rec + 0x200 + 2 * i);
    }
    f->height = (int16_t)rd16(rec + 0x300);
    return f->height > 0 && f->height < 256 ? 0 : -1;
}

/* FUN_8c091190 as its callers use it (the byte arrives sign extended). */
static int measure_adv(const MsrFont *f, uint8_t c)
{
    if (c == 0x20) return f->width[f->map['i'] & 127];
    if (c & 0x80) return 0;
    return f->width[f->map[c] & 127];
}

int msr_font_measure(const MsrFont *f, const char *s)
{
    int w = 0;
    for (; *s; s++) w += measure_adv(f, (uint8_t)*s);
    return (int16_t)w;
}

int msr_font_align_x(const MsrFont *f, int x, const char *s, MsrAlign a)
{
    if (a == MSR_ALIGN_RIGHT) return x - msr_font_measure(f, s);
    if (a == MSR_ALIGN_CENTRE) return x - msr_font_measure(f, s) / 2;
    return x;
}

/* MSR.BIN 0x8c113a18, 32 x {r, g, b, pad} */
static const uint8_t escapes[32][3] = {
    {0x80,0x60,0x00},{0xe0,0xe0,0xe0},{0xe0,0xc0,0x10},{0xc0,0x20,0x20},{0x50,0x70,0x90},{0x80,0xa0,0xc0},
    {0xc0,0x90,0x00},{0xc0,0xa0,0x30},{0xc0,0xc0,0xc0},{0xa0,0xa0,0xa0},{0x50,0x50,0x50},{0x00,0x00,0x00},
    {0x30,0x30,0x30},{0xc0,0x90,0x00},{0xc0,0x00,0x00},{0xc0,0xc0,0xc0},{0x80,0x40,0xc0},{0x60,0x60,0xc0},
    {0x90,0xa0,0x90},{0x00,0x00,0x00},{0xc0,0xc0,0xc0},{0x08,0x00,0x00},{0xc0,0x30,0x00},{0x40,0x00,0x00},
    {0xc0,0xc0,0xc0},{0x20,0x38,0x40},{0x30,0x40,0x50},{0x00,0x00,0xc0},{0x80,0x80,0x80},{0x80,0x80,0x70},
    {0x90,0x90,0x80},{0xa0,0xb0,0xb0}};

uint32_t msr_font_escape_rgb(int c)
{
    const uint8_t *e = escapes[c & 31];
    return (uint32_t)e[0] << 16 | (uint32_t)e[1] << 8 | e[2];
}

/* Only these bytes differ from the table's filler value 0x20. */
static const uint8_t high[][2] = {
    {0xa1,0x76},{0xc1,0x6c},{0xc4,0x6a},{0xc9,0x6d},{0xdc,0x69},{0xe0,0x60},{0xe1,0x72},
    {0xe4,0x66},{0xe8,0x5f},{0xe9,0x5e},{0xed,0x73},{0xee,0x62},{0xf1,0x78},{0xf3,0x74},
    {0xf4,0x64},{0xf6,0x67},{0xfa,0x75},{0xfb,0x7c},{0xfc,0x65}};

int msr_font_high_glyph(int c)
{
    for (unsigned i = 0; i < sizeof high / sizeof high[0]; i++)
        if (high[i][0] == c) return high[i][1];
    return 0x20;
}

/* FUN_8c0912b6: returns the advance. */
static int glyph(const MsrFont *f, int x, int y, uint8_t c, MsrStyle *st, int shadow,
                 MsrEmit emit, void *ctx)
{
    int g;
    if (c == 0x20) return f->width[f->map['i'] & 127];
    if (c >= 0x80 && c < 0xA0) {
        if (!shadow) st->rgb = msr_font_escape_rgb(c);
        return 0;
    }
    g = (c >= 0xA0 ? msr_font_high_glyph(c) : f->map[c]) & 127;
    if (emit && f->page[g] != 0xFFFF) {
        MsrQuad q = { x, y, f->width[g] + 1, f->height + 1,
                      f->pos[g] & 255, f->pos[g] >> 8, f->page[g],
                      shadow ? 0u : st->rgb, shadow };
        emit(ctx, &q);
    }
    return f->width[g];
}

int msr_font_draw(const MsrFont *f, int x, int y, const char *s, MsrStyle *st,
                  MsrEmit emit, void *ctx)
{
    int pen = x;
    if (st->shadow) {
        int sx = x + st->shadow_dx;
        for (const char *p = s; *p; p++)
            sx += glyph(f, sx, y + st->shadow_dy, (uint8_t)*p, st, 1, emit, ctx);
    }
    for (const char *p = s; *p; p++)
        pen += glyph(f, pen, y, (uint8_t)*p, st, 0, emit, ctx);
    return pen;
}

uint32_t msr_font_texel4444(const uint8_t *px, int w, int h, int x, int y)
{
    uint32_t t = 0;
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    for (int b = 0; b < 10; b++)
        t |= (uint32_t)((y >> b) & 1) << (2 * b) | (uint32_t)((x >> b) & 1) << (2 * b + 1);
    uint16_t v = rd16(px + 2 * t);
    return (uint32_t)((v >> 12) * 17) << 24 | (uint32_t)(((v >> 8) & 15) * 17) << 16 |
           (uint32_t)(((v >> 4) & 15) * 17) << 8 | (uint32_t)((v & 15) * 17);
}
