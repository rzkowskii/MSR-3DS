/* Host raster kernel for cells.py. Each camera samples a small depth buffer
 * to rank material batches by pixels covered per texture byte.
 * Batches with blend != 0 are drawn after the others, tested against their depth without writing it, and every
 * passing pixel counts. Cutout texels are treated as solid, and no face is culled.
 * Camera: 12 floats = eye, forward, right, up (unit vectors). counts is [frames][batches]. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#define WIDTH 100
#define HEIGHT 60
#define NEAR_Z 0.1f

typedef struct { float x, y, z; } Vec;

static void raster(const Vec *p, float tanX, float tanY, float *depth, uint16_t *id, uint16_t batch, uint32_t *count)
{
	float sx[3], sy[3], iz[3];
	for (int i = 0; i < 3; i++) {
		iz[i] = 1.0f / p[i].z;
		sx[i] = (p[i].x * iz[i] / tanX + 1.0f) * 0.5f * WIDTH;
		sy[i] = (1.0f - p[i].y * iz[i] / tanY) * 0.5f * HEIGHT;
	}
	const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
	if (!(fabsf(area) > 1e-9f)) return;
	float lox = fminf(sx[0], fminf(sx[1], sx[2])), hix = fmaxf(sx[0], fmaxf(sx[1], sx[2]));
	float loy = fminf(sy[0], fminf(sy[1], sy[2])), hiy = fmaxf(sy[0], fmaxf(sy[1], sy[2]));
	if (hix < 0.5f || loy > HEIGHT - 0.5f || lox > WIDTH - 0.5f || hiy < 0.5f) return;
	const int x0 = lox <= 0.5f ? 0 : (int)ceilf(lox - 0.5f);
	const int x1 = hix >= WIDTH - 0.5f ? WIDTH - 1 : (int)floorf(hix - 0.5f);
	const int y0 = loy <= 0.5f ? 0 : (int)ceilf(loy - 0.5f);
	const int y1 = hiy >= HEIGHT - 0.5f ? HEIGHT - 1 : (int)floorf(hiy - 0.5f);
	const float inv = 1.0f / area;
	for (int y = y0; y <= y1; y++) {
		const float py = (float)y + 0.5f;
		for (int x = x0; x <= x1; x++) {
			const float px = (float)x + 0.5f;
			const float b0 = ((sx[2] - sx[1]) * (py - sy[1]) - (sy[2] - sy[1]) * (px - sx[1])) * inv;
			const float b1 = ((sx[0] - sx[2]) * (py - sy[2]) - (sy[0] - sy[2]) * (px - sx[2])) * inv;
			const float b2 = 1.0f - b0 - b1;
			if (b0 < 0.0f || b1 < 0.0f || b2 < -1e-6f) continue;
			const float w = b0 * iz[0] + b1 * iz[1] + b2 * iz[2];
			const int at = y * WIDTH + x;
			if (!(w > depth[at])) continue;
			if (count) count[batch]++;
			else { depth[at] = w; id[at] = batch; }
		}
	}
}

/* pos: 9 floats per triangle. batch: one per triangle. */
void cityCoverage(const float *pos, const uint16_t *batch, uint32_t triangles, const uint8_t *blend, uint32_t batches,
                  const float *cameras, uint32_t frames, float tanX, float tanY, float farZ, uint32_t *counts)
{
	float depth[WIDTH * HEIGHT];
	uint16_t id[WIDTH * HEIGHT];
	for (uint32_t f = 0; f < frames; f++) {
		const float *c = cameras + 12 * f;
		uint32_t *count = counts + (size_t)f * batches;
		memset(depth, 0, sizeof depth);
		memset(id, 0xff, sizeof id);
		for (int pass = 0; pass < 2; pass++) {
			for (uint32_t t = 0; t < triangles; t++) {
				if ((blend[batch[t]] != 0) != (pass != 0)) continue;
				Vec v[3];
				int behind = 0, beyond = 0, left = 0, right = 0, below = 0, above = 0;
				for (int i = 0; i < 3; i++) {
					const float *p = pos + 9 * (size_t)t + 3 * i;
					const float dx = p[0] - c[0], dy = p[1] - c[1], dz = p[2] - c[2];
					v[i].z = dx * c[3] + dy * c[4] + dz * c[5];
					v[i].x = dx * c[6] + dy * c[7] + dz * c[8];
					v[i].y = dx * c[9] + dy * c[10] + dz * c[11];
					behind += v[i].z < NEAR_Z;
					beyond += v[i].z > farZ;
					left += v[i].x < -v[i].z * tanX;
					right += v[i].x > v[i].z * tanX;
					below += v[i].y < -v[i].z * tanY;
					above += v[i].y > v[i].z * tanY;
				}
				if (behind == 3 || beyond == 3 || left == 3 || right == 3 || below == 3 || above == 3) continue;
				Vec poly[4];
				int n = 0;
				if (!behind) {
					memcpy(poly, v, sizeof v);
					n = 3;
				} else {
					for (int i = 0; i < 3; i++) {
						const Vec a = v[i], b = v[(i + 1) % 3];
						if (a.z >= NEAR_Z) poly[n++] = a;
						if ((a.z >= NEAR_Z) != (b.z >= NEAR_Z)) {
							const float s = (NEAR_Z - a.z) / (b.z - a.z);
							poly[n].x = a.x + s * (b.x - a.x);
							poly[n].y = a.y + s * (b.y - a.y);
							poly[n].z = NEAR_Z;
							n++;
						}
					}
				}
				for (int i = 2; i < n; i++) {
					const Vec fan[3] = { poly[0], poly[i - 1], poly[i] };
					raster(fan, tanX, tanY, depth, id, batch[t], pass ? count : NULL);
				}
			}
		}
		for (int at = 0; at < WIDTH * HEIGHT; at++)
			if (id[at] != 0xffff) count[id[at]]++;
	}
}
