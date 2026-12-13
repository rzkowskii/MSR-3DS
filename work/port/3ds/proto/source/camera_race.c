/* camera_race.c: see camera_race.h. */
#include "camera_race.h"
#include <math.h>
#include <string.h>

static int32_t raceView = CAM_RACE_VIEW_BEHIND;
static bool raceExtraView = false;
static float raceProjYScale = CAM_PIXEL_ASPECT;

void camRaceSetProjYScale(float yScale)
{
	raceProjYScale = (yScale > 0.1f && isfinite(yScale)) ? yScale : CAM_PIXEL_ASPECT;
}

float camRaceProjYScale(void)
{
	return raceProjYScale;
}

float camRaceTanY(void)
{
	return 240.0f / (CAM_FOCAL_LINES * raceProjYScale);
}

float camRaceFovY(void)
{
	return 2.0f * atanf(camRaceTanY());
}

float camRaceAspect(void)
{
	return CAM_RACE_TAN_X / camRaceTanY();
}

void camRaceSelectRetail(int defaultCamera, int lastCamera)
{
	int v = defaultCamera == -1 ? lastCamera : defaultCamera;
	if (v < 0) v = CAM_RACE_VIEW_BEHIND;
	if (v >= CAM_RACE_VIEWS) v = CAM_RACE_VIEWS - 1;
	raceView = v;
}

void camRaceSelect(bool hoverDefault)
{
	camRaceSelectRetail(hoverDefault ? CAM_RACE_VIEW_HOVER : CAM_RACE_VIEW_BEHIND, CAM_RACE_VIEW_BEHIND);
}

void camRaceSetExtraView(bool enabled)
{
	raceExtraView = enabled;
	if (!enabled && raceView >= CAM_RACE_VIEWS) raceView = CAM_RACE_VIEWS - 1;
}

void camRaceSetView(int view)
{
	const int maxView = raceExtraView ? CAM_RACE_VIEWS : CAM_RACE_VIEWS - 1;
	if (view < 0) view = 0;
	if (view > maxView) view = maxView;
	raceView = view;
}

int camRaceView(void)
{
	return raceView;
}

const char *camRaceName(void)
{
	/* The original's DEFAULT CAMERA choices for views 0..4 (table 0x8c112c70, qa/evidence/E12),
	 * plus view 5 unlocked by the ADJCAM cheat (0x8c1ac398, qa/evidence/E21). */
	static const char *const names[CAM_RACE_VIEWS + 1] = {"Bumper", "In-car", "Behind", "Chase", "Hover", "Custom"};
	return names[(raceView >= 0 && raceView <= CAM_RACE_VIEWS) ? raceView : CAM_RACE_VIEW_BEHIND];
}

bool camRaceCycle(void)
{
	/* The original steps forwards with one d-pad direction and back with another. The port has one camera
	 * button, so the forward step wraps from the last view to the first. */
	const int maxView = raceExtraView ? CAM_RACE_VIEWS : CAM_RACE_VIEWS - 1;
	if (raceView >= maxView) {
		raceView = 0;
	} else {
		int32_t tv = 0;
		const CamViewIn in = {.padBits = 1, .extraView = raceExtraView ? 1 : 0};
		camViewControl(&raceView, &tv, &in);
	}
	return raceView == CAM_RACE_VIEW_HOVER;
}

bool camRaceStep(int dir)
{
	int32_t tv = 0;
	const CamViewIn in = {.padBits = dir > 0 ? 1 : dir < 0 ? 2 : 0, .extraView = raceExtraView ? 1 : 0};
	camViewControl(&raceView, &tv, &in);
	return raceView == CAM_RACE_VIEW_HOVER;
}

bool camRaceReplayStep(int dir, int *tvMode)
{
	int32_t tv = tvMode ? *tvMode : 0;
	const CamViewIn in = {.padBits = dir > 0 ? 1 : dir < 0 ? 2 : 0, .replayFlag = 1};
	camViewControl(&raceView, &tv, &in);
	if (tvMode) *tvMode = (int)tv;
	return tv != 0;
}

