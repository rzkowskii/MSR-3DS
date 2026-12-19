/* See effects_skid.h. Every float operation keeps the original's order (build with -ffp-contract=off):
 * the results are compared bit for bit with the original's. */
#include "effects_skid.h"

#include <math.h>
#include <string.h>

/* Native car record offsets (vehicle_tyre.h, car_pose.h). */
enum {
    CAR_MATRIX = 0x00,
    CAR_DISPLACEMENT = 0x40,
    CAR_HALF_TRACK = 0x3b8,
    CAR_FRONT_Z = 0x3bc,
    CAR_REAR_Z = 0x3c0,
    WHEEL0 = 0x5c,
    WHEEL_STRIDE = 0x6c,
    WHEEL_GROUND = 0x48,
    WHEEL_SLIP = 0x4c,
    WHEEL_SURFACE = 0x5c
};

static float readFloat(const uint8_t *record, unsigned offset)
{
    float value;
    memcpy(&value, record + offset, sizeof value);
    return value;
}

/* SH-4 FTRC saturates; a plain C cast of a huge value would be undefined. */
static int32_t truncate32(float value)
{
    if (value >= 2147483648.0f) return INT32_MAX;
    if (value > -2147483648.0f) return (int32_t)value;
    return INT32_MIN;
}

static int32_t level(float slip) { return truncate32(slip * 160.0f) >> 1; }

static void clearCar(SkidCar *car)
{
    memset(car, 0, sizeof *car);
    for (unsigned i = 0; i < 4; i++) car->strip[i] = car->last[i] = -1;
}

void skidReset(Skid *skid)
{
    memset(skid, 0, sizeof *skid);
    for (unsigned i = 0; i < SKID_NODES; i++) skid->node[i].next = -1;
    for (unsigned i = 0; i < SKID_STRIPS; i++) skid->strips[i].head = -1;
    for (unsigned i = 0; i < SKID_CARS; i++) clearCar(&skid->car[i]);
}

void skidReleaseCar(Skid *skid, unsigned car)
{
    if (car >= SKID_CARS) return;
    SkidCar *state = &skid->car[car];
    for (unsigned i = 0; i < 4; i++) {
        if (state->strip[i] < 0) continue;
        skid->strips[state->strip[i]].used = 0;
        state->strip[i] = state->last[i] = -1;
    }
}

/* Ground point under wheel i, 0.04 above the probed height (0x8c03dd7a..0x8c03de04). */
static void wheelPoint(const uint8_t *record, const float m[16], unsigned i, float p[3])
{
    const float half = readFloat(record, CAR_HALF_TRACK);
    const float offset[3] = {(i & 1u) ? half : -half, 0.0f,
                             readFloat(record, (i & 2u) ? CAR_REAR_Z : CAR_FRONT_Z)};
    p[0] = m[12];
    p[1] = m[13];
    p[2] = m[14];
    for (unsigned r = 0; r < 3; r++)
        for (unsigned c = 0; c < 3; c++) p[c] = p[c] + offset[r] * m[4 * r + c];
    p[1] = readFloat(record, WHEEL0 + WHEEL_STRIDE * i + WHEEL_GROUND) + 0.04f;
}

/* Matrix row 0 flattened and normalised; negated only on the processed path when moving along +row2. */
static void sideVector(const float m[16], const float *displacement, float side[3])
{
    side[0] = m[0];
    side[1] = 0.0f;
    side[2] = m[2];
    if (displacement) {
        const float forward = 0.0f + m[8] * displacement[0] + m[9] * displacement[1] + m[10] * displacement[2];
        if (forward > 0.0f) {
            side[0] = -side[0];
            side[2] = -side[2];
        }
    }
    const float squared = 0.0f + side[0] * side[0] + side[1] * side[1] + side[2] * side[2];
    const float inverse = 1.0f / sqrtf(squared);
    for (unsigned c = 0; c < 3; c++) side[c] = side[c] * inverse;
}

/* Takes the segment at the ring cursor for wheel i. False when no strip slot is free (70 tries), in
 * which case the original abandons the whole update. */
