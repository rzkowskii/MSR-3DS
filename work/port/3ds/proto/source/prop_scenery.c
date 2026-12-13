/* See prop_scenery.h. The maths is tools/scenery_anim_ref.c (oracle checked); operation order follows the
 * SH-4 code, so compile with -ffp-contract=off. A "spline" is the on-disc 0x26 chunk data, little endian:
 * +36/+40/+44 parameters, +56 flags (4 = closed), +60 length, +64 point count, +68 40-byte points. */
#include "prop_scenery.h"
#include <math.h>
#include <string.h>

/* Train model half extents after registration by 0x8c08d230 (oracle), and its bounding radius. */
#define TRAIN_HALF_Y 1.25f
#define TRAIN_HALF_Z 6.1535773f
#define TRAIN_RADIUS 6.4025f
#define BIRD_RADIUS 0.5f

static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
static int32_t rdi(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }
static void rd3(const uint8_t *p, float v[3]) { v[0] = rdf(p); v[1] = rdf(p + 4); v[2] = rdf(p + 8); }
#define P0(s)      rdf((s) + 36)
#define P1(s)      rdf((s) + 40)
#define P2(s)      rdf((s) + 44)
#define FLAGS(s)   rdi((s) + 56)
#define LENGTH(s)  rdf((s) + 60)
#define NPOINTS(s) rdi((s) + 64)
#define POINT(s, i) ((s) + 68 + 40 * (i))

/* ---- shared maths ---- */

static void splineEval(const uint8_t *s, float t, float out[3])   /* 0x8c07572e + 0x8c0757c8 */
{
    float len = LENGTH(s), u, next, base, a[3], b[3], c[3], d[3], q, w0, w1, w2, w3;
    int n = NPOINTS(s), i = 0, j, k;
    if (0.0f > t) do t += len; while (0.0f > t);
    if (!(len > t)) do t -= len; while (!(len > t));
    u = t / len;
    next = rdf(POINT(s, 1) + 36);
    if (u > next) {
        do {
            i++;
            next = rdf(POINT(s, (i + 1) % n) + 36);
            if (i + 1 == n) next = 1.0f;
        } while (u > next);
    }
    base = rdf(POINT(s, i) + 36);
    u = (u - base) / (next - base);
    j = (int)((uint32_t)(i + 1) % (uint32_t)n);
    rd3(POINT(s, i) + 12, a);   /* position of this point */
    rd3(POINT(s, i) + 24, b);   /* its outgoing handle */
    rd3(POINT(s, j), c);        /* incoming handle of the next point */
    rd3(POINT(s, j) + 12, d);   /* position of the next point */
    q = 1.0f - u;
    w2 = (q * (u * u)) * 3.0f;
    w1 = (u * (q * q)) * 3.0f;
    w0 = q * (q * q);
    w3 = u * (u * u);
    for (k = 0; k < 3; k++) {
        float r = w1 * b[k];
        r += w0 * a[k];
        r += w2 * c[k];
        r += w3 * d[k];
        out[k] = r;
    }
}

static float dot3(const float *a, const float *b) { float s = a[0] * b[0]; s += a[1] * b[1]; s += a[2] * b[2]; return s; }
static void normalise(float out[3], const float in[3])
{
    float s = 1.0f / sqrtf(dot3(in, in)), x = in[0] * s, y = in[1] * s, z = in[2] * s;
    out[0] = x; out[1] = y; out[2] = z;
}
static void cross(float o[3], const float a[3], const float b[3])
{
    o[0] = a[1] * b[2] - b[1] * a[2];
    o[1] = a[2] * b[0] - b[2] * a[0];
    o[2] = a[0] * b[1] - b[0] * a[1];
}

static void lookAt(const float dir[3], float m[16])   /* 0x8c02c1c4 */
{
    static const float worldUp[3] = { 0.0f, 1.0f, 0.0f };
    float *right = m, *up = m + 4, *fwd = m + 8, d;
    int k;
    normalise(fwd, dir);
    d = dot3(worldUp, fwd);
    for (k = 0; k < 3; k++) up[k] = worldUp[k] - fwd[k] * d;
    normalise(up, up);
    cross(right, up, fwd);
}

/* ---- TRAIN ---- */

