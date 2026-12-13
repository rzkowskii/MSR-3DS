/* camera.h: clean-room port of the retail race camera (MSR.BIN, Dreamcast USA Rev A).
 *
 * Retail structure (lanes/3.5/README.md has the full decode with addresses):
 *  - Race task list 0x8c10a910 entry 3 CAMERA {init 0x8c01cb38, render 0x8c01cc20, shutdown 0x8c01d810}.
 *    The camera runs in the RENDER pass: each rendered frame it calls the current camera
 *    object's mode function (+0x6c), repairs a degenerate eye/target and builds the view basis.
 *  - Entry 13 TEST_AREA init 0x8c077c68 initialises the chase state and installs the chase mode
 *    0x8c0780b4 in the four per-player camera blocks 0x8c53b87c (stride 0x70).
 *  - Entry 10 TVCAMERAS {init 0x8c0805be, render 0x8c080624, update 0x8c080a10 (empty),
 *    shutdown 0x8c080a18}; TV mode function 0x8c07f884 (decode status in README; not ported here).
 *  - View cycling lives in PANELS update 0x8c077428 (0x8c0777f4..0x8c077990).
 *
 * All float arithmetic follows the retail operation order (FMAC = rounded multiply then add,
 * FIPR = sequential single-precision sum), compile with -ffp-contract=off. */
#ifndef MSR_CAMERA_H
#define MSR_CAMERA_H
#include <stdint.h>

#define CAM_PLAYERS 4
#define CAM_SLOTS 6
#define CAM_VIEWS 6
#define CAM_ZOOMS 4

/* Camera object, byte-identical to the retail 0x70-byte block (0x8c53b87c + i*0x70,
 * 0x8c1ac64c + i*0x70). m: rows right(+0x00) up(+0x10) forward(+0x20) position(+0x30). */
typedef struct CamObj {
	float m[16];       /* +0x00 view basis built by camLookAt (0x8c01d8e6) */
	float eye[3];      /* +0x40 */
	float target[3];   /* +0x4c */
	float fov;         /* +0x58 320.0 at init; chase resets it to 320 while TV mode is off */
	float f5c;         /* +0x5c zero at init; not used by the chase mode */
	int32_t mode;      /* +0x60 0 chase, 2 attached (views 0/1), 3 mirror (second viewport) */
	int32_t lookBack;  /* +0x64 1 while the look-back button reverses the eye offset */
	uint32_t attach;   /* +0x68 retail: car record pointer while mode 2; port: caller handle */
	uint32_t update;   /* +0x6c retail: mode function pointer; port: CAM_UPDATE_* */
} CamObj;

enum { CAM_UPDATE_NONE = 0, CAM_UPDATE_CHASE = 0x8c0780b4u, CAM_UPDATE_TV = 0x8c07f884u };

/* One view preset, byte-identical to the retail table 0x8c1143fc (6 entries, stride 0x4c). */
typedef struct CamPreset {
	float eye[3];               /* +0x00 eye offset in the car frame (car forward = -z) */
	float target[3];            /* +0x0c target offset */
	float zoom[CAM_ZOOMS][3];   /* +0x18 per-zoom component scale, picked by [0x8c1146f4] */
	int32_t attached;           /* +0x48 nonzero: mode 2 (bumper/in-car views 0 and 1) */
} CamPreset;

/* Retail defaults (MSR.BIN image values). */
extern const CamPreset camRetailPresets[CAM_VIEWS];
extern const float camRetailFovZoom[CAM_ZOOMS];  /* 0x8c1146fc: 1.5 1.2 0.8 2.0 */

typedef struct CamChase {
	float smooth[CAM_PLAYERS][16];  /* 0x8c53b74c: smoothed car matrix per player */
	float gain[CAM_SLOTS];          /* 0x8c53b84c: position follow gain per car slot (0.85) */
	int32_t finishCount[CAM_SLOTS]; /* 0x8c53b864: ticks since the car finished */
	float eyeOff[CAM_PLAYERS][3];   /* 0x8c11438c: smoothed world eye offset */
	float tgtOff[CAM_PLAYERS][3];   /* 0x8c1143bc: smoothed world target offset */
	int32_t view[CAM_PLAYERS];      /* 0x8c1143ec: selected view preset per player */
	int32_t tvMode[CAM_PLAYERS];    /* 0x8c53b73c: 1 = TV cameras for this player */
	int32_t curView;                /* 0x8c1145c4 */
	int32_t zoom;                   /* 0x8c1146f4 */
	float blendAlt[3];              /* 0x8c114370: offset blend used when blendAltOn (0.8) */
	CamPreset presets[CAM_VIEWS];   /* 0x8c1143fc */
} CamChase;