static int takeNode(Skid *skid, SkidCar *state, unsigned i, int16_t *taken)
{
    const int16_t k = (int16_t)skid->nodeCursor;
    for (unsigned s = 0; s < SKID_STRIPS; s++) {
        if (skid->strips[s].head != k) continue;
        skid->strips[s].count--;
        skid->strips[s].head = skid->node[k].next;
        break;
    }
    int16_t strip = state->strip[i];
    if (strip >= 0) {
        skid->node[state->last[i]].next = k;
        skid->node[k].next = -1;
        skid->strips[strip].count++;
        state->last[i] = k;
    } else {
        unsigned tries = 0;
        while (skid->strips[skid->stripCursor].used && skid->strips[skid->stripCursor].head >= 0) {
            skid->stripCursor = (uint16_t)((skid->stripCursor + 1) % SKID_STRIPS);
            if (++tries > 69) return 0;
        }
        strip = (int16_t)skid->stripCursor;
        state->strip[i] = strip;
        state->last[i] = k;
        skid->strips[strip] = (SkidStrip){k, 1, 1};
        skid->stripCursor = (uint16_t)((skid->stripCursor + 1) % SKID_STRIPS);
    }
    skid->node[k].strip = strip;
    *taken = k;
    return 1;
}

/* The processed-car path of 0x8c03dcbc. */
static int updateCar(Skid *skid, SkidCar *state, const uint8_t *record, bool *changed)
{
    float m[16], displacement[3];
    memcpy(m, record + CAR_MATRIX, sizeof m);
    memcpy(displacement, record + CAR_DISPLACEMENT, sizeof displacement);
    for (unsigned i = 0; i < 4; i++) {
        const unsigned wheel = WHEEL0 + WHEEL_STRIDE * i;
        const float slip = readFloat(record, wheel + WHEEL_SLIP);
        int16_t surface;
        memcpy(&surface, record + wheel + WHEEL_SURFACE, sizeof surface);
        float p[3], side[3];
        wheelPoint(record, m, i, p);
        sideVector(m, displacement, side);
        const float half[2] = {side[0] * 0.18f, side[2] * 0.18f};
        if (slip > 0.05f && surface != -1) {
            *changed = true;  /* includes edits to the tail without moving the cursor */
            SkidNode *last = state->strip[i] >= 0 ? &skid->node[state->last[i]] : NULL;
            if (last && 0.5f > sqrtf(0.0f + last->d[0] * last->d[0] + last->d[1] * last->d[1] +
                                     last->d[2] * last->d[2])) {
                for (unsigned c = 0; c < 3; c++) last->d[c] = p[c] - last->p[c];
                memcpy(last->w1, half, sizeof half);
                last->i1 = level(slip);
            } else {
                int16_t k;
                if (!takeNode(skid, state, i, &k)) return 0;
                SkidNode *n = &skid->node[k];
                memcpy(n->p, state->prev[i], sizeof n->p);
                n->w0[0] = state->prevSide[0] * 0.18f; /* the previous wheel's side vector */
                n->w0[1] = state->prevSide[2] * 0.18f;
                n->i0 = level(state->prevSlip[i]);
                for (unsigned c = 0; c < 3; c++) n->d[c] = p[c] - n->p[c];
                memcpy(n->w1, half, sizeof half);
                n->i1 = level(slip);
                n->next = -1;
                skid->nodeCursor = (uint16_t)((skid->nodeCursor + 1) % SKID_NODES);
                skid->node[(skid->nodeCursor + 1) % SKID_NODES].i0 = 0;
            }
        } else if (state->strip[i] >= 0) {
            skid->strips[state->strip[i]].used = 0;
            state->strip[i] = state->last[i] = -1;
        }
        memcpy(state->prev[i], p, sizeof p);
        memcpy(state->prevSide, side, sizeof side);
    }
    return 1;
}

/* Far car with no live strip (0x8c03e192..0x8c03e44e): remember the points and the un-negated side. */
static void rememberCar(SkidCar *state, const uint8_t *record)
{
    float m[16];
    memcpy(m, record + CAR_MATRIX, sizeof m);
    for (unsigned i = 0; i < 4; i++) {
        wheelPoint(record, m, i, state->prev[i]);
        sideVector(m, NULL, state->prevSide);
    }
}

/* SPRAY 0x8c04f858..0x8c04f872, a later task of the same frame. */
static void copySlip(SkidCar *state, const uint8_t *record)
{
    for (unsigned i = 0; i < 4; i++)
        state->prevSlip[i] = readFloat(record, WHEEL0 + WHEEL_STRIDE * i + WHEEL_SLIP);
}

