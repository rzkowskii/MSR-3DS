/* camera_tv.c: see camera_tv.h. Float operation order is the original's. */
#include "camera_tv.h"
#include "camera_flyby.h"   /* flybyRand: the original's 15-bit generator 0x8c02fc08 */
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { R_POS = 0x00, R_LEAD = 0x0c, R_RADIUS = 0x10, R_TYPE = 0x14, R_P18 = 0x18, R_P1C = 0x1c, R_P20 = 0x20,
       R_ZOOM = 0x2c, R_QUADS = 0x30, R_HEAD = 0x34 };

static uint32_t rdu(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static void wrf(uint8_t *p, float v) { memcpy(p, &v, 4); }
static uint8_t *record(CamTvSet *set, int i) { return set->data + set->at[i]; }

bool camTvSetLoad(CamTvSet *set, const uint8_t *node, size_t length, const char **why)
{
	const char *error = NULL;
	if (why) *why = NULL;
	set->count = 0;
	if (length < 4 || length > CAM_TV_BYTES) error = "TV camera data of an unexpected size";
	else if (rdu(node) > CAM_TV_MAX) error = "too many TV cameras";
	if (!error) {
		memcpy(set->data, node, length);
		const uint32_t count = rdu(node);
		size_t at = 4;
		for (uint32_t i = 0; i < count && !error; i++) {
			if (at + R_HEAD > length) { error = "TV camera data cut short"; break; }
			uint8_t *r = set->data + at;
			const uint32_t quads = rdu(r + R_QUADS), type = rdu(r + R_TYPE) & 0xf;
			if (quads > 100 || at + R_HEAD + 32u * quads > length) { error = "TV camera with a bad quad count"; break; }
			if (type > 2) { error = "TV camera type that is not ported"; break; }
			set->at[i] = (uint16_t)at;
			if (quads) {   /* radius = the farthest quad corner, in the plane */
				float radius = 0.0f;
				for (uint32_t k = 0; k < 4 * quads; k++) {
					const float x = rdf(r + R_HEAD + 8 * k) - rdf(r + R_POS);
					const float z = rdf(r + R_HEAD + 8 * k + 4) - rdf(r + R_POS + 8);
					float sum = z * z;
					sum = x * x + sum;
					const float d = sqrtf(sum);
					if (d > radius) radius = d;
				}
				wrf(r + R_RADIUS, radius);
			}
			if (1.0f > rdf(r + R_P20)) wrf(r + R_P20, type == 0 ? 40.0f : 320.0f);
			if (type == 0) {
				if (1.0f > rdf(r + R_P18)) wrf(r + R_P18, 320.0f);
				if (1.0f > rdf(r + R_P1C)) wrf(r + R_P1C, 4000.0f);
			}
			if (type == 2 && rdf(r + R_P18) == 0.0f) wrf(r + R_P18, 0.5f);
			wrf(r + R_ZOOM, 0.0f);
			at += R_HEAD + 32u * quads;
		}
		if (!error) set->count = count;
	}
	if (why) *why = error;
	return !error;
}

/* tvcams.bin: "MTVC", u32 version 1, u32 circuits, u32 slots; per circuit char id[16], u32 slot; per slot
 * u32 offset, u32 length; then the node data. */
static const char *readSet(CamTvSet *set, FILE *file, const char *circuit)
{
	uint8_t head[16], row[20], entry[8];
	if (fread(head, 1, sizeof head, file) != sizeof head || memcmp(head, "MTVC", 4) || rdu(head + 4) != 1)
		return "tvcams.bin is not a version 1 camera file";
	const uint32_t circuits = rdu(head + 8), slots = rdu(head + 12);
	if (circuits > 4096 || slots > 4096) return "tvcams.bin has impossible counts";
	char name[16] = {0};
	if (!circuit || strlen(circuit) >= sizeof name) return "no circuit id";
	memcpy(name, circuit, strlen(circuit));
	uint32_t slot = slots;
	for (uint32_t i = 0; i < circuits && slot == slots; i++) {
		if (fread(row, 1, sizeof row, file) != sizeof row) return "tvcams.bin is cut short";
		if (!memcmp(row, name, sizeof name)) slot = rdu(row + 16);
	}
	if (slot >= slots) return "tvcams.bin has no cameras for this circuit";
	if (fseek(file, (long)(sizeof head + sizeof row * circuits + sizeof entry * slot), SEEK_SET) ||
	    fread(entry, 1, sizeof entry, file) != sizeof entry) return "tvcams.bin is cut short";
	static uint8_t node[CAM_TV_BYTES];
	const uint32_t length = rdu(entry + 4);
	if (length > sizeof node || fseek(file, (long)rdu(entry), SEEK_SET) || fread(node, 1, length, file) != length)
		return "tvcams.bin is cut short";
	const char *why = NULL;
	camTvSetLoad(set, node, length, &why);
	return why;
}

bool camTvRead(CamTvSet *set, const char *path, const char *circuit, const char **why)
{
	set->count = 0;
	FILE *file = fopen(path, "rb");
	const char *error = file ? readSet(set, file, circuit) : "tvcams.bin not in the pack";
	if (file) fclose(file);
	if (why) *why = error;
	return !error;
}

void camTvReset(CamTv *tv)
{
	const uint32_t random = tv->random;
	memset(tv, 0, sizeof *tv);
	tv->track.cur = tv->track.next = tv->track.prev = -1;
	tv->track.k = 0.4f;
	tv->track.damp = 0.6f;
	tv->random = random;
}

/* The tracker starts one velocity step behind the car. */
static void aim(CamTv *tv, const CamTvCar *car)
{
	for (int i = 0; i < 3; i++) {
		tv->track.target[i] = car->position[i];
		tv->track.vel[i] = car->velocity[i];
		tv->track.target[i] = tv->track.target[i] - tv->track.vel[i];
	}
}

static bool inRange(const uint8_t *r, const float car[3], float *distance2)
{
	const float radius = rdf(r + R_RADIUS);
	const float x = rdf(r + R_POS) - car[0], z = rdf(r + R_POS + 8) - car[2];
	if (distance2) {
		float sum = z * z;
		*distance2 = x * x + sum;
	}
	return radius > x && x > -radius && radius > z && z > -radius;
}

/* The first quad of the camera that holds the car becomes the selection. Only three corners are read. Type 5
 * (not on the disc) would skip its first quad. */
static void testQuads(CamTv *tv, const uint8_t *r, int camera, const float car[3])
{
	const uint32_t quads = rdu(r + R_QUADS);
	for (uint32_t j = rdu(r + R_TYPE) == 5; j < quads && tv->track.next == -1; j++) {
		const uint8_t *q = r + R_HEAD + 32 * j;
		const float x0 = rdf(q), z0 = rdf(q + 4), x1 = rdf(q + 8), z1 = rdf(q + 12), x2 = rdf(q + 16), z2 = rdf(q + 20);
		const float ax = x1 - x0, az = z1 - z0, bx = x2 - x1, bz = z2 - z1;
		float lenA = az * az, lenB = bz * bz;
		lenA = ax * ax + lenA;
		lenB = bx * bx + lenB;
		const float dx = car[0] - x0, dz = car[2] - z0;
		float a = az * dz, b = bz * dz;
		a = ax * dx + a;
		b = bx * dx + b;
		if (!(0.0f > a) && !(a > lenA) && !(0.0f > b) && !(b > lenB)) {
			tv->track.next = camera;
			tv->track.prev = (int32_t)j;
		}
	}
}

void camTvSelect(CamTv *tv, CamTvSet *set, bool tvOn, const CamTvCar *car)
{
	CamTvTrack *t = &tv->track;
	if (tvOn) {
		if (!tv->wasOn) aim(tv, car);
		tv->wasOn = 1;
	}
	t->cur = t->next;
	t->prev = -1;
	if (t->next == -1) aim(tv, car);
	else {
		const int current = t->next;
		const uint8_t *r = record(set, current);
		t->next = -1;
		if (inRange(r, car->position, NULL) && rdu(r + R_QUADS)) testQuads(tv, r, current, car->position);
	}
	float nearest = 1.0e10f;   /* 0x8c08081c: a camera without quads wins by distance */
	for (uint32_t i = 0; i < set->count && t->next == -1; i++) {
		const uint8_t *r = record(set, (int)i);
		float distance2;
		if (!inRange(r, car->position, &distance2)) continue;
		if (rdu(r + R_QUADS)) testQuads(tv, r, (int)i, car->position);
		else if (nearest > distance2) {
			t->next = (int32_t)i;
			nearest = distance2;
		}
	}
	for (uint32_t i = 0; i < set->count; i++)
		if ((rdu(record(set, (int)i) + R_TYPE) & 0xf) && (int32_t)i != t->next) wrf(record(set, (int)i) + R_LEAD, 0.0f);
}

/* The shared end of types 0 and 1: lead the car by its velocity. */
static void lead(CamObj *cam, const uint8_t *r, const CamTvCar *car)
{
	for (int i = 0; i < 3; i += 2) {
		const float v = car->velocity[i] * rdf(r + R_LEAD);
		cam->target[i] = 1.5f * v + cam->target[i];
	}
	for (int i = 0; i < 3; i += 2) cam->target[i] = cam->target[i] - car->velocity[i] * 2.5f;
}

static void clampLead(uint8_t *r)
{
	if (rdf(r + R_LEAD) > 1.0f) {
		wrf(r + R_LEAD, 1.0f);
		wrf(r + R_ZOOM, 0.0f);
	} else if (-0.5f > rdf(r + R_LEAD)) {
		wrf(r + R_LEAD, -0.5f);
		wrf(r + R_ZOOM, 0.0f);
	}
}

void camTvPose(CamTv *tv, CamTvSet *set, CamObj *cam, const CamTvCar *car, bool paused, int humans)
{
	CamTvTrack *t = &tv->track;
	const float *p = car->position;
	if (t->next == -1) {   /* no camera: look at the car from a 64-unit grid point above it */
		cam->eye[0] = (float)(((int32_t)p[0] >> 6) * 64);
		cam->eye[1] = p[1] + 2.0f;
		cam->eye[2] = (float)(((int32_t)p[2] >> 6) * 64);
		memcpy(cam->target, p, 12);
		return;
	}
	uint8_t *r = record(set, t->next);
	memcpy(cam->eye, r + R_POS, 12);
	if (t->cur != t->next) {
		for (int i = 0; i < 3; i++) {
			t->target[i] = p[i];
			t->vel[i] = car->velocity[i] * 0.5f;
			t->target[i] = t->target[i] - t->vel[i];
		}
		memcpy(cam->target, p, 12);
		if (flybyRand(&tv->random) % 3 == 0) {   /* one in three: a slow zoom in, with the spring look-at */
			tv->zoomOn = 1;
			tv->zoomRate = 0.0f;
			wrf(r + R_ZOOM, 10.0f);
		} else tv->zoomOn = 0;
	}
	cam->target[0] = p[0];
	cam->target[1] = p[1] + 0.3f;
	cam->target[2] = p[2];
	float d[3];
	for (int i = 0; i < 3; i++) d[i] = cam->eye[i] - cam->target[i];
	float sum = d[1] * d[1];
	sum = d[0] * d[0] + sum;
	sum = d[2] * d[2] + sum;
	cam->fov = sqrtf(sum);
	cam->f5c = 0.0f;
	cam->attach = 0;
	t->f0c = 0;
	switch (rdu(r + R_TYPE) & 0xf) {
	case 0:
		if (tv->zoomOn) {
			if (!paused && 0.25f > tv->zoomRate) tv->zoomRate = 0.05f * (0.25f - tv->zoomRate) + tv->zoomRate;
			cam->fov = cam->fov * rdf(r + R_ZOOM);
			if (!paused) wrf(r + R_ZOOM, tv->zoomRate * (rdf(r + R_P20) - rdf(r + R_ZOOM)) + rdf(r + R_ZOOM));
		} else cam->fov = cam->fov * rdf(r + R_P20);
		if (rdf(r + R_P18) > cam->fov) cam->fov = rdf(r + R_P18);
		else if (cam->fov > rdf(r + R_P1C)) cam->fov = rdf(r + R_P1C);
		clampLead(r);
		if (humans > 1) cam->fov = cam->fov * 2.0f;
		lead(cam, r, car);
		if (!tv->zoomOn) return;
		if (!paused) camTvTrack(t, p);
		memcpy(cam->target, t->target, 12);
		return;
	case 1:
		cam->fov = rdf(r + R_P20);
		clampLead(r);
		if (humans > 1) cam->fov = cam->fov * 2.0f;
		lead(cam, r, car);
		if (!paused) camTvTrack(t, p);
		memcpy(cam->target, t->target, 12);
		return;
	default: {   /* 2: part of the way from the car to the camera */
		const float w = rdf(r + R_P18);
		for (int i = 0; i < 3; i++) {
			const float rest = -w + 1.0f;
			const float far = cam->target[i] * rest;
			cam->eye[i] = w * cam->eye[i] + far;
		}
		cam->fov = rdf(r + R_P20);
		if (humans > 1) cam->fov = cam->fov * 2.0f;
		return;
	}
	}
}

void camTvStep(CamTv *tv, CamTvSet *set, CamChase *chase, CamObj cams[CAM_PLAYERS], const CamChaseIn *in,
               const CamTvCar *car, uint8_t *viewports)
{
	const int player = in->player;
	CamObj *block = &cams[player];
	const bool have = set && set->count;
	if (!have) chase->tvMode[player] = 0;
	camSelectMode(chase, block, block, player, 1, in->replayFlag);   /* no type 6 camera: never parked */
	if (have && block->update == CAM_UPDATE_TV) {
		chase->view[player] = 1;
		camTvPose(tv, set, block, car, in->paused != 0, in->humans);
	} else camChaseUpdate(chase, cams, block, in, viewports);
	if (have) camTvSelect(tv, set, chase->tvMode[player] != 0, car);   /* TVCAMERAS runs the whole race */
}