static void trainInit(PropTrain *tr, const uint8_t *s)   /* 0x8c0512b2 */
{
    float q = TRAIN_HALF_Z * 0.5f;
    memset(tr, 0, sizeof *tr);
    tr->speed = 0x1.4bda14p-1f;                      /* 0.64814818: 70 km/h per 30 Hz tick */
    if (P0(s) > 25.0f && 150.0f > P0(s)) tr->speed = P0(s) * 1000.0f / 3600.0f / 30.0f;
    tr->dir = 1;
    tr->cars = 3;
    if (!(1.0f > P1(s)) && 20.0f > P1(s)) tr->cars = (int32_t)P1(s);
    if (!(0.0f > P2(s))) tr->wait = (int32_t)P2(s);
    if (FLAGS(s) & 4) {
        tr->t = 0.0f;
    } else {
        float step = 1.0f + 2.0f * TRAIN_HALF_Z;
        tr->tmin = q + step * (float)(tr->cars - 1);
        tr->tmax = LENGTH(s) - q;
        tr->t = tr->tmin;
    }
}

static void trainUpdate(PropTrain *tr, const uint8_t *s)   /* 0x8c0516cc */
{
    if (FLAGS(s) & 4) {
        tr->t = tr->t + (float)tr->dir * tr->speed;
        if (tr->t > LENGTH(s)) tr->t -= LENGTH(s);
    } else if (tr->timer == 0) {
        float nt = tr->t + (float)tr->dir * tr->speed;
        if (nt > tr->tmax || tr->tmin > nt) { tr->timer = tr->wait; tr->dir = -tr->dir; }
        tr->t = tr->t + (float)tr->dir * tr->speed;   /* uses the new direction */
    } else {
        tr->timer--;
    }
}

void propSceneryTrainCar(const PropScenery *s, unsigned train, int car, float m[16])
{
    const uint8_t *path = s->trainPath[train];
    float t = s->train[train].t, q = TRAIN_HALF_Z * 0.5f, a[3], b[3], c[3], d[3];
    int i, k;
    for (i = 0; i < car; i++) t -= 1.0f + 2.0f * TRAIN_HALF_Z;
    splineEval(path, t - q, a);
    splineEval(path, q + t, b);
    for (k = 0; k < 3; k++) { c[k] = (a[k] + b[k]) / 2.0f; d[k] = b[k] - c[k]; }
    lookAt(d, m);
    m[3] = m[7] = m[11] = 0.0f;
    m[12] = c[0]; m[13] = c[1] + TRAIN_HALF_Y; m[14] = c[2]; m[15] = 1.0f;
}

/* ---- CLOCK_FACE ---- */

static void clockInit(PropClock *c, const uint8_t *big, const uint8_t *small)   /* 0x8c040140 */
{
    float b0[3], b1[3], s0[3], s1[3], bv[3], sv[3], e1[3], e2[3], n[3];
    int k;
    rd3(POINT(big, 0) + 12, b0); rd3(POINT(big, 1) + 12, b1);
    rd3(POINT(small, 0) + 12, s0); rd3(POINT(small, 1) + 12, s1);
    for (k = 0; k < 3; k++) {
        c->centre[k] = b0[k];
        bv[k] = b1[k] - b0[k]; sv[k] = s1[k] - s0[k];
        e1[k] = b0[k] - b1[k]; e2[k] = s1[k] - b0[k];
    }
    c->bigLen = sqrtf(dot3(bv, bv));
    c->smallLen = sqrtf(dot3(sv, sv));
    cross(n, e1, e2);
    normalise(n, n);
    c->yaw = atan2f(n[2], n[0]);
}

static void clockHand(float out[4][3], float angle, float len, float yaw, float depth)
{
    float s = sinf(angle), co = cosf(angle), v[4][3], q, ys, yc;
    int i;
    v[0][0] = -(co * len) / 10.0f; v[0][1] = s * len / 10.0f; v[0][2] = depth;
    v[1][0] = co * len / 10.0f;    v[1][1] = -(s * len) / 10.0f; v[1][2] = depth;
    memcpy(v[2], v[0], sizeof v[0]); memcpy(v[3], v[1], sizeof v[1]);
    v[2][0] += len * s; v[2][1] += len * co;
    v[3][0] += len * s; v[3][1] += len * co;
    q = len / 5.0f;
    v[0][0] -= s * q; v[0][1] -= co * q;
    v[1][0] -= s * q; v[1][1] -= co * q;
    ys = sinf(yaw); yc = cosf(yaw);
    for (i = 0; i < 4; i++) {
        float x = v[i][2] * yc, z = -(v[i][0] * yc);
        x += ys * v[i][0];
        z += ys * v[i][2];
        out[i][0] = x; out[i][1] = v[i][1]; out[i][2] = z;
    }
}

