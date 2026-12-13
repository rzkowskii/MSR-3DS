/* camera.c: clean-room port of the retail race camera. See camera.h and lanes/3.5/README.md.
 * Each function names the retail routine it reproduces; the oracle differential test
 * lanes/3.5/tools/check_camera.py runs the retail code and this port on the same inputs. */
#include "camera.h"
#include <math.h>
#include <string.h>

#define F(u) camBits(u)
static float camBits(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

/* MSR.BIN 0x8c1143fc..0x8c1145c3 (6 x 0x4c). */
const CamPreset camRetailPresets[CAM_VIEWS] = {
	{{0.0f, 0.1f, -1.0f}, {0.0f, 0.1f, -2.0f}, {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}}, 1},
	{{0.0f, 0.8f, -1.0f}, {0.0f, 0.8f, -2.0f}, {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}}, 1},
	{{0.0f, 1.3f, 4.7f}, {0.0f, 1.2f, 2.0f}, {{1, 1, 1}, {1, 1, 0.8f}, {1, 1, 0.5f}, {1, 1, 1.3f}}, 0},
	{{0.0f, 1.7f, 5.0f}, {0.0f, 1.0f, 2.0f}, {{1, 1, 1}, {1, 1, 0.8f}, {1, 1, 0.5f}, {1, 1, 1.3f}}, 0},
	{{0.0f, 2.5f, 6.0f}, {0.0f, 1.7f, 2.0f}, {{1, 1, 1}, {1, 1, 0.8f}, {1, 1, 0.5f}, {1, 1, 1.3f}}, 0},
	{{0.0f, 3.0f, 6.0f}, {0.0f, 1.2f, 2.0f}, {{1, 1, 1}, {1, 1, 0.8f}, {1, 1, 0.5f}, {1, 1, 1.3f}}, 0},
};
const float camRetailFovZoom[CAM_ZOOMS] = {1.5f, 1.2f, 0.8f, 2.0f};

/* FIPR as the oracle models it: sequential single-precision sum, w lanes = 0. */
static float fipr3(const float a[3], const float b[3])
{
	float s = 0.0f;
	s = s + a[0] * b[0];
	s = s + a[1] * b[1];
	s = s + a[2] * b[2];
	s = s + 0.0f * 0.0f;
	return s;
}

void camNormalize(float dst[3], const float src[3])
{
	float len = sqrtf(fipr3(src, src));
	float inv = 1.0f / len;
	dst[2] = src[2] * inv;
	dst[1] = src[1] * inv;
	dst[0] = src[0] * inv;
}

float camDot(const float a[3], const float b[3]) { return fipr3(a, b); }

void camOrtho(float dst[3], const float up[3], const float fwd[3])
{
	for (int i = 0; i < 3; i++) {
		float d = fipr3(up, fwd); /* retail recomputes the dot before each lane */
		float u = up[i];
		dst[i] = u - fwd[i] * d;
	}
}

void camCross(float dst[3], const float a[3], const float b[3])
{
	float x = a[1] * b[2] - b[1] * a[2];
	float y = a[2] * b[0] - b[2] * a[0];
	float z = a[0] * b[1] - b[0] * a[1];
	dst[0] = x;
	dst[1] = y;
	dst[2] = z;
}

void camRotate(float dst[3], const float m[16], const float v[3])
{
	float x = m[0] * v[0], y = m[1] * v[0], z = m[2] * v[0];
	x = v[1] * m[4] + x;
	y = v[1] * m[5] + y;
	z = v[1] * m[6] + z;
	x = v[2] * m[8] + x;
	y = v[2] * m[9] + y;
	z = v[2] * m[10] + z;
	dst[0] = x;
	dst[1] = y;
	dst[2] = z;
}

void camBasisFromForward(float m[16], const float fwd[3])
{
	static const float up[3] = {0.0f, 1.0f, 0.0f}; /* 0x8c0f0ff0 */
	camNormalize(&m[8], fwd);
	camOrtho(&m[4], up, &m[8]);
	camNormalize(&m[4], &m[4]);
	camCross(&m[0], &m[4], &m[8]);
}

void camLookAt(float m[16], const float eye[3], float target[3], const float up[3])
{
	target[0] = target[0] - eye[0];
	target[1] = target[1] - eye[1];
	target[2] = target[2] - eye[2];
	camNormalize(&m[8], target);
	camOrtho(&m[4], up, &m[8]);
	camNormalize(&m[4], &m[4]);
	camCross(&m[0], &m[4], &m[8]);
	memcpy(&m[12], eye, 12);
}

int camWithinRange(const CamObj *cam, const float p[3], float radius)
{
	/* Retail compares radius^2 with 3*dx^2 using only the x axis. */
	float dx = p[0] - cam->eye[0];
	float dx2 = dx * dx;
	float t = dx2 + dx2;
	t = t + dx2;
	return radius * radius > t;
}

