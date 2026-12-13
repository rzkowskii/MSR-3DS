/* camera_flyby.h: the pre-race flyby of the original (MSR.BIN: PRESENTATION init 0x8c073f68, step 0x8c074246,
 * camera callback 0x8c074532, spline 0x8c074a58). Evidence: qa/evidence/E6-flyby-cameras-T5-checked.md. Pure C;
 * tools/check_flyby_cam.py runs this file against the original code, tools/test_camera_flyby.c tests it.
 * The camera records come from the pack's flyby.bin (tools/prepare_flyby_pack.py); nothing here holds one. */
#ifndef MSR_CAMERA_FLYBY_H
#define MSR_CAMERA_FLYBY_H
#include <stdbool.h>
#include <stdint.h>

#define FLYBY_SEGMENTS 3
#define FLYBY_CANDIDATES 10           /* Cam0..Cam9 */
/* The camera block's +0x58 is 640 instead of the chase camera's 320: tan of the half angle is halved. */
#define FLYBY_LENS_SCALE 0.5f

/* One spline record (type 0x26 node data, little endian). */
#define FLYBY_REC_SIZE     148        /* two control points, as every record on the disc */
#define FLYBY_REC_DURATION 0x20       /* u32, seconds */
#define FLYBY_REC_FLAGS    0x38       /* u32: 1 = run backwards, 4 = closed */
#define FLYBY_REC_COUNT    0x40       /* u32 control points */
#define FLYBY_REC_POINTS   0x44       /* 40-byte points: in[3], anchor[3], out[3], one word */

/* 0x8c074a58 with r6 = 1: writes out only when the local parameter is inside [0,1].
 * Returns 1 when written, 0 when out is left unchanged. */
int flybyEval(float out[3], const uint8_t *record, float u);
/* 0x8c02fc08: state = state*0x41c64e6d + 12345; returns bits 16..30. */
int flybyRand(uint32_t *state);
/* 0x8c074276..0x8c0742ea: three distinct numbers 0..9 for which available[n] is nonzero
 * (both Cam<n>S and Cam<n>E exist). Needs at least three, as the original does. */
void flybyPick(int cams[FLYBY_SEGMENTS], const uint8_t available[FLYBY_CANDIDATES], uint32_t *state);
/* 0x8c07433c..0x8c07445c: which shot runs at race time `now` (seconds since the race timer was zeroed) and
 * its parameter. Returns FLYBY_SEGMENTS when the flyby is over. */
int flybySegment(float now, const uint32_t duration[FLYBY_SEGMENTS], float *u);

typedef struct {
	uint8_t available[FLYBY_CANDIDATES];
	uint8_t rec[FLYBY_CANDIDATES][2][FLYBY_REC_SIZE];   /* [n][0] eye path "S", [n][1] look-at path "E" */
	float drawDistance;                                 /* the area's PresentationDrawDistance */
	int32_t cityGmt;                                    /* LOCATIONS.INI [CITY] GMT (flyby.bin v2, else 0) */
	char city[24];                                      /* LOCATIONS.INI [CITY] Name (v2, else "") */
	char area[32];                                      /* LOCATIONS.INI [AREA] Name (v2, else "") */
} FlybyRoute;

/* 0x8c07d7c0(hour, minute, -1): 12-hour city clock for the flyby caption (" 2.30pm", "12.00am"). */
char *flybyFormatClock(char out[12], int hour, int minute);

/* The circuit's records from flyby.bin. False with *why set when the file or the circuit is not usable;
 * *out is then not to be used. */
bool flybyRead(FlybyRoute *out, const char *path, const char *circuit, const char **why);

typedef struct {
	const FlybyRoute *route;   /* NULL: no flyby */
	bool active;
	int cams[FLYBY_SEGMENTS];
	int shot;
	uint32_t ticks, random;
	float eye[3], at[3];
} Flyby;

/* Race load and every restart: three new cameras, clock at zero. route NULL leaves the flyby off. */
void flybyStart(Flyby *f, const FlybyRoute *route);
/* One game tick of `step` seconds. aHeld is the A button's level, not a press (0x8c0743a8). True: the tick
 * belongs to the flyby and the race must not advance; false: over (or never started). */
bool flybyTick(Flyby *f, float step, bool aHeld);

#endif