/* ---- BIRDS ---- */

static int32_t rnd(int32_t mod) { return sceneryRand() % mod; }

static void flockInit(PropFlock *f, PropBird *birds, const uint8_t *s)   /* 0x8c03e7a4 */
{
    float first[3], p[3], d[3], pitch0, yaw0, R;
    int i, k;
    f->t = 10.0f;
    f->speed = 0x1.7b425ep-3f;
    if (P0(s) > 10.0f && 30.0f > P0(s)) f->speed = P0(s) * 1000.0f / 3600.0f / 30.0f;
    splineEval(s, f->t, p);
    memcpy(f->pos, p, sizeof p);
    rd3(POINT(s, 0) + 12, first);
    for (k = 0; k < 3; k++) d[k] = p[k] - first[k];
    pitch0 = atan2f(-d[1], sqrtf(dot3(d, d)));
    yaw0 = atan2f(d[2], d[0]);
    f->spread = 10.0f;
    if (P2(s) > 0.0f && 50.0f > P2(s)) f->spread = P0(s);   /* retail tests p2, copies p0 */
    f->count = 25;
    if (P1(s) > 0.0f && 100.0f > P1(s)) f->count = (int32_t)P1(s);
    R = f->spread;
    for (i = 0; i < f->count; i++) {
        PropBird *b = &birds[i];
        float inv;
        b->off[0] = (float)rnd(1000) / (1000.0f / R) - R / 2.0f;
        b->off[1] = (float)rnd(1000) / (1000.0f / R);
        b->off[2] = (float)rnd(1000) / (1000.0f / R) - R / 2.0f;
        b->timer = rnd(30) + 30;
        inv = 1.0f / (float)b->timer;
        b->vel[0] = ((float)rnd(1000) / (1000.0f / R) - R / 2.0f - b->off[0]) * inv;
        b->vel[1] = ((float)rnd(1000) / (1000.0f / R) - b->off[1]) * inv;
        b->vel[2] = ((float)rnd(1000) / (1000.0f / R) - R / 2.0f - b->off[2]) * inv;
        for (k = 0; k < 3; k++) b->pos[k] = first[k] + b->off[k];
        b->pitch = pitch0;
        b->yaw = yaw0;
        b->dir[1] = -sinf(pitch0);
        b->dir[0] = cosf(yaw0) * cosf(pitch0);
        b->dir[2] = sinf(yaw0) * cosf(pitch0);
        b->frame = rnd(10);
    }
}

static void fsca(float angle, float *s, float *c)
{
    /* SH-4 FSCA: the low 16 bits of the integer angle are a fraction of a turn */
    double a = (double)((int32_t)(angle * 0x1.45f1c0p13f) & 0xffff) * (6.283185307179586476925 / 65536.0);
    *s = (float)sin(a); *c = (float)cos(a);
}

static float wrapPi(float a)
{
    const float pi = 0x1.921fb4p1f, tau = 0x1.921fb4p2f;
    if (a > pi) do a -= tau; while (a > pi);
    if (-pi > a) do a += tau; while (-pi > a);
    return a;
}

