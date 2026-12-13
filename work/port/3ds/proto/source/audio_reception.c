/* E3-16 radio reception effect: retail 0x8c0241f0 tunnel detector and 0x8c024f16 radio ducking + dual static ramp. */
#include "audio_reception.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float rdf32(const uint8_t *p)
{
    uint32_t bits = rd32(p);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

void audioReverbFree(AudioReverbTable *tbl)
{
    if (!tbl) return;
    free(tbl->polys);
    free(tbl->points);
    memset(tbl, 0, sizeof *tbl);
}

uint32_t audioReverbTunnelCount(const AudioReverbTable *tbl)
{
    uint32_t n = 0;
    if (!tbl || !tbl->polys) return 0;
    for (uint32_t i = 0; i < tbl->polyCount; i++)
        if (tbl->polys[i].reverbValue == 100.0f) n++;
    return n;
}

int audioReverbParse(const uint8_t *data, size_t size, AudioReverbTable *out)
{
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (!data || size < 12u || memcmp(data, AUDIO_REVERB_MAGIC, 4) != 0) return -2;
    const uint16_t ver = rd16(data + 4);
    const uint16_t polyCount = rd16(data + 6);
    const uint32_t totalPoints = rd32(data + 8);
    if (ver != AUDIO_REVERB_VERSION) return -3;
    const size_t expected = 12u + (size_t)polyCount * 12u + (size_t)totalPoints * 12u;
    if (size != expected) return -4;
    if (polyCount == 0u || totalPoints == 0u) return 0;

    AudioReverbPoly *polys = (AudioReverbPoly *)malloc((size_t)polyCount * sizeof *polys);
    float *points = (float *)malloc((size_t)totalPoints * 3u * sizeof *points);
    if (!polys || !points) {
        free(polys);
        free(points);
        return -5;
    }

    const uint8_t *p = data + 12u;
    for (uint32_t i = 0; i < polyCount; i++, p += 12u) {
        const float val = rdf32(p);
        const uint32_t cnt = rd32(p + 4);
        const uint32_t first = rd32(p + 8);
        if (!isfinite(val) || first > totalPoints || cnt > totalPoints - first) {
            free(polys);
            free(points);
            return -6;
        }
        polys[i].reverbValue = val;
        polys[i].pointCount = cnt;
        polys[i].firstPoint = first;
    }
    for (uint32_t i = 0; i < totalPoints * 3u; i++, p += 4u) {
        const float v = rdf32(p);
        if (!isfinite(v)) {
            free(polys);
            free(points);
            return -7;
        }
        points[i] = v;
    }

    out->polys = polys;
    out->points = points;
    out->polyCount = polyCount;
    out->totalPoints = totalPoints;
    return 0;
}

int audioReverbLoad(const char *path, AudioReverbTable *out)
{
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (!path || !path[0]) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return errno == ENOENT ? 0 : -1;
    uint8_t *buf = (uint8_t *)malloc(AUDIO_REVERB_MAX_BYTES + 1u);
    if (!buf) {
        fclose(f);
        return -2;
    }
    const size_t n = fread(buf, 1, AUDIO_REVERB_MAX_BYTES + 1u, f);
    const int err = ferror(f);
    fclose(f);
    if (err || n > AUDIO_REVERB_MAX_BYTES) {
        free(buf);
        return -3;
    }
    const int rc = audioReverbParse(buf, n, out);
    free(buf);
    return rc == 0 ? 1 : rc - 10;
}

/* Retail 0x8c0977e2: local_i = dot(row_i, p - pos), where row0=[0..2], row1=[4..6], row2=[8..10], pos=[12..14]. */
static void toCarLocal(const float mat[16], const float p[3], float out[3])
{
    const float dx = p[0] - mat[12];
    const float dy = p[1] - mat[13];
    const float dz = p[2] - mat[14];
    out[0] = mat[0] * dx + mat[1] * dy + mat[2] * dz;
    out[1] = mat[4] * dx + mat[5] * dy + mat[6] * dz;
    out[2] = mat[8] * dx + mat[9] * dy + mat[10] * dz;
}

void audioReverbDetect(const AudioReverbTable *tbl, const float carMat[16], float horizSpeed,
                       uint8_t prevInTunnel, uint8_t *outInTunnel, uint8_t *outEdge)
{
    float bestLeftX = -1000.0f;
    float bestRightX = 1000.0f;
    float bestLeftVal = 0.0f;
    float bestRightVal = 0.0f;
    uint8_t leftDyn = 0;
    uint8_t rightDyn = 0;

    if (tbl && carMat && tbl->polyCount > 0u) {
        for (uint32_t i = 0; i < tbl->polyCount; i++) {
            const AudioReverbPoly *poly = &tbl->polys[i];
            if (poly->pointCount <= 1u) continue;
            const float val = poly->reverbValue;
            const float *pts = tbl->points + (size_t)poly->firstPoint * 3u;
            for (uint32_t k = 0; k + 1u < poly->pointCount; k++) {
                /* Retail 0x8c024280..0x8c0242d0: val == 0.0f entries are disconnected segment pairs (0-1, 2-3, ...). */
                if (val == 0.0f && (k & 1u) != 0u) continue;
                float p0[3], p1[3];
                toCarLocal(carMat, pts + (size_t)k * 3u, p0);
                toCarLocal(carMat, pts + (size_t)(k + 1u) * 3u, p1);
                /* At least one endpoint must satisfy -60 < x < 60. */
                if (!((p0[0] > -60.0f && p0[0] < 60.0f) || (p1[0] > -60.0f && p1[0] < 60.0f))) continue;
                /* Segment must straddle or touch z = 0. */
                const bool straddle = (p0[2] >= 0.0f && p1[2] <= 0.0f) || (p0[2] <= 0.0f && p1[2] >= 0.0f);
                if (!straddle) continue;
                /* Crossing x at z = 0 (retail 0x8c024390..0x8c0243b6). */
                float xCross;
                if (p0[0] == p1[0]) {
                    xCross = p0[0];
                } else {
                    const float dz = p1[2] - p0[2];
                    if (dz == 0.0f) continue;
                    xCross = p0[0] - p0[2] * ((p1[0] - p0[0]) / dz);
                }
                if (!(xCross > -60.0f && xCross < 60.0f)) continue;

                if (xCross < 0.0f) {
                    if (!(xCross > bestLeftX)) continue;
                    if (val != 0.0f) {
                        leftDyn = 0;
                        bestLeftVal = val;
                        bestLeftX = xCross;
                    } else {
                        leftDyn = prevInTunnel == 0u ? 1u : 0u;
                        const float s = horizSpeed > 0.0f ? horizSpeed : 0.0f;
                        if (s > 1.0f) {
                            bestLeftVal = 100.0f;
                            bestLeftX = xCross;
                        } else if (s > 0.4f) {
                            bestLeftVal = s * 100.0f;
                            bestLeftX = xCross;
                        }
                    }
                } else {
                    if (!(xCross < bestRightX)) continue;
                    if (val != 0.0f) {
                        rightDyn = 0;
                        bestRightVal = val;
                        bestRightX = xCross;
                    } else {
                        rightDyn = prevInTunnel == 0u ? 1u : 0u;
                        const float s = horizSpeed > 0.0f ? horizSpeed : 0.0f;
                        if (s > 1.0f) {
                            bestRightVal = 100.0f;
                            bestRightX = xCross;
                        } else if (s > 0.4f) {
                            bestRightVal = s * 100.0f;
                            bestRightX = xCross;
                        }
                    }
                }
            }
        }
    }

    const uint8_t inTunnel =
        (bestLeftVal == 100.0f && leftDyn == 0u && bestRightVal == 100.0f && rightDyn == 0u) ? 1u : 0u;
    const uint8_t edge = (inTunnel != prevInTunnel) ? 1u : 0u;
    if (outInTunnel) *outInTunnel = inTunnel;
    if (outEdge) *outEdge = edge;
}

void audioReceptionReset(AudioReceptionState *s, unsigned masterByte)
{
    if (!s) return;
    s->radioVol = (uint8_t)(masterByte > 255u ? 255u : masterByte);
    s->noiseVol = 0;
    s->inTunnel = 0;
    s->voicesOn = false;
}

void audioReceptionStep(AudioReceptionState *s, uint8_t inTunnel, uint8_t edge,
                        bool radioActive, unsigned masterByte, AudioReceptionStep *out)
{
    if (!out) return;
    out->startVoices = false;
    out->stopVoices = false;
    out->radioMaster = -1;
    out->noiseByte = -1;
    if (!s) return;

    const unsigned v = masterByte & 0xffu;
    s->inTunnel = inTunnel ? 1u : 0u;

    /* Retail 0x8c024f8a..0x8c024fa2: runs only when radio is ON and MASTER CD byte v != 0. */
    if (!radioActive || v == 0u) {
        if (s->voicesOn) {
            out->stopVoices = true;
            s->voicesOn = false;
            s->noiseVol = 0;
            s->radioVol = (uint8_t)v;
        }
        return;
    }

    const unsigned step = v / 6u;
    const unsigned floorVol = v / 3u;
    const unsigned ceilNoise = (v >> 1) + 64u;

    if (edge != 0u) {
        if (inTunnel != 0u) {
            /* Entry edge: start both looped static voices at vol 0, reset noiseVol=0, radioVol=v. */
            if (!s->voicesOn) {
                out->startVoices = true;
                s->voicesOn = true;
            }
            s->noiseVol = 0;
            s->radioVol = (uint8_t)v;
        }
        /* Exit edge (edge != 0 && inTunnel == 0): retail 0x8c024fce..0x8c024fd4 is a 1-frame no-op. */
        return;
    }

    if (inTunnel != 0u) {
        /* Steady inside tunnel: duck radio toward v/3, raise static toward (v>>1)+64. */
        if ((unsigned)s->radioVol > floorVol) {
            s->radioVol = (uint8_t)((unsigned)s->radioVol - step);
            out->radioMaster = (int)s->radioVol;
        }
        if ((unsigned)s->noiseVol <= ceilNoise) {
            s->noiseVol = (uint8_t)((unsigned)s->noiseVol + step);
            out->noiseByte = (int)s->noiseVol;
        }
    } else {
        /* Steady outside tunnel: restore radio toward v, decay static down to stop. */
        if ((unsigned)s->radioVol <= v - step) {
            s->radioVol = (uint8_t)((unsigned)s->radioVol + step);
            out->radioMaster = (int)s->radioVol;
        }
        if ((unsigned)s->noiseVol > step) {
            s->noiseVol = (uint8_t)((unsigned)s->noiseVol - step);
            out->noiseByte = (int)s->noiseVol;
        } else if (s->voicesOn) {
            out->stopVoices = true;
            s->voicesOn = false;
            s->radioVol = (uint8_t)v;
            out->radioMaster = (int)v;
            s->noiseVol = 0;
        }
    }
}
