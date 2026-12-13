/* camera_race.h: what the race does with the retail camera of camera.c: view cycle, field of view, the final
 * eye/target, the C-stick look and the rear-mirror camera. Pure C (tools/test_race_camera.c).
 * Evidence: qa/evidence/V7-camera-projection-and-mirror.md. */
#ifndef MSR_CAMERA_RACE_H
#define MSR_CAMERA_RACE_H
#include "camera.h"
#include "controls.h"
#include <stdbool.h>

/* The five race views of the retail view control (indices into camRetailPresets). A sixth exists behind
 * flag 0x8c1ac398, whose meaning is unknown; it is not offered. */
#define CAM_RACE_VIEWS 5
#define CAM_RACE_VIEW_BEHIND 2 /* the original's new-profile default (qa/evidence/E12) */
#define CAM_RACE_VIEW_HOVER 4

/* One-player race projection of the original: 640x480 image, focal length 320 * 1.5, vertical scale 0.9
 * (qa/evidence/E-Q2-reference-memory.md section 1). Under D14 (docs/DECISIONS.md, V14), the 400x240 (5:3)
 * top screen keeps the exact vertical field of view and widens horizontal tan_x in proportion (400/320 = 5/4)
 * so the centred 320x240 middle matches the original 4:3 frame with zero stretch and the 40 px side bands
 * show real extra world geometry. */
#define CAM_FOCAL_LINES 480.0f
#define CAM_PIXEL_ASPECT 0.9f
#define CAM_RACE_TAN_X_4X3 (320.0f / CAM_FOCAL_LINES)                   /* 0.666667 (original 4:3 middle) */
#define CAM_RACE_TAN_X (400.0f / CAM_FOCAL_LINES)                       /* 0.833333 (D14 5:3 top screen) */
#define CAM_RACE_TAN_Y (240.0f / (CAM_FOCAL_LINES * CAM_PIXEL_ASPECT))  /* 0.555556 */
/* Rear mirror of the original: 192x64 pixels centred, 32 lines from the top of the 640x480 picture, focal length
 * 160, and left-right reversed like a real mirror (qa/evidence/V7-camera-projection-and-mirror.md section 3). */
#define CAM_MIRROR_TAN_Y (32.0f / 160.0f)
#define CAM_MIRROR_ASPECT 3.0f
/* On the top screen under D14 uniform 0.5x scaling (640x480 -> 320x240 centred inside 400x240, exact 3:1 aspect). */
#define CAM_MIRROR_SCREEN_W 96
#define CAM_MIRROR_SCREEN_H 32
#define CAM_MIRROR_SCREEN_TOP 16

/* Vertical field of view in radians and the projection's aspect ratio (1.5 at NTSC 0.9: exact D14 5:3 shape
 * with zero horizontal stretch; the centred 320x240 region has the original's 4:3 aspect 1.2). */
float camRaceFovY(void);
float camRaceTanY(void);
float camRaceAspect(void);
/* Vertical projection scale (0x8c10a01c, default 0.9f; modified by SILLY/WIDE/BUBBLE cheats, E21). */
void camRaceSetProjYScale(float yScale);
float camRaceProjYScale(void);

/* The session's view choice. hoverDefault is the profile's "Default camera  Hover". */
void camRaceSelect(bool hoverDefault);
/* Original race-init camera choice (0x8c03b728): defaultCamera -1 uses lastCamera, else 0..4, clamped. */
void camRaceSelectRetail(int defaultCamera, int lastCamera);
void camRaceSetExtraView(bool enabled);
void camRaceSetView(int view);
int camRaceView(void);
const char *camRaceName(void);
/* One press of the camera button: the next view, wrapping to the first. Returns true on the Hover view. */
bool camRaceCycle(void);

/* The original's two camera directions (0x8c07784c): +1 a view farther out, -1 closer, no wrap in a race.
 * Returns true on the Hover view. */
bool camRaceStep(int dir);
/* Replay camera toggle (0x8c07784c with replay=1): steps/toggles trackside TV mode for V15. */
bool camRaceReplayStep(int dir, int *tvMode);
/* MIRROR BIAS (0x8c01cc20:528..649, G+0x3334): main viewport draw-distance scale when lowDetail && carCount >= 3. */
float camMirrorBiasScale(bool lowDetail, int carCount);

/* Final eye and target of the frame. eye/at enter with the port's fallback pose and are replaced when a retail
 * camera is given (drop = height of the car record above the drawn car). look may be NULL (no C-stick).
 * car = drawn car position. */
void camRaceFrame(const CamObj *cam, float drop, const float car[3], const ControlsFrame *look,
                  float eye[3], float at[3]);

/* Rear-mirror camera: viewport 1 of the retail one-player race (block 1, mode 3). Call once per camera step
 * after the main update; mainIn is that update's input. Returns true while the mirror is shown (attached views,
 * race not finished). */
bool camRaceMirrorStep(CamChase *s, CamObj cams[CAM_PLAYERS], const CamChaseIn *mainIn, bool enabled);
/* Eye and target of the rear view from block 1. */
void camRaceMirrorPose(const CamObj *mirror, float drop, float eye[3], float at[3]);

#endif