static void flockUpdate(PropFlock *f, PropBird *birds, const uint8_t *s)   /* 0x8c03ecdc */
{
    int i, k;
    float R = f->spread;
    f->t += f->speed;
    if (f->t > LENGTH(s)) f->t -= LENGTH(s);
    splineEval(s, f->t, f->pos);
    for (i = 0; i < f->count; i++) {
        PropBird *b = &birds[i];
        float dx, dy, dz, inv, sq, dp, dw, sp, cp, sy, cy;
        for (k = 0; k < 3; k++) b->off[k] += b->vel[k];
        if (--b->timer == 0) {
            float g = R * 0.001f, step;
            b->timer = rnd(30) + 30;
            step = 1.0f / (float)b->timer;
            b->vel[0] = ((float)rnd(1000) * g - R * 0.5f - b->off[0]) * step;
            b->vel[1] = ((float)rnd(1000) * g - b->off[1]) * step;
            b->vel[2] = ((float)rnd(1000) * g - R * 0.5f - b->off[2]) * step;
        }
        dx = f->pos[0] + b->off[0] - b->pos[0];
        dy = f->pos[1] + b->off[1] - b->pos[1];
        dz = f->pos[2] + b->off[2] - b->pos[2];
        sq = dy * dy; sq += dx * dx; sq += dz * dz;
        inv = 1.0f / sqrtf(sq);
        dx *= inv; dy *= inv; dz *= inv;
        dp = wrapPi(atan2f(-dy, inv) - b->pitch);   /* retail passes 1/length here */
        dw = wrapPi(atan2f(dz, dx) - b->yaw);
        b->pitch = b->pitch + 0.1f * dp;
        b->yaw = b->yaw + 0.1f * dw;
        fsca(b->pitch, &sp, &cp);
        fsca(b->yaw, &sy, &cy);
        b->dir[1] = -sp;
        b->dir[0] = cp * cy;
        b->dir[2] = cp * sy;
        for (k = 0; k < 3; k++) b->pos[k] = b->pos[k] + f->speed * b->dir[k];
        if (++b->frame == 10) b->frame = 0;
    }
}

/* ---- file, setup, tick ---- */

static bool splineOk(const uint8_t *p, size_t bytes)
{
    if (bytes < 68 + 80) return false;
    const int32_t n = NPOINTS(p);
    return n >= 2 && n <= PROP_MAX_POINTS && bytes == 68 + 40 * (size_t)n && isfinite(LENGTH(p)) && LENGTH(p) >= 1.0f;
}

static bool addPath(const uint8_t **list, unsigned *count, unsigned max, const uint8_t *p)
{
    if (*count >= max) return false;
    list[(*count)++] = p;
    return true;
}

/* "SCN1", u32 splines, u32 corners of material 0, u32 corners of material 1;
 * then {u32 kind, u32 bytes, spline data} per spline; then the train corners. */
bool propSceneryParse(PropScenery *s, const void *file, size_t size)
{
    const uint8_t *in = file;
    uint32_t count, at = 0;
    size_t off = 16;
    bool ok;
    memset(s, 0, sizeof *s);
    if (!file || size < 16 || memcmp(in, "SCN1", 4)) return false;
    memcpy(&count, in + 4, 4);
    memcpy(s->modelCount, in + 8, 8);
    ok = count <= 64 && s->modelCount[0] <= PROP_MODEL_CORNERS && s->modelCount[1] <= PROP_MODEL_CORNERS &&
         s->modelCount[0] + s->modelCount[1] <= PROP_MODEL_CORNERS && !(s->modelCount[0] % 3) &&
         !(s->modelCount[1] % 3);
    for (uint32_t i = 0; ok && i < count; i++) {
        uint32_t kind, bytes;
        if (size - off < 8) { ok = false; break; }
        memcpy(&kind, in + off, 4);
        memcpy(&bytes, in + off + 4, 4);
        off += 8;
        if (bytes % 4 || bytes > size - off || bytes > PROP_BLOB_BYTES - at) { ok = false; break; }
        uint8_t *p = (uint8_t *)s->blob + at;
        memcpy(p, in + off, bytes);
        off += bytes;
        at += bytes;
        if (!splineOk(p, bytes)) ok = false;
        else if (kind == PROP_SPLINE_TRAIN) ok = addPath(s->trainPath, &s->trains, PROP_MAX_TRAINS, p);
        else if (kind == PROP_SPLINE_PLANE) ok = addPath(s->planePath, &s->planes, PROP_MAX_PLANES, p);
        else if (kind == PROP_SPLINE_BIRDS) ok = addPath(s->birdPath, &s->flockPaths, PROP_MAX_FLOCKS, p);
        else if (kind == PROP_SPLINE_CLOCK_BIG) ok = addPath(s->clockBig, &s->bigCount, PROP_MAX_CLOCKS, p);
        else if (kind == PROP_SPLINE_CLOCK_SMALL) ok = addPath(s->clockSmall, &s->smallCount, PROP_MAX_CLOCKS, p);
        else ok = false;
    }
    const size_t model = ok ? (s->modelCount[0] + s->modelCount[1]) * sizeof(EffectVertex) : 0;
    ok = ok && size - off == model && s->bigCount == s->smallCount;
    if (!ok) { memset(s, 0, sizeof *s); return false; }
    memcpy(s->model, in + off, model);
    s->clocks = s->bigCount;
    if (!model) s->trains = 0;   /* 0x8c0512b2: no Train model, nothing happens */
    return true;
}

