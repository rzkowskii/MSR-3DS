/* Linearise Dreamcast VQ/twiddled images and tile RGBA pixels for PICA200. */
#include <stdint.h>
#include <stddef.h>

static unsigned spread(unsigned n) {
    n = (n | n << 8) & 0x00ff00ff;
    n = (n | n << 4) & 0x0f0f0f0f;
    n = (n | n << 2) & 0x33333333;
    return (n | n << 1) & 0x55555555;
}

static unsigned expand5(unsigned n) {
    return (n << 3) | (n >> 2);
}

int unpack_area(uint8_t *out, const uint8_t *src, size_t size, unsigned w, unsigned h,
                unsigned storage, unsigned colour, unsigned mip) {
    if (!w || !h || w > 1024 || h > 1024) return 1;
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            unsigned id = y * w + x, o;
            unsigned twiddled = (spread(x) << 1) | spread(y);
            if (storage == 0) {
                unsigned idx = 2048 + mip + (twiddled >> 2);
                if (idx >= size) return 1;
                o = src[idx] * 8 + (twiddled & 3) * 2;
            } else if (storage == 3 || storage == 4) {
                o = (storage == 3 ? id : twiddled) * 2;
            } else return 1;
            if (o + 2 > size) return 1;
            unsigned p = src[o] | (src[o + 1] << 8);
            uint8_t *dest = out + 4 * id;
            if (colour == 4) {
                dest[0] = ((p >> 8) & 15) * 17;
                dest[1] = ((p >> 4) & 15) * 17;
                dest[2] = (p & 15) * 17;
                dest[3] = (p >> 12) * 17;
            } else if (colour == 1) {
                dest[0] = expand5((p >> 10) & 31);
                dest[1] = expand5((p >> 5) & 31);
                dest[2] = expand5(p & 31);
                dest[3] = (p & 0x8000) ? 255 : 0;
            } else {
                dest[0] = expand5(p >> 11);
                unsigned g = (p >> 5) & 63;
                dest[1] = (g << 2) | (g >> 4);
                dest[2] = expand5(p & 31);
                dest[3] = 255;
            }
        }
    }
    return 0;
}

int pack_pica(uint8_t *out, const uint8_t *src, unsigned w, unsigned h,
              unsigned fmt, unsigned premultiply) {
    if ((w | h) & 7 || w > 4096 || h > 4096) return 1;
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            const uint8_t *s = src + 4 * (y * w + x);
            unsigned r = s[0], g = s[1], b = s[2], a = s[3];
            if (premultiply) {
                r = r * a / 255;
                g = g * a / 255;
                b = b * a / 255;
            }
            unsigned tile = (y >> 3) * (w >> 3) + (x >> 3);
            unsigned id = tile * 64 + (spread(y & 7) << 1) + spread(x & 7);
            if (fmt == 0) {
                out[4 * id] = a;
                out[4 * id + 1] = b;
                out[4 * id + 2] = g;
                out[4 * id + 3] = r;
                continue;
            }
            unsigned value;
            switch (fmt) {
                case 2: value = (r >> 4) << 12 | (g >> 4) << 8 | (b >> 4) << 4 | (a >> 4); break;
                case 3: value = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3); break;
                case 4: value = (r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (a >> 7); break;
                default: return 1;
            }
            out[2 * id] = value & 255;
            out[2 * id + 1] = value >> 8;
        }
    }
    return 0;
}

/* A 640 x 480 menu image uses five 256 x 256 pages. The right edge is
 * split into the left and right halves of the third page. */
static unsigned sample(const uint8_t *pages, unsigned x, unsigned y) {
    unsigned page = (y >= 256 ? 3 : 0) + (x >> 8);
    if (x >= 512) {
        page = 2;
        x += y >= 256 ? 128 : 0;
    }
    unsigned index = page * 65536 + (spread(x & 255) << 1) + spread(y & 255);
    return pages[2 * index] | (pages[2 * index + 1] << 8);
}

struct filter {
    unsigned first, count;
    double weight[3];
};

/* At most three source texels contribute to a destination texel on
 * each axis for the two supported scales (1.6 and 2). */
static struct filter taps(unsigned i, double scale) {
    double start = i * scale, end = (i + 1) * scale;
    struct filter f = {(unsigned)start, 0, {0}};
    for (unsigned j = f.first; j < end && f.count < 3; ++j) {
        double weight = (end < j + 1 ? end : j + 1) - (start > j ? start : j);
        if (weight > 1e-9) f.weight[f.count++] = weight / scale;
    }
    return f;
}

int backdrop(uint8_t *out, size_t cap, const uint8_t *pages, size_t len, unsigned width) {
    if (len != 5 * 256 * 256 * 2 || cap != 512 * 256 * 2 ||
        (width != 320 && width != 400)) return 1;
    double scale = 640.0 / width;
    struct filter cols[400];
    for (unsigned x = 0; x < width; ++x) cols[x] = taps(x, scale);
    for (unsigned y = 0; y < 240; ++y) {
        /* The top screen shows a centre crop of a 400 x 300 resample. */
        struct filter row = taps(y + (width == 400 ? 30 : 0), scale);
        for (unsigned x = 0; x < width; ++x) {
            struct filter col = cols[x];
            double r = 0, g = 0, b = 0;
            for (unsigned j = 0; j < row.count; ++j) {
                double red = 0, green = 0, blue = 0;
                for (unsigned i = 0; i < col.count; ++i) {
                    unsigned p = sample(pages, col.first + i, row.first + j);
                    red += ((p >> 11) * 255 / 31) * col.weight[i];
                    green += (((p >> 5) & 63) * 255 / 63) * col.weight[i];
                    blue += ((p & 31) * 255 / 31) * col.weight[i];
                }
                r += red * row.weight[j];
                g += green * row.weight[j];
                b += blue * row.weight[j];
            }
            unsigned v = ((unsigned)(r + 0.5) >> 3) << 11 |
                         ((unsigned)(g + 0.5) >> 2) << 5 | ((unsigned)(b + 0.5) >> 3);
            /* Leave the first 16 texture rows clear. */
            unsigned tile = ((y + 16) >> 3) * 64 + (x >> 3);
            unsigned id = tile * 64 + (spread(y & 7) << 1) + spread(x & 7);
            out[2 * id] = v & 255;
            out[2 * id + 1] = v >> 8;
        }
    }
    return 0;
}
