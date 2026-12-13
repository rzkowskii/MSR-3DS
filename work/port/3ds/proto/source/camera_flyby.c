/* camera_flyby.c: see camera_flyby.h. Float operation order is the original's (rounded multiply then add);
 * compile with -ffp-contract=off. */
#include "camera_flyby.h"
#include <stdio.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void rd3(float v[3], const uint8_t *p) { memcpy(v, p, 12); }

static void lerp3(float d[3], const float a[3], const float b[3], float t)
{
	for (int k = 0; k < 3; k++) {
		float diff = b[k] - a[k];
		float prod = t * diff;          /* fmac fr0,fr3,fr2 */
		d[k] = prod + a[k];
	}
}

int flybyEval(float out[3], const uint8_t *record, float u)
{
	uint32_t flags = rd32(record + FLYBY_REC_FLAGS);
	int32_t count = (int32_t)rd32(record + FLYBY_REC_COUNT);
	int32_t spans = (flags & 4) ? count : count - 1;
	float s = (flags & 1) ? 1.0f - u : u;
	float n = (float)spans;
	int32_t i = (int32_t)(n * s);       /* ftrc */
	int32_t j = i + 1;
	if (j == count) j = 0;
	float inv = 1.0f / n;
	float start = (float)i * inv;
	float t = (s - start) * n;
	if (0.0f > t || t > 1.0f) return 0;
	const uint8_t *p = record + FLYBY_REC_POINTS + 40 * i, *q = record + FLYBY_REC_POINTS + 40 * j;
	float p1[3], p2[3], q0[3], q1[3], a[3], b[3], c[3], d[3], e[3];
	rd3(p1, p + 12); rd3(p2, p + 24); rd3(q0, q); rd3(q1, q + 12);
	lerp3(a, p1, p2, t); lerp3(b, p2, q0, t); lerp3(c, q0, q1, t);
	lerp3(d, a, b, t);   lerp3(e, b, c, t);
	lerp3(out, d, e, t);
	return 1;
}

int flybyRand(uint32_t *state)
{
	*state = *state * 0x41c64e6du + 12345u;
	return (int)((*state >> 16) & 0x7fff);
}

void flybyPick(int cams[FLYBY_SEGMENTS], const uint8_t available[FLYBY_CANDIDATES], uint32_t *state)
{
	for (int have = 0; have < FLYBY_SEGMENTS;) {
		int n = flybyRand(state) % FLYBY_CANDIDATES;
		int used = 0;
		for (int k = 0; k < have; k++) used |= cams[k] == n;
		if (used || !available[n]) continue;
		cams[have++] = n;
	}
}

int flybySegment(float now, const uint32_t duration[FLYBY_SEGMENTS], float *u)
{
	float end = 0.0f;
	for (int k = 0; k < FLYBY_SEGMENTS; k++) {
		float start = end;
		float dur = (float)duration[k];
		end = end + dur;
		if (end > now) {
			*u = (now - start) / dur;
			return k;
		}
	}
	return FLYBY_SEGMENTS;
}

#define HEAD_SIZE 16
#define CIRCUIT_SIZE_V1 24
#define CIRCUIT_SIZE_V2 84
#define SLOT_SIZE (4 + 2 * FLYBY_CANDIDATES * FLYBY_REC_SIZE)

char *flybyFormatClock(char out[12], int hour, int minute)
{
	int h = hour % 24;
	if (h < 0) h += 24;
	int m = minute;
	if (m < 0) m = 0;
	else if (m > 59) m = 59;
	const char *ampm = h < 12 ? "am" : "pm";
	int h12 = h % 12;
	if (h12 == 0) h12 = 12;
	snprintf(out, 12, "%2d.%02d%s", h12, m, ampm);
	return out;
}