static void startMovers(PropScenery *s)
{
    for (unsigned i = 0; i < s->trains; i++) trainInit(&s->train[i], s->trainPath[i]);
    for (unsigned i = 0; i < s->planes; i++) {                                     /* 0x8c04ae14 */
        const float p0 = P0(s->planePath[i]);
        s->plane[i].t = 0.0f;
        s->plane[i].speed = 0x1.7b425ep-3f;                                        /* 0.18518518 */
        if (p0 > 100.0f && 800.0f > p0) s->plane[i].speed = p0 / 10.0f * 1000.0f / 3600.0f / 30.0f;
        s->plane[i].path = (const SceneryPath *)(const void *)s->planePath[i];      /* length at +0x3c */
    }
}

void propSceneryStart(PropScenery *s, bool night, int cars)
{
    s->night = night;
    startMovers(s);
    for (unsigned i = 0; i < s->clocks; i++) clockInit(&s->clock[i], s->clockBig[i], s->clockSmall[i]);
    for (int i = 0; i < 10; i++) s->flap[i] = sinf((float)i * 0x1.41b2f6p-1f) * 0.15f;
    s->flocks = !night && cars < 5 ? s->flockPaths : 0;                            /* 0x8c03e760 */
    for (unsigned i = 0; i < s->flocks; i++) flockInit(&s->flock[i], s->bird[i], s->birdPath[i]);
}

void propSceneryRestart(PropScenery *s)
{
    /* [0x8c10ad9a]: TRAIN and PLANE register their setup again, BIRDS and CLOCK_FACE return early. */
    startMovers(s);
}

void propSceneryStep(PropScenery *s)
{
    for (unsigned i = 0; i < s->trains; i++) trainUpdate(&s->train[i], s->trainPath[i]);
    sceneryPlaneUpdate(s->plane, (int32_t)s->planes, 0);
    for (unsigned i = 0; i < s->flocks; i++) flockUpdate(&s->flock[i], s->bird[i], s->birdPath[i]);
}

/* ---- geometry ---- */

/* The axis-aligned rejection of 0x8c093bb4. */
static bool outside(const float pos[3], const float eye[3], const float limit[3])
{
    return fabsf(pos[0] - eye[0]) > limit[0] || fabsf(pos[1] - eye[1]) > limit[1] || fabsf(pos[2] - eye[2]) > limit[2];
}

static void transform(const float m[16], const float v[3], float out[3])   /* row vectors, 0x8c097690 */
{
    for (int k = 0; k < 3; k++) out[k] = v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k] + m[12 + k];
}

/* v runs the other way on the PICA than in the original's texture coordinates, as in the city meshes. */
static EffectVertex corner(const float p[3], float u, float v, uint8_t grey)
{
    EffectVertex e = { p[0], p[1], p[2], (int16_t)(u * EFFECT_UV_ONE), (int16_t)((1.0f - v) * EFFECT_UV_ONE),
                       grey, grey, grey, 255 };
    return e;
}

/* A strip of n corners as (n - 2) * 3 list corners. */
static unsigned stripToList(const EffectVertex *strip, unsigned n, EffectVertex *out)
{
    unsigned at = 0;
    for (unsigned j = 2; j < n; j++) {
        out[at++] = strip[j & 1 ? j - 1 : j - 2];
        out[at++] = strip[j & 1 ? j - 2 : j - 1];
        out[at++] = strip[j];
    }
    return at;
}

