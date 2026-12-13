/* GHOST ATTACK & MSRGHOST replay format (see ghost_replay.h and qa/evidence/E24). Pure C99. */
#include "ghost_replay.h"
#include <stdio.h>
#include <string.h>

static uint16_t rdU16(const uint8_t *b) { return (uint16_t)b[0] | (uint16_t)((uint16_t)b[1] << 8); }
static uint32_t rdU32(const uint8_t *b)
{
	return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}
static int32_t rdI32(const uint8_t *b) { return (int32_t)rdU32(b); }
static float rdF32(const uint8_t *b) { uint32_t u = rdU32(b); float f; memcpy(&f, &u, 4); return f; }

static void wrU16(uint8_t *b, uint16_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void wrU32(uint8_t *b, uint32_t v)
{
	b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
}
static void wrI32(uint8_t *b, int32_t v) { wrU32(b, (uint32_t)v); }
static void wrF32(uint8_t *b, float f) { uint32_t u; memcpy(&u, &f, 4); wrU32(b, u); }

static void rdStr12(const uint8_t *src, char dst[SAVES_NAME_BYTES + 1])
{
	memcpy(dst, src, SAVES_NAME_BYTES);
	dst[SAVES_NAME_BYTES] = '\0';
}

static void wrStr12(uint8_t *dst, const char *src)
{
	memset(dst, 0, SAVES_NAME_BYTES);
	if (!src) return;
	size_t n = strlen(src);
	if (n > SAVES_NAME_BYTES) n = SAVES_NAME_BYTES;
	memcpy(dst, src, n);
}

bool ghostHeaderRead(const uint8_t *b, size_t len, GhostHeader *out)
{
	if (!b || !out || len < GHOST_HEADER_SIZE) return false;
	memset(out, 0, sizeof *out);
	out->valid = (int16_t)rdU16(b + 0x00u);
	rdStr12(b + 0x02u, out->firstName);
	rdStr12(b + 0x0eu, out->secondName);
	rdStr12(b + 0x1au, out->nickname);
	/* Embedded 0x40-byte garage car struct at +0x28..+0x67 */
	const uint8_t *c = b + 0x28u;
	out->car.used = rdI32(c + 0x00u);
	out->car.carIdent = rdI32(c + 0x04u);
	out->car.roofDay = rdI32(c + 0x08u);
	out->car.roofNight = rdI32(c + 0x0cu);
	out->car.roofRain = rdI32(c + 0x10u);
	out->car.windowsTint = rdI32(c + 0x14u);
	out->car.colourIndex = rdI32(c + 0x18u);
	out->car.colour0 = rdU32(c + 0x1cu);
	out->car.colour1 = rdU32(c + 0x20u);
	out->car.odometerM = rdF32(c + 0x24u);
	rdStr12(c + 0x28u, out->car.registration);
	out->car.transmission = rdI32(c + 0x34u);
	out->car.abs = rdI32(c + 0x38u);
	out->driverModelIdx = (int16_t)rdU16(b + 0x68u);
	out->lapTimeMs = rdI32(b + 0x6cu);
	out->split1Ms = rdI32(b + 0x70u);
	out->split2Ms = rdI32(b + 0x74u);
	out->areaIdx = (int16_t)rdU16(b + 0x78u);
	out->routeIdx = rdI32(b + 0x7cu);
	out->nightFlag = rdI32(b + 0x80u);
	out->fogLevel = rdI32(b + 0x84u);
	out->rainLevel = rdI32(b + 0x88u);
	out->frameCount = rdI32(b + 0x8cu);
	out->payloadBytes = rdI32(b + 0x90u);
	out->speedMode50Hz = rdI32(b + 0x94u);
	return true;
}

bool ghostHeaderWrite(const GhostHeader *h, uint8_t out[GHOST_HEADER_SIZE])
{
	if (!h || !out) return false;
	memset(out, 0, GHOST_HEADER_SIZE);
	wrU16(out + 0x00u, (uint16_t)h->valid);
	wrStr12(out + 0x02u, h->firstName);
	wrStr12(out + 0x0eu, h->secondName);
	wrStr12(out + 0x1au, h->nickname);
	uint8_t *c = out + 0x28u;
	wrI32(c + 0x00u, h->car.used);
	wrI32(c + 0x04u, h->car.carIdent);
	wrI32(c + 0x08u, h->car.roofDay);
	wrI32(c + 0x0cu, h->car.roofNight);
	wrI32(c + 0x10u, h->car.roofRain);
	wrI32(c + 0x14u, h->car.windowsTint);
	wrI32(c + 0x18u, h->car.colourIndex);
	wrU32(c + 0x1cu, h->car.colour0);
	wrU32(c + 0x20u, h->car.colour1);
	wrF32(c + 0x24u, h->car.odometerM);
	wrStr12(c + 0x28u, h->car.registration);
	wrI32(c + 0x34u, h->car.transmission);
	wrI32(c + 0x38u, h->car.abs);
	wrU16(out + 0x68u, (uint16_t)h->driverModelIdx);
	wrI32(out + 0x6cu, h->lapTimeMs);
	wrI32(out + 0x70u, h->split1Ms);
	wrI32(out + 0x74u, h->split2Ms);
	wrU16(out + 0x78u, (uint16_t)h->areaIdx);
	wrI32(out + 0x7cu, h->routeIdx);
	wrI32(out + 0x80u, h->nightFlag);
	wrI32(out + 0x84u, h->fogLevel);
	wrI32(out + 0x88u, h->rainLevel);
	wrI32(out + 0x8cu, h->frameCount);
	wrI32(out + 0x90u, h->payloadBytes);
	wrI32(out + 0x94u, h->speedMode50Hz);
	return true;
}

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

void ghostQuantize(const GhostInput *in, uint8_t q[4])
{
	float s = clampf(in->steer, -1.0f, 1.0f);
	float br = clampf(in->brake, 0.0f, 1.0f);
	float ac = clampf(in->accel, 0.0f, 1.0f);
	int sq = (int)(s * 127.0f + 127.0f);
	if (sq < 0) sq = 0;
	if (sq > 254) sq = 254;
	int bq = (int)(br * 255.0f);
	int aq = (int)(ac * 255.0f);
	if (bq < 0) bq = 0;
	if (bq > 255) bq = 255;
	if (aq < 0) aq = 0;
	if (aq > 255) aq = 255;
	q[0] = (uint8_t)sq;
	q[1] = (uint8_t)bq;
	q[2] = (uint8_t)aq;
	q[3] = in->flags;
}

void ghostDequantize(const uint8_t q[4], bool automatic, int32_t gear, GhostInput *out)
{
	out->steer = ((float)q[0] - 127.0f) / 127.0f;
	out->brake = (float)q[1] / 255.0f;
	out->accel = (float)q[2] / 255.0f;
	out->flags = q[3];
	/* 0x8c0acba4 auto-gearbox reverse special case (E24 sec 3). */
	if (automatic && (out->flags & GHOST_FLAG_SHIFT_DN) && gear == -1)
		out->accel = 1.0f;
}

void ghostRecBegin(GhostReplay *g, const uint8_t *setup, const uint8_t *carState, const uint8_t *body)
{
	if (!g) return;
	memset(g, 0, sizeof *g);
	if (setup) memcpy(g->payload, setup, GHOST_SETUP_SIZE);
	if (carState) memcpy(g->payload + GHOST_SETUP_SIZE, carState, GHOST_CAR_STATE_SIZE);
	if (body) memcpy(g->payload + GHOST_SETUP_SIZE + GHOST_CAR_STATE_SIZE, body, GHOST_BODY_SIZE);
	g->recPos = GHOST_SNAPSHOT_SIZE;
	g->recording = true;
}

static bool flushRun(GhostReplay *g)
{
	if (!g->prevRun) return true;
	if (g->recPos + 5u > GHOST_REC_CAP) {
		g->overflowed = true;
		g->recording = false;
		return false;
	}
	uint8_t *dst = g->payload + g->recPos;
	dst[0] = (uint8_t)(g->prevRun | (g->prevRun > 1u ? 0x80u : 0u));
	memcpy(dst + 1, g->prevPacket, 4);
	g->recPos += 5u;
	g->prevRun = 0;
	return true;
}

bool ghostRecStep(GhostReplay *g, const GhostInput *in, GhostInput *feedback)
{
	if (!g || !in) return false;
	uint8_t q[4];
	ghostQuantize(in, q);
	if (feedback) ghostDequantize(q, false, 1, feedback);
	if (!g->recording || g->overflowed) return false;
	if (g->prevRun > 0 && g->prevRun < GHOST_RLE_MAX && !memcmp(g->prevPacket, q, 4)) {
		g->prevRun++;
		g->recFrames++;
		return true;
	}
	if (!flushRun(g)) return false;
	memcpy(g->prevPacket, q, 4);
	g->prevRun = 1;
	g->recFrames++;
	return true;
}

bool ghostRecFinish(GhostReplay *g, const GhostHeader *meta, const float finalMatrix[16])
{
	if (!g || !meta || !g->recording || g->overflowed) return false;
	if (!flushRun(g)) return false;
	if (g->recPos + GHOST_FINAL_MATRIX_SIZE > GHOST_PAYLOAD_MAX) {
		g->overflowed = true;
		g->recording = false;
		return false;
	}
	/* 0x8c0ace68: patch setup controlType (+0x04) to 2 (Ghost) and append trailing 4x4 matrix. */
	wrI32(g->payload + 4u, 2);
	uint8_t *mat = g->payload + g->recPos;
	for (int i = 0; i < 16; i++) wrF32(mat + 4u * (size_t)i, finalMatrix ? finalMatrix[i] : 0.0f);
	g->recPos += GHOST_FINAL_MATRIX_SIZE;
	g->header = *meta;
	g->header.valid = 1;
	g->header.frameCount = (int32_t)g->recFrames;
	g->header.payloadBytes = (int32_t)g->recPos;
	g->recording = false;
	g->loaded = true;
	return true;
}

bool ghostLoadBytes(GhostReplay *g, const uint8_t *buf, size_t len)
{
	if (!g || !buf || len < GHOST_HEADER_SIZE) return false;
	GhostHeader h;
	if (!ghostHeaderRead(buf, len, &h)) return false;
	if (!h.valid || h.payloadBytes < (int32_t)(GHOST_SNAPSHOT_SIZE + GHOST_FINAL_MATRIX_SIZE) ||
	    (uint32_t)h.payloadBytes > GHOST_PAYLOAD_MAX ||
	    len < GHOST_HEADER_SIZE + (size_t)h.payloadBytes)
		return false;
	const uint32_t rleBytes = (uint32_t)h.payloadBytes - GHOST_SNAPSHOT_SIZE - GHOST_FINAL_MATRIX_SIZE;
	if ((rleBytes % 5u) != 0) return false;
	memset(g, 0, sizeof *g);
	g->header = h;
	memcpy(g->payload, buf + GHOST_HEADER_SIZE, (size_t)h.payloadBytes);
	g->loaded = true;
	return true;
}

size_t ghostSaveBytes(const GhostReplay *g, uint8_t *buf, size_t cap)
{
	if (!g || !g->loaded || !buf) return 0;
	if (g->header.payloadBytes < (int32_t)(GHOST_SNAPSHOT_SIZE + GHOST_FINAL_MATRIX_SIZE) ||
	    (uint32_t)g->header.payloadBytes > GHOST_PAYLOAD_MAX)
		return 0;
	const size_t total = GHOST_HEADER_SIZE + (size_t)g->header.payloadBytes;
	if (cap < total) return 0;
	ghostHeaderWrite(&g->header, buf);
	memcpy(buf + GHOST_HEADER_SIZE, g->payload, (size_t)g->header.payloadBytes);
	return total;
}

bool ghostPlayReset(GhostReplay *g, uint8_t *setupOut, uint8_t *carStateOut, uint8_t *bodyOut)
{
	if (!g || !g->loaded) return false;
	if (setupOut) memcpy(setupOut, g->payload, GHOST_SETUP_SIZE);
	if (carStateOut) memcpy(carStateOut, g->payload + GHOST_SETUP_SIZE, GHOST_CAR_STATE_SIZE);
	if (bodyOut) memcpy(bodyOut, g->payload + GHOST_SETUP_SIZE + GHOST_CAR_STATE_SIZE, GHOST_BODY_SIZE);
	g->playPos = GHOST_SNAPSHOT_SIZE;
	g->playEnd = (uint32_t)g->header.payloadBytes - GHOST_FINAL_MATRIX_SIZE;
	g->playFrames = 0;
	g->playLeft = 0;
	g->playFinished = false;
	return true;
}

bool ghostPlayStep(GhostReplay *g, bool automatic, int32_t gear, GhostInput *out)
{
	if (!g || !g->loaded || !out || g->playFinished) return false;
	if (g->playLeft == 0) {
		if (g->playPos + 5u > g->playEnd) {
			g->playFinished = true;
			return false;
		}
		const uint8_t *src = g->payload + g->playPos;
		uint8_t count = src[0] & 0x7fu;
		if (!count) {
			g->playFinished = true;
			return false;
		}
		g->playLeft = count;
		memcpy(g->playPacket, src + 1, 4);
		g->playPos += 5u;
	}
	ghostDequantize(g->playPacket, automatic, gear, out);
	g->playLeft--;
	g->playFrames++;
	return true;
}

bool ghostFinalMatrix(const GhostReplay *g, float outMatrix[16])
{
	if (!g || !g->loaded || !outMatrix) return false;
	if (g->header.payloadBytes < (int32_t)(GHOST_SNAPSHOT_SIZE + GHOST_FINAL_MATRIX_SIZE)) return false;
	const uint8_t *mat = g->payload + (size_t)g->header.payloadBytes - GHOST_FINAL_MATRIX_SIZE;
	for (int i = 0; i < 16; i++) outMatrix[i] = rdF32(mat + 4u * (size_t)i);
	return true;
}

uint8_t ghostRenderAlpha(bool ghostly, float distM)
{
	if (ghostly) return 0x60u;
	if (distM <= 10.0f) return 0x20u;
	if (distM >= 30.0f) return 0xffu;
	float t = (distM - 10.0f) / 20.0f;
	int a = (int)(32.0f + t * 223.0f);
	if (a < 0x20) a = 0x20;
	if (a > 0xff) a = 0xff;
	return (uint8_t)a;
}

bool ghostFilePath(const char *sdRoot, int routeIdx, char *out, size_t size)
{
	if (!sdRoot || !out || routeIdx < 0 || routeIdx > 999) return false;
	int n = snprintf(out, size, "%ssave/MSRGHOST.%03d", sdRoot, routeIdx);
	return n > 0 && (size_t)n < size;
}