bool skidTick(Skid *skid, const uint8_t *const records[], unsigned count, float cameraX)
{
    bool changed = false;
    if (count > SKID_CARS) count = SKID_CARS;
    for (unsigned c = 0; c < count; c++) {
        const uint8_t *record = records[c];
        if (!record) continue;
        SkidCar *state = &skid->car[c];
        int live = 0;
        for (unsigned i = 0; i < 4; i++) live |= state->strip[i] >= 0;
        /* 0x8c01d9ca(car+0x30, view 0, 80.0): X distance only. */
        const float dx = readFloat(record, CAR_MATRIX + 0x30) - cameraX;
        const float squared = dx * dx;
        if (live || 80.0f * 80.0f > squared + squared + squared) {
            if (!updateCar(skid, state, record, &changed)) break; /* SPRAY is a separate task: its copy still runs */
        } else {
            rememberCar(state, record);
        }
    }
    for (unsigned c = 0; c < count; c++)
        if (records[c]) copySlip(&skid->car[c], records[c]);
    return changed;
}

float skidFogFade(const float point[3], const float camera[3], int fog, int divideBy3)
{
    if (fog != 1 && fog != 2) return 1.0f;
    float depth = fog == 1 ? 40000.0f : 1600.0f; /* squared distances, table 0x8c112158 */
    if (divideBy3) depth = depth * (1.0f / 3.0f);
    const float x = point[0] - camera[0], y = point[1] - camera[1], z = point[2] - camera[2];
    float squared = y * y + x * x + z * z;
    if (squared > depth) squared = depth;
    const float near = depth * 0.1f;
    if (near > squared) return 0.5f + 0.5f * ((near - squared) / near);
    return (depth - squared) / ((1.0f - 0.1f) * depth) * 0.5f;
}

static uint32_t grey(int32_t value, float fade)
{
    return (uint32_t)truncate32((float)value * fade) * 0x010101u;
}

unsigned skidStripVertices(const Skid *skid, unsigned strip, const float camera[3], int fog, int divideBy3,
                           float origin[3], SkidStripVertex *out, unsigned capacity)
{
    if (strip >= SKID_STRIPS || skid->strips[strip].head < 0 || capacity < 4) return 0;
    const SkidNode *head = &skid->node[skid->strips[strip].head];
    memcpy(origin, head->p, sizeof head->p);
    const float fade = skidFogFade(head->p, camera, fog, divideBy3);
    out[0] = (SkidStripVertex){{-head->w0[0] + 0.0f, 0.0f, -head->w0[1] + 0.0f}, 0.0f, 0.0f, grey(head->i0, fade)};
    out[1] = (SkidStripVertex){{head->w0[0] + 0.0f, 0.0f, head->w0[1] + 0.0f}, 1.0f, 0.0f, grey(head->i1, fade)};
    float sum[3] = {0.0f, 0.0f, 0.0f};
    unsigned count = 2, segments = 0;
    for (int k = skid->strips[strip].head; k >= 0 && segments < SKID_NODES && count + 2 <= capacity;
         k = skid->node[k].next) {
        const SkidNode *n = &skid->node[k];
        for (unsigned c = 0; c < 3; c++) sum[c] = sum[c] + n->d[c];
        const float v = (float)++segments;
        /* The u=0 edge takes the start level and the u=1 edge the end level: the original's quirk. */
        out[count++] = (SkidStripVertex){{sum[0] - n->w1[0], sum[1], sum[2] - n->w1[1]}, 0.0f, v, grey(n->i0, fade)};
        out[count++] = (SkidStripVertex){{sum[0] + n->w1[0], sum[1], sum[2] + n->w1[1]}, 1.0f, v, grey(n->i1, fade)};
    }
    return count;
}

static EffectVertex effectVertex(const float origin[3], const SkidStripVertex *s)
{
    /* The texture clamps, so v above 1 reads the same as 1. The pack stores row 0 at the GPU's v = 1. */
    const float v = s->v > 1.0f ? 1.0f : s->v;
    return (EffectVertex){origin[0] + s->pos[0], origin[1] + s->pos[1], origin[2] + s->pos[2],
                          (int16_t)(s->u * EFFECT_UV_ONE), (int16_t)((1.0f - v) * EFFECT_UV_ONE),
                          (uint8_t)(s->colour >> 16), (uint8_t)(s->colour >> 8), (uint8_t)s->colour, 255};
}