static const char *readRoute(FlybyRoute *out, FILE *file, const char *circuit)
{
	uint8_t head[HEAD_SIZE], row[CIRCUIT_SIZE_V2];
	if (fread(head, 1, sizeof head, file) != sizeof head || memcmp(head, "MFLY", 4))
		return "flyby.bin is not a flyby file";
	const uint32_t ver = rd32(head + 4);
	if (ver != 1 && ver != 2) return "flyby.bin has an unsupported version";
	const uint32_t rowSize = ver == 2 ? CIRCUIT_SIZE_V2 : CIRCUIT_SIZE_V1;
	const uint32_t circuits = rd32(head + 8), slots = rd32(head + 12);
	if (circuits > 4096 || slots > 4096) return "flyby.bin has impossible counts";
	char name[16] = {0};
	if (!circuit || strlen(circuit) >= sizeof name) return "no circuit id";
	memcpy(name, circuit, strlen(circuit));
	out->cityGmt = 0;
	out->city[0] = '\0';
	out->area[0] = '\0';
	uint32_t slot = slots;
	for (uint32_t i = 0; i < circuits && slot == slots; i++) {
		if (fread(row, 1, rowSize, file) != rowSize) return "flyby.bin is cut short";
		if (memcmp(row, name, sizeof name)) continue;
		slot = rd32(row + 16);
		memcpy(&out->drawDistance, row + 20, 4);
		if (ver == 2) {
			memcpy(&out->cityGmt, row + 24, 4);
			memcpy(out->city, row + 28, sizeof out->city);
			out->city[sizeof out->city - 1] = '\0';
			memcpy(out->area, row + 52, sizeof out->area);
			out->area[sizeof out->area - 1] = '\0';
		}
		if (slot >= slots) return "flyby.bin has a bad route slot";
	}
	if (slot == slots) return "flyby.bin has no cameras for this circuit";
	uint8_t mask[4];
	if (fseek(file, (long)(HEAD_SIZE + rowSize * circuits + (uint32_t)SLOT_SIZE * slot), SEEK_SET) ||
	    fread(mask, 1, sizeof mask, file) != sizeof mask || fread(out->rec, 1, sizeof out->rec, file) != sizeof out->rec)
		return "flyby.bin is cut short";
	int usable = 0;
	for (int n = 0; n < FLYBY_CANDIDATES; n++) {
		out->available[n] = (rd32(mask) >> n) & 1u;
		if (!out->available[n]) continue;
		/* The reader keeps two-point records of a positive duration: more points would run past the buffer. */
		for (int side = 0; side < 2; side++)
			if (rd32(out->rec[n][side] + FLYBY_REC_COUNT) != 2 || !rd32(out->rec[n][side] + FLYBY_REC_DURATION))
				return "flyby.bin holds a record of an unexpected shape";
		usable++;
	}
	return usable < FLYBY_SEGMENTS ? "flyby.bin has fewer than three cameras for this circuit" : NULL;
}

bool flybyRead(FlybyRoute *out, const char *path, const char *circuit, const char **why)
{
	FILE *file = fopen(path, "rb");
	const char *error = file ? readRoute(out, file, circuit) : "flyby.bin not in the pack";
	if (file) fclose(file);
	if (why) *why = error;
	return !error;
}

static void flybyPose(Flyby *f, float now)
{
	uint32_t duration[FLYBY_SEGMENTS];
	for (int k = 0; k < FLYBY_SEGMENTS; k++)   /* the shot's length comes from its eye record */
		duration[k] = rd32(f->route->rec[f->cams[k]][0] + FLYBY_REC_DURATION);
	float u = 0.0f;
	f->shot = flybySegment(now, duration, &u);
	if (f->shot == FLYBY_SEGMENTS) return;
	flybyEval(f->eye, f->route->rec[f->cams[f->shot]][0], u);
	flybyEval(f->at, f->route->rec[f->cams[f->shot]][1], u);
}

void flybyStart(Flyby *f, const FlybyRoute *route)
{
	f->route = route;
	f->active = route != NULL;
	f->ticks = 0;
	f->shot = 0;
	if (!route) return;
	flybyPick(f->cams, route->available, &f->random);
	flybyPose(f, 0.0f);
}

bool flybyTick(Flyby *f, float step, bool aHeld)
{
	if (!f->active) return false;
	if (!aHeld && step > 0.0f) flybyPose(f, (float)f->ticks / (1.0f / step));   /* seconds = frames / rate */
	if (aHeld || f->shot == FLYBY_SEGMENTS) {
		f->active = false;
		return false;
	}
	f->ticks++;
	return true;
}