unsigned propSceneryTrainVerts(const PropScenery *s, const float eye[3], float farLimit, unsigned material,
                               EffectVertex *out, unsigned cap)
{
    if (material > 1 || !s->modelCount[material]) return 0;
    const EffectVertex *model = s->model + (material ? s->modelCount[0] : 0);
    const unsigned n = s->modelCount[material];
    /* Trains are drawn with the far limit doubled (0x8c05149c); with a matrix the test adds radius + 5. */
    const float reach = TRAIN_RADIUS + 2.0f * farLimit + 5.0f;
    const float limit[3] = { reach, reach, reach };
    unsigned at = 0;
    for (unsigned t = 0; t < s->trains; t++) {
        for (int car = 0; car < s->train[t].cars; car++) {
            float m[16];
            propSceneryTrainCar(s, t, car, m);
            if (farLimit > 0.0f && outside(m + 12, eye, limit)) continue;
            if (n > cap - at) return at;
            for (unsigned i = 0; i < n; i++, at++) {
                const float v[3] = { model[i].x, model[i].y, model[i].z };
                float w[3];
                transform(m, v, w);
                out[at] = model[i];
                out[at].x = w[0]; out[at].y = w[1]; out[at].z = w[2];
            }
        }
    }
    return at;
}

unsigned propSceneryBirdVerts(const PropScenery *s, const float eye[3], float farLimit, EffectVertex *out,
                              unsigned cap)
{
    /* Quad built by 0x8c03f096: colour 0xff808080; the wing tips (0 and 3) flap. */
    static const float quad[4][3] = { { 0.25f, 0, 0 }, { 0, 0, 0.25f }, { 0, 0, -0.25f }, { -0.25f, 0, 0 } };
    static const float uv[4][2] = { { 1, 1 }, { 1, 0 }, { 0, 1 }, { 0, 0 } };
    const float reach = BIRD_RADIUS + farLimit + 5.0f;
    const float limit[3] = { reach, reach, reach };
    unsigned at = 0;
    for (unsigned f = 0; f < s->flocks; f++) {
        for (int i = 0; i < s->flock[f].count; i++) {
            const PropBird *b = &s->bird[f][i];
            if (farLimit > 0.0f && outside(b->pos, eye, limit)) continue;
            if (6 > cap - at) return at;
            float m[16];
            lookAt(b->dir, m);
            memcpy(m + 12, b->pos, 3 * sizeof(float));
            EffectVertex strip[4];
            for (int k = 0; k < 4; k++) {
                float v[3] = { quad[k][0], quad[k][1], quad[k][2] }, w[3];
                if (k == 0 || k == 3) v[1] = s->flap[b->frame];
                transform(m, v, w);
                strip[k] = corner(w, uv[k][0], uv[k][1], 128);
            }
            at += stripToList(strip, 4, out + at);
        }
    }
    return at;
}

unsigned propSceneryClockVerts(const PropScenery *s, const float eye[3], float farLimit, int hour, int minute,
                               int second, EffectVertex *out, unsigned cap)
{
    const int h = (hour < 0 ? hour + 24 : hour) % 12;
    const float ma = (float)(minute * 60 + second) * 360.0f / 3600.0f * 0x1.1df46ap-6f;
    const float ha = (float)((h * 60 + minute) * 60 + second) * 360.0f / 43200.0f * 0x1.1df46ap-6f;
    /* No matrix: the test is node half extent + far. The render sets half x and y to 1000 (0x8c040f4e);
     * half z is the longest hand of all clocks, which the setup writes over its first 10000
     * (0x8c040a00..0x8c040b3c; the node captured by scenery_v6_oracle.py holds it). */
    float longest = 0.0f;
    for (unsigned c = 0; c < s->clocks; c++) longest = fmaxf(longest, fmaxf(s->clock[c].bigLen, s->clock[c].smallLen));
    const float limit[3] = { 1000.0f + farLimit, 1000.0f + farLimit, longest + farLimit };
    unsigned at = 0;
    for (unsigned c = 0; c < s->clocks; c++) {
        const PropClock *clock = &s->clock[c];
        if (farLimit > 0.0f && outside(clock->centre, eye, limit)) continue;
        if (12 > cap - at) return at;
        for (int hand = 0; hand < 2; hand++) {      /* hour hand first, u 0.5..1; minute hand u 0..0.5 */
            float v[4][3];
            clockHand(v, hand ? ma : ha, hand ? clock->bigLen : clock->smallLen, clock->yaw, hand ? 0.0f : 0.01f);
            const float u0 = hand ? 0.0f : 0.5f;
            EffectVertex strip[4];
            for (int k = 0; k < 4; k++) {
                const float w[3] = { clock->centre[0] + v[k][0], clock->centre[1] + v[k][1], clock->centre[2] + v[k][2] };
                strip[k] = corner(w, u0 + (k & 1 ? 0.5f : 0.0f), k < 2 ? 1.0f : 0.0f, 128);
            }
            at += stripToList(strip, 4, out + at);
        }
    }
    return at;
}

