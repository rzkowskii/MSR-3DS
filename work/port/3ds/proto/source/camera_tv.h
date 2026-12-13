/* camera_tv.h: the trackside (TV) cameras of the original: record loader 0x8c07f3a0, camera selection
 * 0x8c080624 and mode function 0x8c07f884. The chase camera hands over to them 5 s after the finish (camera.c).
 * Ported for camera types 0, 1 and 2, the only ones on the disc (14,567 records in 262 route slots); a set with
 * another type is refused. Evidence: qa/evidence/V7-tv-cameras.md; oracle: tools/check_camera_tv.py.
 * Pure C, -ffp-contract=off. The records come from the pack's tvcams.bin (tools/prepare_flyby_pack.py). */
#ifndef MSR_CAMERA_TV_H
#define MSR_CAMERA_TV_H
#include "camera.h"
#include <stdbool.h>
#include <stddef.h>

#define CAM_TV_MAX 128                /* the disc has at most 101 in one route */
#define CAM_TV_BYTES 12288            /* and at most 9928 bytes */
/* The CAMERA render's focal length in TV mode is camera +0x58 x [0x8c10a034] = 3.0, in the 640-wide picture
 * whose race focal length is 480 (0x8c01cf4c..0x8c01cfb4). Scale of the race lens' half-tangents: */
#define CAM_TV_LENS_SCALE(fov) (480.0f / (3.0f * (fov)))

typedef struct {
	uint8_t data[CAM_TV_BYTES];       /* node data as loaded: u32 count, then records of 0x34 + 32 x quads bytes */
	uint32_t count;
	uint16_t at[CAM_TV_MAX];
} CamTvSet;

/* The loader: radius from the quads, per-type defaults, zoom speed 0. False: *why says what is unusable. */
bool camTvSetLoad(CamTvSet *set, const uint8_t *node, size_t length, const char **why);
/* The circuit's set from the pack's tvcams.bin. */
bool camTvRead(CamTvSet *set, const char *path, const char *circuit, const char **why);

typedef struct {
	CamTvTrack track;     /* 0x8c53bb40: cur = last frame's camera, next = selected, prev = its quad */
	int32_t wasOn;        /* 0x8c53bc04 */
	int32_t zoomOn;       /* 0x8c1146b4 */
	float zoomRate;       /* 0x8c1146b8 */
	uint32_t random;      /* 0x8c114888, the original's shared generator */
} CamTv;

typedef struct {
	const float *position;   /* car record +0x30 */
	const float *velocity;   /* car record +0x40 */
} CamTvCar;

void camTvReset(CamTv *tv);   /* loader's reset of one player's tracker; random is kept */
/* TVCAMERAS render 0x8c080624 for one player: keep the current camera while one of its quads holds the car,
 * else the first in range whose quad does. tvOn is the player's TV flag. */
void camTvSelect(CamTv *tv, CamTvSet *set, bool tvOn, const CamTvCar *car);
/* Mode function 0x8c07f884: eye, target and +0x58 of the camera block for the selected camera. */
void camTvPose(CamTv *tv, CamTvSet *set, CamObj *cam, const CamTvCar *car, bool paused, int humans);

/* One camera step of a one-player race with the hand-over: CAMERA render's chase/TV choice, the mode function,
 * then TVCAMERAS' selection. set NULL or empty: the chase camera only, and the TV flag stays off. At a race load
 * or restart, load the set again and call camTvReset. */
void camTvStep(CamTv *tv, CamTvSet *set, CamChase *chase, CamObj cams[CAM_PLAYERS], const CamChaseIn *in,
               const CamTvCar *car, uint8_t *viewports);

#endif