void camObjInit(CamObj *cam)
{
	static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}; /* 0x8c097668 leaves +0x3c = 0 */
	memcpy(cam->m, identity, sizeof identity);
	cam->mode = 0;
	cam->update = CAM_UPDATE_NONE;
	cam->eye[0] = cam->eye[1] = cam->eye[2] = 0.0f;
	cam->target[0] = cam->target[1] = cam->target[2] = 0.0f;
	cam->fov = 320.0f;
	cam->f5c = 0.0f;
	cam->attach = 0;
	cam->lookBack = 0;
}

void camChaseInit(CamChase *s, CamObj cams[CAM_PLAYERS])
{
	static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}; /* 0x8c097668 leaves +0x3c = 0 */
	for (int i = 0; i < CAM_SLOTS; i++) {
		s->gain[i] = F(0x3f59999a); /* 0.85 */
		s->finishCount[i] = 0;
	}
	for (int i = 0; i < CAM_PLAYERS; i++) {
		memcpy(s->smooth[i], identity, sizeof identity);
		s->smooth[i][13] = -10000.0f; /* sentinel: copy the car matrix on the first step */
	}
	for (int i = 0; i < CAM_PLAYERS; i++) {
		camObjInit(&cams[i]);
		cams[i].update = CAM_UPDATE_CHASE;
		const CamPreset *p = &s->presets[s->view[i]];
		if (p->attached) {
			s->eyeOff[i][0] = p->eye[0];
			s->eyeOff[i][1] = p->eye[1];
			s->eyeOff[i][2] = p->eye[2];
		} else {
			s->eyeOff[i][0] = 0.0f;
			s->eyeOff[i][1] = 2.0f;
			s->eyeOff[i][2] = 10.0f;
		}
	}
}

void camChaseReset(CamChase *s, const float *carMatrices[], int carCount)
{
	for (int i = 0; i < carCount && i < 2; i++) {
		const CamPreset *p = &s->presets[s->view[i]];
		float eye[3] = {p->eye[0], p->eye[1], p->eye[2]};
		eye[0] = eye[0] * 5.0f;
		eye[1] = eye[1] * 5.0f;
		eye[2] = eye[2] * 5.0f;
		float tgt[3] = {p->target[0], p->target[1], p->target[2]};
		float fwd[3], basis[16];
		camNormalize(fwd, &carMatrices[i][8]);
		camBasisFromForward(basis, fwd);
		camRotate(s->eyeOff[i], basis, eye);
		camRotate(s->tgtOff[i], basis, tgt);
	}
}

void camChaseUpdate(CamChase *s, CamObj cams[CAM_PLAYERS], CamObj *cam, const CamChaseIn *in,
                    uint8_t *viewports)
{
	const int idx = in->player, slot = in->carSlot;
	float *sm = s->smooth[idx];
	const float *car = in->carMatrix;
	const float k90 = F(0x3f666666); /* 0.9 */

	if (!(sm[13] > -10000.0f)) memcpy(sm, car, 64);
	if (!in->paused) {
		if (s->tvMode[idx] == 0) cam->fov = 320.0f;
		if (in->finished) {
			s->gain[slot] = s->gain[slot] * k90;
			s->view[idx] = 2;
			cams[idx].mode = 0;
			if (*viewports == 2 && in->humans == 1 && cams[1].mode == 3) *viewports = 1;
			s->finishCount[slot] += 1;
			if ((float)s->finishCount[slot] > in->tickRate * 5.0f) s->tvMode[idx] = 1;
		} else {
			memcpy(sm, car, 64);
		}
		for (int i = 0; i < 3; i++) {
			float d = car[12 + i] - sm[12 + i];
			sm[12 + i] = s->gain[slot] * d + sm[12 + i];
		}
	}
	if (cam->mode == 3) s->curView = 1;
	else s->curView = in->humans > 1 ? s->view[idx] : s->view[0];

	const CamPreset *p = &s->presets[s->curView];
	float eyeL[3] = {p->eye[0], p->eye[1], p->eye[2]};
	float tgtL[3] = {p->target[0], p->target[1], p->target[2]};
	const float *sc = p->zoom[s->zoom];
	for (int i = 0; i < 3; i++) eyeL[i] = eyeL[i] * sc[i];
	for (int i = 0; i < 3; i++) tgtL[i] = tgtL[i] * sc[i];
	if (cam->mode != 3) {
		if (p->attached) {
			cam->mode = 2;
			cam->attach = in->carHandle;
		} else {
			cam->mode = 0;
			cam->attach = 0;
		}
	}
	if (!in->paused) {
		cam->lookBack = 0;
		if (in->lookBackHeld && !in->finished) {
			eyeL[2] = -eyeL[2];
			cam->lookBack = 1;
		}
	}
	s->view[idx] = s->curView;

	float eyeN[3], tgtN[3];
	camRotate(eyeN, sm, eyeL);
	camRotate(tgtN, sm, tgtL);
	if (s->curView != 0) {
		float fwd[3], basis[16];
		camNormalize(fwd, &sm[8]);
		camBasisFromForward(basis, fwd);
		camRotate(eyeN, basis, eyeL);
		camRotate(tgtN, basis, tgtL);
	}
	float a[3];
	if (!in->blendAltOn) a[0] = a[1] = a[2] = k90;
	else { a[0] = s->blendAlt[0]; a[1] = s->blendAlt[1]; a[2] = s->blendAlt[2]; }
	float e[3], t[3];
	for (int i = 0; i < 3; i++) {
		float b = 1.0f - a[i];
		e[i] = a[i] * s->eyeOff[idx][i] + eyeN[i] * b;
		t[i] = a[i] * s->tgtOff[idx][i] + tgtN[i] * b;
	}
	if (!in->paused) {
		memcpy(s->eyeOff[idx], e, 12);
		memcpy(s->tgtOff[idx], t, 12);
	}
	if (cam->mode != 3) {
		memcpy(eyeN, e, 12);
		memcpy(tgtN, t, 12);
	}
	for (int i = 0; i < 3; i++) cam->eye[i] = eyeN[i] + sm[12 + i];
	for (int i = 0; i < 3; i++) cam->target[i] = tgtN[i] + sm[12 + i];
}