/* 0x8c04b318: 4 quad corners, then (day) 16 trail corners, relative to the head. */
static unsigned planeLocal(const uint8_t *s, float t, float speed, bool night, float head[3], float verts[20][3])
{
    static const float width[8] = { 2.0f, 4.0f, 5.5f, 6.5f, 7.2f, 7.8f, 8.0f, 8.0f };
    const float half = 2.5f;
    float rel[8][3], x, z, len;
    int i, k;
    splineEval(s, t, head);
    for (i = 1; i <= 8; i++) {
        float p[3];
        splineEval(s, t - speed * 200.0f * (float)i, p);
        for (k = 0; k < 3; k++) rel[i - 1][k] = p[k] - head[k];
    }
    x = -rel[0][0] + 0.0f; z = -rel[0][2] + 0.0f;
    { const float v[3] = { x, 0.0f, z }; len = sqrtf(dot3(v, v)); }
    x /= len; z /= len;
    {
        const float q[4][3] = { { (-x - z) * half, 0.0f, (-z + x) * half }, { (-x + z) * half, 0.0f, (-z - x) * half },
                                { (x - z) * half, 0.0f, (x + z) * half }, { (x + z) * half, 0.0f, (z - x) * half } };
        memcpy(verts, q, sizeof q);
    }
    if (night) return 4;
    float (*trail)[3] = verts + 4;
    for (i = 0; i < 16; i++) {
        if (i < 2) { trail[i][0] = 0.0f; trail[i][1] = 0.01f; trail[i][2] = 0.0f; }
        else memcpy(trail[i], rel[i / 2 - 1], sizeof trail[i]);
    }
    for (i = 0; i < 8; i++) {
        float nx = x, nz = z, w = width[i];
        if (i) {
            nx = rel[i - 1][0] - rel[i][0]; nz = rel[i - 1][2] - rel[i][2];
            const float v[3] = { nx, 0.0f, nz };
            len = sqrtf(dot3(v, v)); nx /= len; nz /= len;
        }
        trail[2 * i][0] += w * nz;       trail[2 * i][2] -= nx * w;
        trail[2 * i + 1][0] -= nz * w;   trail[2 * i + 1][2] += w * nx;
    }
    return 20;
}

void propSceneryPlaneVerts(const PropScenery *s, unsigned plane, const float eye[3], float reach,
                           EffectVertex quad[PROP_PLANE_QUAD], EffectVertex trail[PROP_PLANE_TRAIL],
                           unsigned *trailCount)
{
    static const float uv[4][2] = { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 0 } };
    /* Trail colours per pair are 0x9f707070 .. 0x0f000000. Its blend is ONE, ONE (preset 3), which does
     * not use alpha, so only the grey is kept and effects_draw's src*alpha+dst gets alpha 1. */
    static const uint8_t grey[8] = { 0x70, 0x60, 0x50, 0x40, 0x30, 0x20, 0x10, 0x00 };
    float head[3], v[20][3];
    const unsigned n = planeLocal(s->planePath[plane], s->plane[plane].t, s->plane[plane].speed, s->night, head, v);
    float farthest = 0.0f;
    for (unsigned i = 0; i < n; i++) {
        float d2 = 0.0f;
        for (int k = 0; k < 3; k++) {
            v[i][k] += head[k];
            d2 += (v[i][k] - eye[k]) * (v[i][k] - eye[k]);
        }
        if (d2 > farthest) farthest = d2;
    }
    farthest = sqrtf(farthest);
    if (reach > 0.0f && farthest > reach) {
        const float scale = reach / farthest;
        for (unsigned i = 0; i < n; i++)
            for (int k = 0; k < 3; k++) v[i][k] = eye[k] + (v[i][k] - eye[k]) * scale;
    }
    EffectVertex strip[16];
    for (int i = 0; i < 4; i++) strip[i] = corner(v[i], uv[i][0], uv[i][1], 128);
    stripToList(strip, 4, quad);
    *trailCount = 0;
    if (n == 4) return;
    for (int i = 0; i < 16; i++) strip[i] = corner(v[4 + i], uv[i % 4][0], uv[i % 4][1], grey[i / 2]);
    *trailCount = stripToList(strip, 16, trail);
}
