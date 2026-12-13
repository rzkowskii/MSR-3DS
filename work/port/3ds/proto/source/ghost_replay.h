#ifndef MSR_GHOST_REPLAY_H
#define MSR_GHOST_REPLAY_H
/* GHOST ATTACK & MSRGHOST replay format (queue G7, qa/evidence/E24-quick-race-demo-ghost.md sec 3).
 * Pure C99, no 3DS dependency. Mirrors MSR.BIN 0x8c0acb24 / 0x8c0acaa0 / 0x8c0acf9c /
 * 0x8c0acba4 / 0x8c0ace68 / 0x8c012d7c / 0x8c0369e8 / 0x8c06f412.
 *
 * Wire format (verbatim RAM image at 0x8c1a4134, max 0x8098 bytes):
 *   0x000..0x097  (0x98 bytes)  GhostHeader (names, 0x40 garage car, times, route, env, counts)
 *   0x098..0x80b  (0x774 bytes) Initial snapshot: 0x28c setup + 0x408 car state + 0xe0 physics body
 *   0x80c..end-0x40             5-byte RLE quantized input packets (pre-trailer cap 0x7800 bytes)
 *   end-0x40..end (0x40 bytes)  Final 4x4 car transform matrix (drift check) */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "saves_profile.h"

#define GHOST_HEADER_SIZE       0x98u
#define GHOST_SETUP_SIZE        0x28cu
#define GHOST_CAR_STATE_SIZE    0x408u
#define GHOST_BODY_SIZE         0xe0u
#define GHOST_SNAPSHOT_SIZE     (GHOST_SETUP_SIZE + GHOST_CAR_STATE_SIZE + GHOST_BODY_SIZE) /* 0x774 */
#define GHOST_FINAL_MATRIX_SIZE 0x40u
#define GHOST_REC_CAP           0x7800u
#define GHOST_PAYLOAD_MAX       0x8000u
#define GHOST_FILE_MAX          (GHOST_HEADER_SIZE + GHOST_PAYLOAD_MAX) /* 0x8098 */
#define GHOST_RLE_MAX           126u

enum {
	GHOST_FLAG_HANDBRAKE = 0x01u,
	GHOST_FLAG_SHIFT_UP  = 0x02u,
	GHOST_FLAG_SHIFT_DN  = 0x04u,   /* shift down / reverse */
	GHOST_FLAG_LIGHTS    = 0x20u
};

typedef struct {
	int16_t valid;
	char firstName[SAVES_NAME_BYTES + 1];
	char secondName[SAVES_NAME_BYTES + 1];
	char nickname[SAVES_NAME_BYTES + 1];
	SavesGarageSlot car;
	int16_t driverModelIdx;
	int32_t lapTimeMs, split1Ms, split2Ms;
	int16_t areaIdx;
	int32_t routeIdx, nightFlag, fogLevel, rainLevel;
	int32_t frameCount, payloadBytes, speedMode50Hz;
} GhostHeader;

typedef struct {
	float steer;     /* -1.0 .. +1.0 */
	float brake;     /* 0.0 .. 1.0 */
	float accel;     /* 0.0 .. 1.0 */
	uint8_t flags;   /* GHOST_FLAG_* */
} GhostInput;

typedef struct {
	GhostHeader header;
	uint8_t payload[GHOST_PAYLOAD_MAX];
	bool loaded;
	bool recording;
	bool overflowed;
	/* Recorder cursor */
	uint32_t recPos;          /* byte offset into payload (starts at GHOST_SNAPSHOT_SIZE) */
	uint32_t recFrames;
	uint8_t prevPacket[4];    /* steerQ, brakeQ, accelQ, flags of open RLE run */
	uint8_t prevRun;          /* 0 = none, 1..126 */
	/* Playback cursor */
	uint32_t playPos;
	uint32_t playEnd;         /* end of RLE stream (payloadBytes - GHOST_FINAL_MATRIX_SIZE) */
	uint32_t playFrames;
	uint8_t playLeft;         /* remaining ticks of current RLE packet */
	uint8_t playPacket[4];    /* current packet steerQ, brakeQ, accelQ, flags */
	bool playFinished;
} GhostReplay;

/* Header serialization (exact little-endian 0x98-byte layout at 0x8c1a4134). */
bool ghostHeaderRead(const uint8_t *buf, size_t len, GhostHeader *out);
bool ghostHeaderWrite(const GhostHeader *h, uint8_t out[GHOST_HEADER_SIZE]);

/* Quantize / dequantize one tick (0x8c0acf9c / 0x8c0acba4). */
void ghostQuantize(const GhostInput *in, uint8_t q[4]);
void ghostDequantize(const uint8_t q[4], bool automatic, int32_t gear, GhostInput *out);

/* Recording lifecycle: begin at start-line crossing (0x8c0acb24), step each tick (0x8c0acf9c,
 * writing quantized feedback back into *feedback if non-NULL), commit on new best lap (0x8c0ace68). */
void ghostRecBegin(GhostReplay *g, const uint8_t *setup, const uint8_t *carState, const uint8_t *body);
bool ghostRecStep(GhostReplay *g, const GhostInput *in, GhostInput *feedback);
bool ghostRecFinish(GhostReplay *g, const GhostHeader *meta, const float finalMatrix[16]);

/* Playback lifecycle: load raw MSRGHOST image (0x98 + payloadBytes), reset to start-line snapshot
 * (0x8c0ac8a6), step each tick (0x8c0acba4), read final 4x4 drift-check matrix. */
bool ghostLoadBytes(GhostReplay *g, const uint8_t *buf, size_t len);
size_t ghostSaveBytes(const GhostReplay *g, uint8_t *buf, size_t cap);
bool ghostPlayReset(GhostReplay *g, uint8_t *setupOut, uint8_t *carStateOut, uint8_t *bodyOut);
bool ghostPlayStep(GhostReplay *g, bool automatic, int32_t gear, GhostInput *out);
bool ghostFinalMatrix(const GhostReplay *g, float outMatrix[16]);

/* 0x8c0369e8: ghost car render alpha (ghostly: 0x60; solid: 0x20 <= 10m .. 0xFF >= 30m). */
uint8_t ghostRenderAlpha(bool ghostly, float distM);

/* SD path helper: "<sdRoot>save/MSRGHOST.%03d" for route index 0..999. */
bool ghostFilePath(const char *sdRoot, int routeIdx, char *out, size_t size);

#endif
