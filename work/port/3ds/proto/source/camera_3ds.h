/* camera_3ds.h: the console side of the race cameras: the analogue C-stick and the rear-mirror render pass. */
#ifndef MSR_CAMERA_3DS_H
#define MSR_CAMERA_3DS_H
#include "camera.h"
#include "controls.h"
#include "render_frame.h"
#include <3ds.h>
#include <citro3d.h>

/* New 3DS C-stick sample; zero on an old 3DS or when live is false. */
circlePosition camCstick(bool live);

/* The race projection for the top screen (camera_race.h). logIt writes the CAMERA lens line to msr.log. */
void camRaceProjection(C3D_Mtx *projection, float nearZ, float farZ, bool logIt);

/* The pre-race flyby (camera_flyby.h) and the trackside cameras (camera_tv.h) of a race on the 3DS. Open once at
 * race load: reads the circuit's cameras from the pack's flyby.bin and tvcams.bin and starts the flyby; without a
 * file the log says why and that feature is off. flybyAllowed is false for test and benchmark runs and Free
 * Drive. Restart on every race restart. */
void camFlybyOpen(const char *flybyPath, const char *tvPath, const char *circuit, bool flybyAllowed);
void camFlybyRestart(void);
/* One camera step of the race, in place of camChaseUpdate: after the finish the chase camera hands over to the
 * trackside cameras. car is the simulated car record. */
void camTvTick(CamChase *chase, CamObj cams[CAM_PLAYERS], const CamChaseIn *in, const unsigned char *car,
               uint8_t *viewports);
/* On the results page the port's simulation is stopped: true when a 30 Hz camera step is due, so that the
 * hand-over still happens. Always false without trackside cameras. */
bool camTvResultsStep(bool onResults, float frameSeconds);
/* One game tick; true: it is the flyby's, the race does not advance. */
bool camFlybyTick(float step, bool aHeld);
bool camFlybyActive(void);
int camFlybyShot(void);
/* Caption metadata from flyby.bin v2 (empty strings / 0 on v1 or when inactive). */
const char *camFlybyCity(void);
const char *camFlybyArea(void);
int32_t camFlybyCityGmt(void);
float camFlybyDrawDistance(void);
bool camTvActive(void);
/* Each frame, on the filled RenderFrame: the flyby's camera, and no cars, shadows or mirror, as the original
 * draws none; and the frame's lens (flyby, trackside camera or race). */
void camFlybyScene(RenderFrame *scene);
/* Camera +0x58 of the drawn view (320 chase, the flyby's 640, a trackside camera's own): the car detail levels
 * (0x8c038824) scale their distances by 320 / this. */
float camDetailZoom(void);

/* Host harness probes (host/t6_camera_check.py), to stderr and silent without MSR_HOST_CAMLOG (the race log's queue
 * drops lines when the host runs faster than real time): the camera's state after each
 * camera step, and what the pad did to the car and the view in a drawn frame. */
void camProbeTick(const CamChase *chase, bool go);
void camProbeFrame(const ControlsFrame *pad, const unsigned char *carRecord, float carX, float carY, float carZ,
                   float carYaw, float speed, C3D_FVec eye, C3D_FVec at, bool ownCarDrawn);

/* The rear mirror follows the profile's MIRROR setting (default OFF, E12), overridden by sdmc:/3ds/msr3ds/mirror.txt
 * when present ('1' forces on, '0' forces off). Call camMirrorSetProfile before renderFrameSetup / camMirrorOpen. */
void camMirrorSetProfile(bool on, bool lowDetail);
bool camMirrorLowDetail(void);
void camMirrorOpen(bool allowed, int uProjection, int uModelView, int uUvScale);
bool camMirrorOn(void);
void camMirrorClose(void);

/* Draws the world for the mirror's camera. sky has the longer far plane. */
typedef void (*CamMirrorWorld)(const C3D_Mtx *view, const C3D_Mtx *projection, const C3D_Mtx *sky,
                               C3D_FVec eye, void *user);
/* Freeze one camera for CPU selection before FrameBegin and the matching rear pass inside the frame. */
typedef struct { C3D_Mtx view, lens, sky; C3D_FVec eye, at; } CamMirrorView;
void camMirrorPrepare(CamMirrorView *out, const CamObj *cam, float drop);
/* cam == NULL hides the mirror. */
void camMirrorDraw(const CamMirrorView *cam, u32 clearColour, bool flushRanges, CamMirrorWorld world, void *user);
/* After the main 3D pass, on the top target: composite the mirror picture. Restores the 3D defaults. */
void camMirrorShow(void);
/* Flush what is drawn so far into the mirror target and clear only its depth (the Sky/Horizon pass uses the 10000 m lens,
 * the city pass the 900 m lens). Only valid inside the CamMirrorWorld callback. */
void camMirrorDepthClear(bool flushRanges);

#endif