/* Shared by the simulation-thread builder and its host reference, off the stack. */
static SkidStripVertex strip[2 * SKID_NODES + 2];

void skidMeshBuild(SkidMesh *mesh, const Skid *skid)
{
    static const float zero[3] = {0};
    mesh->count = mesh->corners = 0;
    for (unsigned s = 0; s < SKID_STRIPS; ++s) {
        mesh->first[s] = (uint16_t)mesh->count;
        mesh->fade[s] = 1.0f;
        if (skid->strips[s].head < 0) continue;
        float origin[3];
        const unsigned capacity = 2 + (SKID_CORNERS - mesh->corners) / 3;
        const unsigned count = skidStripVertices(skid, s, zero, 0, 0, origin, strip, capacity);
        for (unsigned i = 0; i < count; ++i) {
            mesh->vertices[mesh->count++] = effectVertex(origin, strip + i);
            if (i < 2) continue;
            /* Preserve packet order, including the winding of every other triangle. */
            mesh->indices[mesh->corners++] = (uint16_t)(mesh->count - 3);
            mesh->indices[mesh->corners++] = (uint16_t)(mesh->count - 2);
            mesh->indices[mesh->corners++] = (uint16_t)(mesh->count - 1);
        }
    }
    mesh->first[SKID_STRIPS] = (uint16_t)mesh->count;
}

static void tint(EffectVertex *v, int32_t levelValue, float fade)
{
    const uint32_t colour = grey(levelValue, fade);
    v->r = (uint8_t)(colour >> 16);
    v->g = (uint8_t)(colour >> 8);
    v->b = (uint8_t)colour;
}

unsigned skidMeshView(SkidMesh *mesh, const Skid *skid, const float camera[3], int fog, int divideBy3,
                      float limit, uint16_t *clipped)
{
    if (!mesh->count) return 0;
    for (unsigned s = 0; s < SKID_STRIPS; ++s) {
        unsigned i = mesh->first[s];
        if (i == mesh->first[s + 1]) continue;
        const SkidNode *n = &skid->node[skid->strips[s].head];
        const float fade = skidFogFade(n->p, camera, fog, divideBy3);
        if (fade == mesh->fade[s]) continue;
        mesh->fade[s] = fade;
        /* The first node supplies both the initial edge and the next pair. */
        tint(mesh->vertices + i++, n->i0, fade);
        tint(mesh->vertices + i++, n->i1, fade);
        while (i < mesh->first[s + 1]) {
            tint(mesh->vertices + i++, n->i0, fade);
            tint(mesh->vertices + i++, n->i1, fade);
            if (i < mesh->first[s + 1]) n = &skid->node[n->next];
        }
    }
    if (!(limit > 0.0f)) return mesh->corners;
    /* Mirror: preserve the old per-axis, per-triangle reach test, computing
     * each corner's mask once. Do not compact or reorder the main view. */
    uint8_t outside[SKID_VERTICES];
    for (unsigned i = 0; i < mesh->count; ++i) {
        const EffectVertex *v = &mesh->vertices[i];
        outside[i] = (fabsf(v->x - camera[0]) > limit) |
                     ((fabsf(v->y - camera[1]) > limit) << 1) |
                     ((fabsf(v->z - camera[2]) > limit) << 2);
    }
    unsigned kept = 0;
    for (unsigned i = 0; i < mesh->corners; i += 3) {
        const uint16_t *tri = mesh->indices + i;
        if (outside[tri[0]] & outside[tri[1]] & outside[tri[2]]) continue;
        clipped[kept++] = tri[0];
        clipped[kept++] = tri[1];
        clipped[kept++] = tri[2];
    }
    return kept;
}

size_t skidTriangles(const Skid *skid, const float camera[3], int fog, int divideBy3, EffectVertex *out,
                     size_t capacity)
{
    size_t used = 0;
    for (unsigned s = 0; s < SKID_STRIPS; s++) {
        float origin[3];
        const unsigned count = skidStripVertices(skid, s, camera, fog, divideBy3, origin, strip, 2 * SKID_NODES + 2);
        for (unsigned i = 0; i + 2 < count && used + 3 <= capacity; i++)
            for (unsigned j = 0; j < 3; j++) out[used++] = effectVertex(origin, &strip[i + j]);
    }
    return used;
}
