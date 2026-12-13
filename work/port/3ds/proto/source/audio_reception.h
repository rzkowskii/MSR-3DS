#ifndef MSR_AUDIO_RECEPTION_H
#define MSR_AUDIO_RECEPTION_H
/* E3-16 radio reception effect (qa/evidence/E3c-menu-vol-reception-cd.md section 3):
 *   1. Area "Reverb" polyline loader (binary audio/reverb.bin built from <AREA>.DYR chunk 0x23/0x26 by tools/reverb_pack.py)
 *      and per-frame tunnel detector matching MSR.BIN 0x8c0241f0.
 *   2. 30 Hz radio ducking & dual static cue ramp matching MSR.BIN 0x8c024f16 (COMMONBANK programs 6 and 33, category 4 EVENT,
 *      radio mode only).
 * Pure C99, no 3DS dependency; host-tested against the SH-4 oracle vectors. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_REVERB_MAGIC "MSRV"
#define AUDIO_REVERB_VERSION 1u
#define AUDIO_REVERB_MAX_BYTES (128u * 1024u)
#define AUDIO_RECEPTION_PROG_1 6      /* COMMONBANK 0x01000606 (looped static layer 1) */
#define AUDIO_RECEPTION_PROG_2 33     /* COMMONBANK 0x01002121 (looped static layer 2) */

typedef struct {
    float reverbValue;
    uint32_t pointCount;
    uint32_t firstPoint;
} AudioReverbPoly;

typedef struct {
    AudioReverbPoly *polys;
    float *points;          /* 3 * totalPoints floats (world x, y, z) */
    uint32_t polyCount;
    uint32_t totalPoints;
} AudioReverbTable;

typedef struct {
    uint8_t radioVol;       /* retail 0x8c1ad4f4 */
    uint8_t noiseVol;       /* retail 0x8c1ad4f5 */
    uint8_t inTunnel;       /* retail carAudio+0xa6 */
    bool voicesOn;          /* retail handles 0x8c1ad524/26 != -1 */
} AudioReceptionState;

typedef struct {
    bool startVoices;       /* entry edge: key COMMONBANK prog 6 & 33 looped, cat 4, vol 0 */
    bool stopVoices;        /* outside exit finished: stop both static voices */
    int radioMaster;        /* -1 unchanged, else 0..255 to write to radio master (0x8c089fd2) */
    int noiseByte;          /* -1 unchanged, else 0..255 volume byte for both static voices (0x8c088e48) */
} AudioReceptionStep;

/* Parse an MSRV reverb.bin buffer. Returns 0 on success, negative on bad format/OOM. Caller frees with audioReverbFree. */
int audioReverbParse(const uint8_t *data, size_t size, AudioReverbTable *out);
/* Load optional audio/reverb.bin from path. Returns 1 loaded, 0 absent (zeroed table), negative on read/parse error. */
int audioReverbLoad(const char *path, AudioReverbTable *out);
void audioReverbFree(AudioReverbTable *tbl);
/* Number of polylines of value 100.0 (the only ones that can start the tunnel state, retail 0x8c0241f0); 0 for NULL or an empty table.
 * For the race-load log line "AUDIO reverb zones=<polyCount> tunnels=<this>" (qa/evidence/E54-reverb-tunnels.md). */
uint32_t audioReverbTunnelCount(const AudioReverbTable *tbl);

/* Retail 0x8c0241f0: carMat is the 16-float row-major car transform (rows right, up, forward, pos at [12..14]);
 * horizSpeed is carAudio+0xac = hypotf(vel.x, vel.z). Writes new state (inTunnel) and transition flag (edge). */
void audioReverbDetect(const AudioReverbTable *tbl, const float carMat[16], float horizSpeed,
                       uint8_t prevInTunnel, uint8_t *outInTunnel, uint8_t *outEdge);

/* Initialize reception state for a race or resume (radioVol = masterByte so outside-before-tunnel emits no spurious writes). */
void audioReceptionReset(AudioReceptionState *s, unsigned masterByte);

/* One 30 Hz tick matching retail 0x8c024f16. masterByte = trunc(MASTER_CD * 255 / 100) (0..255).
 * When radioActive is false (CD mode or no radio) or masterByte == 0, no tunnel ramp runs; any live static voices are stopped. */
void audioReceptionStep(AudioReceptionState *s, uint8_t inTunnel, uint8_t edge,
                        bool radioActive, unsigned masterByte, AudioReceptionStep *out);

#endif