float camMirrorBiasScale(bool lowDetail, int carCount)
{
	if (!lowDetail || carCount < 3) return 1.0f;
	const float s = 1.0f - (float)(carCount - 2) * 0.0625f;
	return s < 0.25f ? 0.25f : s;
}

/* The render pass reverses the viewing direction about the eye (0x8c01d632..0x8c01d68e, attached look-back). */
static void reflectTarget(const float eye[3], float at[3])
{
	for (int i = 0; i < 3; i++) at[i] = 2.0f * eye[i] - at[i];
}

void camRaceFrame(const CamObj *cam, float drop, const float car[3], const ControlsFrame *look,
                  float eye[3], float at[3])
{
	/* Before the first camera tick after start or restart, camChaseInit leaves eye and target at (0,0,0).
	 * Keep the caller's fallback behind-car pose instead of drawing from the world origin. */
	const bool camReady = cam && (cam->eye[0] != 0.0f || cam->eye[1] != 0.0f || cam->eye[2] != 0.0f ||
	                              cam->target[0] != 0.0f || cam->target[1] != 0.0f || cam->target[2] != 0.0f);
	const bool attached = camReady && cam->mode == 2;
	const bool trackside = camReady && cam->update == CAM_UPDATE_TV;
	if (camReady) {
		for (int i = 0; i < 3; i++) {
			eye[i] = cam->eye[i];
			at[i] = cam->target[i];
		}
		if (!trackside) eye[1] -= drop;   /* a trackside camera stands where its record says */
		at[1] -= drop;
		if (attached && cam->lookBack) reflectTarget(eye, at);
	}
	if (!look || trackside) return;
	/* With a retail camera, look-behind is part of the camera step itself. */
	if (camReady && look->lookBack) return;
	if (!look->lookBack && look->lookYaw == 0.0f && look->lookPitch == 0.0f) return;
	/* C-stick look: a New 3DS addition, not an original camera. Push right = look right (screen right is
	 * forward x up). */
	const float angle = look->lookBack ? 3.14159265f : -look->lookYaw * 2.0f;
	const float c = cosf(angle), s = sinf(angle);
	if (attached) {
		/* Turn the view about the eye: an orbit would pass through the car. */
		const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
		at[0] = eye[0] + dx * c + dz * s;
		at[1] = eye[1] + dy + 0.5f * look->lookPitch * sqrtf(dx * dx + dz * dz);
		at[2] = eye[2] - dx * s + dz * c;
		return;
	}
	const float ox = eye[0] - car[0], oz = eye[2] - car[2];
	const float height = eye[1] + (look->lookBack ? 0.0f : look->lookPitch * 3.0f);
	eye[0] = car[0] + ox * c + oz * s;
	/* Full pitch must not put the chase camera below the car's road height. */
	eye[1] = height < car[1] + 0.35f ? car[1] + 0.35f : height;
	eye[2] = car[2] - ox * s + oz * c;
	at[0] = car[0];
	at[1] = car[1] + 0.8f;
	at[2] = car[2];
}

bool camRaceMirrorStep(CamChase *s, CamObj cams[CAM_PLAYERS], const CamChaseIn *mainIn, bool enabled)
{
	if (!enabled || mainIn->finished || cams[0].mode != 2) {
		cams[1].mode = 0;
		return false;
	}
	CamObj *mirror = &cams[1];
	mirror->mode = 3;
	CamChaseIn in = *mainIn;
	in.player = 1;
	uint8_t viewports = 2;
	camChaseUpdate(s, cams, mirror, &in, &viewports);
	camFinishFrame(mirror);
	return true;
}

void camRaceMirrorPose(const CamObj *mirror, float drop, float eye[3], float at[3])
{
	for (int i = 0; i < 3; i++) {
		eye[i] = mirror->eye[i];
		at[i] = mirror->target[i];
	}
	eye[1] -= drop;
	at[1] -= drop;
	/* The mirror viewport (0x8c01d694..0x8c01d6ee) turns the heading round and levels it: forward (-x, 0, -z). */
	at[0] = 2.0f * eye[0] - at[0];
	at[1] = eye[1];
	at[2] = 2.0f * eye[2] - at[2];
}