/* Per-call inputs of the chase mode (each names the retail global it replaces). */
typedef struct CamChaseIn {
	int player;              /* [0x8c10ad99] current viewport/player */
	const float *carMatrix;  /* [0x8c5215cc + player*4] -> car record +0x00 (16 floats) */
	uint32_t carHandle;      /* stored in cam->attach for mode 2 */
	int carSlot;             /* car record +0x414 */
	int carRecord;           /* car record +0x410 (whose pad gives the look-back bit) */
	int paused;              /* [0x8c53b380] */
	int finished;            /* [0x8c186044 + 0x1caa0 + slot*0x28c + 0x220] = [0x8c1a2d04 + slot*0x28c];
	                          * the look-back test reads the same word, so a finished car cannot look back */
	int humans;              /* [0x8c186044 + 0xb8] = [0x8c1860fc] (human players; car count is +0xb4 = 0x8c1860f8) */
	int replayFlag;          /* [0x8c186044 + 0x1defc] (forces record 0's pad) */
	int lookBackHeld;        /* pad byte (car record carRecord or 0) +0x332 bit 3 */
	int blendAltOn;          /* [0x8c53b384] via 0x8c073ea0 */
	float tickRate;          /* [0x8c1bb95c] (30.0 NTSC race) */
} CamChaseIn;

/* Vector helpers (each mirrors one retail routine). */
void camNormalize(float dst[3], const float src[3]);                         /* 0x8c02bfdc */
float camDot(const float a[3], const float b[3]);                            /* 0x8c02bfb6 */
void camOrtho(float dst[3], const float up[3], const float fwd[3]);          /* 0x8c0975b2 */
void camCross(float dst[3], const float a[3], const float b[3]);             /* 0x8c09755a */
void camRotate(float dst[3], const float m[16], const float v[3]);           /* 0x8c097728 */
void camBasisFromForward(float m[16], const float fwd[3]);                   /* 0x8c02c1c4 */
void camLookAt(float m[16], const float eye[3], float target[3], const float up[3]); /* 0x8c01d8e6 */
int camWithinRange(const CamObj *cam, const float p[3], float radius);       /* 0x8c01d9ca */

void camObjInit(CamObj *cam);                                                /* 0x8c01d858 */
/* TEST_AREA init 0x8c077c68 (camera part): gains, counters, smoothed matrices, blocks. */
void camChaseInit(CamChase *s, CamObj cams[CAM_PLAYERS]);
/* 0x8c078750: race (re)start placement, eye offset x5 so the camera swoops in. */
void camChaseReset(CamChase *s, const float *carMatrices[], int carCount);
/* 0x8c0780b4: one chase step. cams = the four player blocks (0x8c53b87c);
 * cam = the block being updated (table[player]); viewports = [0x8c10ad98] (in/out). */
void camChaseUpdate(CamChase *s, CamObj cams[CAM_PLAYERS], CamObj *cam, const CamChaseIn *in,
                    uint8_t *viewports);

/* CAMERA render 0x8c01ccc0..0x8c01cd9e: chase/TV hand-over before the mode function runs.
 * table = camera object table[player] (0x8c10a020), block = per-player block (0x8c53b87c);
 * tvSlotNotParked = [0x8c53bb44+player*0x30] == -1 or that TV camera's type nibble != 6. */
void camSelectMode(CamChase *s, CamObj *block, const CamObj *table, int player, int tvSlotNotParked,
                   int replayFlag);

/* CAMERA render 0x8c01cda0..0x8c01ceb8 after the mode function ran: degenerate repair,
 * camSetPos (0x8c01d8a8) and the look-at basis with up (0,-1,0) (0x8c0f059c). */
void camFinishFrame(CamObj *cam);

/* CAMERA render 0x8c01cc94..0x8c01ccbe: FOV scale [0x8c10a014] eases to fovZoom[zoom]. */
float camFovStep(float current, float target);

/* PANELS update 0x8c077428, view-change part (0x8c07784c..0x8c077958) for one human player.
 * padBits = pad byte +0x12 (1 next, 2 previous, 4 previous with wrap); returns actions. */
typedef struct CamViewIn {
	int padBits, replayFlag, lockFlag /* [0x8c1ac2d4] */, extraView /* [0x8c1ac398] */;
} CamViewIn;
enum { CAM_VIEW_MIRROR_ON = 1, CAM_VIEW_MIRROR_OFF = 2 };
int camViewControl(int32_t *view, int32_t *tvMode, const CamViewIn *in);

/* TV camera per-player tracker record, byte-identical to 0x8c53bb40 + player*0x30
 * (initialised by the event-0x15 loader 0x8c07f3a0: ids -1, target 0, k 0.4, damping 0.6). */
typedef struct CamTvTrack {
	int32_t cur, next, prev, f0c;  /* +0x00 camera ids (-1 = none), +0x0c 0 */
	float target[3];               /* +0x10 smoothed look-at point */
	float vel[3];                  /* +0x1c */
	float k;                       /* +0x28 spring stiffness (0.4) */
	float damp;                    /* +0x2c velocity damping (0.6) */
} CamTvTrack;
/* 0x8c07f7ae: target += vel; vel += k*(carPos - target); vel *= damp. */
void camTvTrack(CamTvTrack *t, const float carPos[3]);

#endif
