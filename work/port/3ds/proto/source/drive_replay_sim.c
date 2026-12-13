#include "drive_replay_sim.h"
#include <float.h>
#include <math.h>
#include "portmath.h"
#include <string.h>

void driveReplaySimConfigDefault(DriveReplaySimConfig *c)
{
    memset(c, 0, sizeof *c);
    c->laneOffset = 0;
    c->sampleSpacing = 1.0f;
    c->curvWindow = 8.0f;
    c->curvSmooth = 6;
    c->latAccel = 16.0f;      /* 1.63 g: below the 1.8 g steady stable limit; tuned on St James 27, qa/REPLAYDRIVER.md */
    c->brakeDecel = 12.0f;    /* measured mean braking 1.32 g (13 m/s^2) */
    c->vmax = 60.0f;
    c->lookBase = 4.0f;
    c->lookPerSpeed = 0.25f;
    c->previewTime = 0.25f;
    c->previewBase = 2.0f;
    c->stableK = 6.5f;
    c->holdPedal = 0.6f;
    c->throttleGain = 0.5f;
    c->coastBand = 1.0f;
    c->brakeGain = 0.4f;
    c->tickRate = 60.0f;      /* the gain table and stableK were measured at 60 Hz; set to the car's rate */
}

void driveReplaySimConfigForRate(DriveReplaySimConfig *c, float tickRate)
{
    driveReplaySimConfigDefault(c);
    c->tickRate = tickRate;
    if (tickRate < 45.0f) {
        /* 30 Hz host calibration, qa/integration/TICKRATE-RESOLVE.md. */
        c->latAccel = 14.0f;
        c->brakeDecel = 10.0f;
        c->stableK = 26.0f;
    }
}

/* Skidpad (qa/VEHICLE-GRIP.md section 1, steady rows): curvature / quantised steer = 1 / (radius * steer).
 * 5: 0.212 (0.244 -> 19.0 m... 0.094 -> 50.1 m), 10: 0.302, 15: 0.192, 20: 0.137, 25: 0.106, 30: 0.083. */
static const float gainSpeed[] = {0, 5, 10, 15, 20, 25, 30};
static const float gainValue[] = {0.212f, 0.212f, 0.302f, 0.192f, 0.137f, 0.106f, 0.083f};

float driveReplaySimSteerGain(float v)
{
    v = fabsf(v);
    const unsigned n = sizeof gainSpeed / sizeof gainSpeed[0];
    if (!(v < gainSpeed[n - 1])) {
        if (!isfinite(v)) return gainValue[n - 1] * 0.01f;
        return gainValue[n - 1] * pmPowf(gainSpeed[n - 1] / v, 1.34f);   /* 25 -> 30 slope extended */
    }
    for (unsigned i = 1; i < n; i++)
        if (v <= gainSpeed[i]) {
            float t = (v - gainSpeed[i - 1]) / (gainSpeed[i] - gainSpeed[i - 1]);
            return gainValue[i - 1] + (gainValue[i] - gainValue[i - 1]) * t;
        }
    return gainValue[n - 1];
}

float driveReplaySimSteerLimit(float v, float stableK)
{
    v = fabsf(v);
    if (!(v > stableK)) return 1.0f;
    return stableK / v;
}

float driveReplaySimPedal(const DriveReplaySimConfig *c, float target, float speed)
{
    float err = target - speed;
    if (err >= 0) return fminf(1.0f, c->holdPedal + c->throttleGain * err);
    float over = -err;
    if (over <= c->coastBand) return c->holdPedal * (1.0f - over / c->coastBand);
    return -fminf(1.0f, c->brakeGain * (over - c->coastBand));
}

static unsigned wrap(const DriveReplaySim *s, long i)
{
    long n = (long)s->count;
    i %= n;
    return (unsigned)(i < 0 ? i + n : i);
}