void camSelectMode(CamChase *s, CamObj *block, const CamObj *table, int player, int tvSlotNotParked,
                   int replayFlag)
{
	/* 0x8c080a36: the table camera is a TV camera that is not parked. */
	int tvActive = table->update == CAM_UPDATE_TV && tvSlotNotParked;
	if (s->tvMode[player] == 0) {
		if (tvActive) {
			block->update = CAM_UPDATE_CHASE;
			if (replayFlag) s->view[player] = 1;
		}
	} else if (!tvActive) {
		block->update = CAM_UPDATE_TV;
		block->attach = 0;
	}
}

void camFinishFrame(CamObj *cam)
{
	static const float up[3] = {0.0f, -1.0f, 0.0f}; /* 0x8c0f059c */
	if (cam->eye[0] == cam->target[0] && cam->eye[1] == cam->target[1] && cam->eye[2] == cam->target[2]) {
		cam->target[1] = cam->target[1] + 10.0f;
	} else if (cam->update == CAM_UPDATE_NONE) {
		cam->target[0] = cam->target[1] = cam->target[2] = 0.0f;
		cam->eye[0] = 0.0f;
		cam->eye[1] = 10.0f;
		cam->eye[2] = 0.0f;
	}
	memcpy(&cam->m[12], cam->eye, 12); /* camSetPos 0x8c01d8a8 */
	float tgt[3];
	memcpy(tgt, cam->target, 12);
	camLookAt(cam->m, cam->eye, tgt, up);
}

float camFovStep(float current, float target)
{
	float r = current * F(0x3f4ccccd); /* 0.8 */
	return F(0x3e4ccccc) * target + r; /* 0.2 */
}

int camViewControl(int32_t *view, int32_t *tvMode, const CamViewIn *in)
{
	int v = *view, act = 0;
	if (in->padBits & 2) {
		if (*tvMode == 0) {
			if (v > 0) {
				v--;
				if (v < 2) act = CAM_VIEW_MIRROR_ON;
			} else if (in->replayFlag && !in->lockFlag) {
				*tvMode = 1;
			}
		}
	} else if (in->padBits & 1) {
		if (*tvMode == 0) {
			int max = in->extraView ? 5 : 4;
			if (v >= max) {
				if (in->replayFlag) *tvMode = 1;
			} else {
				v++;
				if (v > 1) act = CAM_VIEW_MIRROR_OFF;
			}
		} else if (!in->lockFlag) {
			*tvMode = 0;
		}
	} else if (in->padBits & 4) {
		if (*tvMode == 0) {
			if (v > 0) {
				v--;
				if (v < 2) act = CAM_VIEW_MIRROR_ON;
			} else if (in->replayFlag && !in->lockFlag) {
				act = CAM_VIEW_MIRROR_OFF;
				v = 4;
			}
		}
	}
	*view = v;
	return act;
}

void camTvTrack(CamTvTrack *t, const float carPos[3])
{
	float d[3];
	for (int i = 0; i < 3; i++) t->target[i] = t->target[i] + t->vel[i];
	for (int i = 0; i < 3; i++) d[i] = carPos[i] - t->target[i];
	for (int i = 0; i < 3; i++) t->vel[i] = t->k * d[i] + t->vel[i];
	for (int i = 0; i < 3; i++) t->vel[i] = t->vel[i] * t->damp;
}