int driveReplaySimInit(DriveReplaySim *s, const Route *route, const DriveReplaySimConfig *config)
{
    memset(s, 0, sizeof *s);
    s->config = *config;
    if (!route || route->count < 2 || !(route->length > 0) || !isfinite(route->length)) return 1;
    float spacing = config->sampleSpacing > 0 ? config->sampleSpacing : 1.0f;
    unsigned n = (unsigned)ceilf(route->length / spacing);
    if (n > DRIVE_REPLAY_SIM_MAX_SAMPLES) n = DRIVE_REPLAY_SIM_MAX_SAMPLES;
    if (n < 8) return 2;
    s->count = n;
    s->length = route->length;
    s->spacing = route->length / (float)n;
    const float ds = s->spacing;
    /* lane path: offset along the normal of the route tangent over +-3 m (same side convention as driveReplayInput) */
    for (unsigned i = 0; i < n; i++) {
        float d = (float)i * ds;
        RoutePoint p = routeSample(route, d), a = routeSample(route, d - 3), b = routeSample(route, d + 3);
        float tx = b.x - a.x, tz = b.z - a.z, len = pmHypotf(tx, tz);
        if (len > 0) { p.x -= tz / len * config->laneOffset; p.z += tx / len * config->laneOffset; }
        s->x[i] = p.x; s->z[i] = p.z;
    }
    /* signed three point curvature over +-curvWindow, + = turning toward increasing yaw (travel (sin yaw, cos yaw)) */
    long w = (long)lroundf(config->curvWindow / ds);
    if (w < 1) w = 1;
    static float raw[DRIVE_REPLAY_SIM_MAX_SAMPLES];
    for (unsigned i = 0; i < n; i++) {
        unsigned ia = wrap(s, (long)i - w), ic = wrap(s, (long)i + w);
        float ax = s->x[ia], az = s->z[ia], bx = s->x[i], bz = s->z[i], cx = s->x[ic], cz = s->z[ic];
        float d1x = bx - ax, d1z = bz - az, d2x = cx - bx, d2z = cz - bz;
        float cross = d1z * d2x - d1x * d2z;
        float l = pmHypotf(d1x, d1z) * pmHypotf(d2x, d2z) * pmHypotf(cx - ax, cz - az);
        raw[i] = l > 0 ? 2 * cross / l : 0;
    }
    long m = config->curvSmooth > 0 ? config->curvSmooth : 0;
    for (unsigned i = 0; i < n; i++) {
        float sum = 0;
        for (long k = -m; k <= m; k++) sum += raw[wrap(s, (long)i + k)];
        s->curvature[i] = sum / (float)(2 * m + 1);
    }
    /* speed profile: lateral limit, cap, cyclic braking backward pass */
    for (unsigned i = 0; i < n; i++) {
        float k = fabsf(s->curvature[i]);
        float v = k > 1e-6f ? sqrtf(config->latAccel / k) : config->vmax;
        s->speed[i] = fminf(config->vmax, v);
    }
    for (int round = 0; round < 3; round++)
        for (long i = (long)n - 1; i >= 0; i--) {
            unsigned j = wrap(s, i + 1);
            float lim = sqrtf(s->speed[j] * s->speed[j] + 2 * config->brakeDecel * ds);
            if (s->speed[i] > lim) s->speed[i] = lim;
        }
    for (unsigned i = 0; i < n; i++)
        if (!isfinite(s->x[i]) || !isfinite(s->z[i]) || !isfinite(s->speed[i])) return 3;
    return 0;
}

unsigned driveReplaySimLocate(DriveReplaySim *s, float x, float z)
{
    float best = FLT_MAX; unsigned bi = 0;
    if (s->haveIndex) {
        for (long k = -40; k <= 40; k++) {
            unsigned i = wrap(s, (long)s->lastIndex + k);
            float dx = s->x[i] - x, dz = s->z[i] - z, d = dx * dx + dz * dz;
            if (d < best) { best = d; bi = i; }
        }
    }
    if (!s->haveIndex || best > 64.0f) {
        best = FLT_MAX;
        for (unsigned i = 0; i < s->count; i++) {
            float dx = s->x[i] - x, dz = s->z[i] - z, d = dx * dx + dz * dz;
            if (d < best) { best = d; bi = i; }
        }
    }
    s->lastIndex = bi; s->haveIndex = 1;
    return bi;
}

void driveReplaySimInputObserved(DriveReplaySim *s, const Race *race, float *steer, float *pedal,
                                 DriveReplaySimObservation *observation)
{
    const DriveReplaySimConfig *c = &s->config;
    float v = race->speed;
    unsigned i = driveReplaySimLocate(s, race->x, race->z);
    float look = c->lookBase + c->lookPerSpeed * fmaxf(0, v);
    unsigned t = wrap(s, (long)i + (long)lroundf(look / s->spacing));
    float dx = s->x[t] - race->x, dz = s->z[t] - race->z;
    float dist = pmHypotf(dx, dz);
    float alpha = remainderf(pmAtan2f(dx, dz) - race->yaw, 2 * COURSE_PI);
    float curvature = dist > 0.1f ? 2 * pmSinf(alpha) / dist : 0;
    float vt = c->tickRate > 0 ? v * (60.0f / c->tickRate) : v;   /* speed at which a 60 Hz car has the same per tick speed */
    float st = curvature / driveReplaySimSteerGain(vt);
    float lim = driveReplaySimSteerLimit(vt, c->stableK);
    *steer = fmaxf(-lim, fminf(lim, st));
    long preview = (long)lroundf((c->previewBase + fmaxf(0, v) * c->previewTime) / s->spacing);
    float profile = s->speed[i], target = profile;
    for (long k = 1; k <= preview; k++) target = fminf(target, s->speed[wrap(s, (long)i + k)]);
    *pedal = driveReplaySimPedal(c, target, v);
    if (observation) {
        bool clipped = fabsf(st) > lim;
        *observation = (DriveReplaySimObservation){
            .profileSpeed = profile,
            .targetSpeed = target,
            .steeringClipped = clipped,
            .dynamicSteeringClipped = clipped && lim < 1.0f,
            .previewReducedPedal = target < profile && *pedal < driveReplaySimPedal(c, profile, v),
            .atSpeedCap = target == c->vmax,
        };
    }
}

void driveReplaySimInput(DriveReplaySim *s, const Race *race, float *steer, float *pedal)
{
    driveReplaySimInputObserved(s, race, steer, pedal, NULL);
}
