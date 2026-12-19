/* See effects_smoke.h. Every float operation keeps the original's order (build with -ffp-contract=off). */
#include "effects_smoke.h"

#include <math.h>

/* Native car record offsets. */
enum {
    CAR_DISPLACEMENT = 0x40,
    CAR_HALF_TRACK = 0x3b8,
    CAR_FRONT_Z = 0x3bc,
    CAR_REAR_Z = 0x3c0,
    WHEEL0 = 0x5c,
    WHEEL_STRIDE = 0x6c,
    WHEEL_GROUND = 0x48,
    WHEEL_SLIP = 0x4c,
    WHEEL_RADIUS = 0x54,
    WHEEL_SURFACE = 0x5c
};

/* Multiple additive sprites can expose even faint non-black compression noise
 * at the edge as a bright rectangle. Fade the outside eighth of each side
 * to black once in the decoded copy. The pack and particle geometry stay intact. */
void smokeFeather565(uint16_t *pixels, unsigned width, unsigned height)
{
    if (!pixels || !width || !height || (width | height) & 7u) return;
    static const unsigned spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    const unsigned band = (width < height ? width : height) / 8u;
    for (unsigned y = 0; y < height; y++) {
        const unsigned dy = y < height / 2 ? y : height - 1u - y;
        for (unsigned x = 0; x < width; x++) {
            const unsigned dx = x < width / 2 ? x : width - 1u - x;
            const unsigned d = dx < dy ? dx : dy;
            if (d >= band) continue;
            const size_t i = (y / 8u * (width / 8u) + x / 8u) * 64u + spread[x & 7u] + 2u * spread[y & 7u];
            const unsigned v = pixels[i];
            const unsigned r = (v >> 11) * d / band, g = ((v >> 5) & 63u) * d / band, b = (v & 31u) * d / band;
            pixels[i] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

void smokeReset(Spray *spray, bool night)
{
    memset(spray, 0, sizeof *spray);
    /* The original hands out slot 239 first (oracle). */
    for (int i = 0; i < SPRAY_SLOTS; i++) spray->slot[i].next = (int16_t)(i - 1);
    spray->free = SPRAY_SLOTS - 1;
    spray->used = -1;
    spray->debrisAlpha = night ? 64 : 128;
}

static uint8_t smokeByAge(float life)
{
    return life > 10.0f * 0.6f ? SPRAY_TEX_SMOKE : life > 10.0f * 0.3f ? SPRAY_TEX_SMOKE2 : SPRAY_TEX_SMOKE3;
}

/* SH-4 FTRC of a small value, then the byte the original stores. */
static uint8_t toByte(float value) { return (uint8_t)(int32_t)value; }

static void age(Spray *spray)
{
    int16_t *link = &spray->used;
    while (*link >= 0) {
        const int16_t index = *link;
        SprayParticle *p = &spray->slot[index];
        for (unsigned i = 0; i < 3; i++) p->pos[i] = p->pos[i] + p->vel[i];
        p->size = p->size + p->grow;
        float *v = p->vel;
        const float life = p->life;
        if (p->type == SPRAY_SMOKE) {
            for (unsigned i = 0; i < 3; i++) v[i] = v[i] * 0.5f;
            p->alpha = toByte(life * (25.0f / 10.0f));
            p->texture = smokeByAge(life);
        } else if (p->type == SPRAY_WET) {
            v[0] = v[0] * 0.7f;
            v[1] = v[1] * 0.9f;
            v[2] = v[2] * 0.7f;
            p->alpha = toByte(life * (50.0f / 5.0f));
            p->texture = smokeByAge(life);
        } else {
            if (p->pos[1] > p->floor) {
                v[0] = v[0] * 0.99f;
                v[2] = v[2] * 0.99f;
                v[1] = v[1] + -0.02f;
            } else if (p->type == SPRAY_GRAVEL) { /* bounces */
                v[0] = v[0] * 0.5f;
                v[2] = v[2] * 0.5f;
                p->pos[1] = p->floor;
                v[1] = -(v[1] * 0.5f);
            } else { /* grass dies where it lands */
                p->life = 1.0f;
            }
            p->alpha = spray->debrisAlpha;
        }
        p->life = p->life - 1.0f;
        if (p->life > 0.0f) {
            link = &p->next;
        } else {
            *link = p->next;
            p->next = spray->free;
            spray->free = index;
            spray->count--;
        }
    }
}

/* NULL when the pool is full. The brightness byte is left as the slot last had it: the original does not
 * write it here, so a new particle is drawn with it until its first ageing. */
static SprayParticle *alloc(Spray *spray, uint8_t type, unsigned car, unsigned wheel, const float pos[3],
                            const float vel[3])
{
    const int16_t index = spray->free;
    if (index < 0) return NULL;
    SprayParticle *p = &spray->slot[index];
    spray->free = p->next;
    p->next = spray->used;
    spray->used = index;
    spray->count++;
    p->type = type;
    p->car = (uint8_t)car;
    p->wheel = (uint8_t)wheel;
    memcpy(p->pos, pos, sizeof p->pos);
    memcpy(p->vel, vel, sizeof p->vel);
    memset(p->jitter, 0, sizeof p->jitter);
    p->floor = 0.0f;
    return p;
}

/* Car matrix (rows 0..2 axes, row 3 position) applied to a point in the car (0x8c097690). */
static void wheelSpot(const uint8_t *record, unsigned wheel, float y, float out[3])
{
    const float half = effectsRecordFloat(record, CAR_HALF_TRACK);
    const float local[3] = {(wheel & 1u) ? half : -half, y,
                            effectsRecordFloat(record, (wheel & 2u) ? CAR_REAR_Z : CAR_FRONT_Z)};
    for (unsigned i = 0; i < 3; i++) {
        float value = effectsRecordFloat(record, 0x30 + 4 * i);
        for (unsigned row = 0; row < 3; row++) value = value + local[row] * effectsRecordFloat(record, 16 * row + 4 * i);
        out[i] = value;
    }
}

static void spawn(Spray *spray, const uint8_t *record, unsigned car, int rain, uint32_t *rand)
{
    float v[3];
    for (unsigned i = 0; i < 3; i++) v[i] = effectsRecordFloat(record, CAR_DISPLACEMENT + 4 * i);
    const float speed = sqrtf(v[1] * v[1] + v[0] * v[0] + v[2] * v[2]);
    for (unsigned j = 0; j < 4; j++) {
        const unsigned wheel = WHEEL0 + WHEEL_STRIDE * j;
        const float ground = effectsRecordFloat(record, wheel + WHEEL_GROUND);
        const float slip = effectsRecordFloat(record, wheel + WHEEL_SLIP);
        int16_t surface;
        memcpy(&surface, record + wheel + WHEEL_SURFACE, sizeof surface);
        float pos[3], vel[3];
        if (surface == 1 && speed > 0.05f && effectsRand(rand) % 100 < 10) {
            wheelSpot(record, j, 0.0f, pos);
            const float flat[3] = {v[0], 0.0f, v[2]};
            for (unsigned i = 0; i < 3; i++) vel[i] = flat[i] * ((float)(effectsRand(rand) % 101) / 1000.0f + 0.5f);
            SprayParticle *p = alloc(spray, SPRAY_GRASS, car, j, pos, vel);
            if (p) {
                p->size = 0.025f;
                p->grow = 0.0f;
                p->texture = SPRAY_TEX_GRASS;
                p->life = 30.0f;
                p->vel[1] = 0.1f + (float)(effectsRand(rand) % 100) / 1000.0f;
                p->pos[1] = p->floor = ground + p->size;
            }
        } else if (surface == 2 && speed > 0.05f && effectsRand(rand) % 100 < 10) {
            wheelSpot(record, j, 0.0f, pos);
            const float flat[3] = {v[0], 0.0f, v[2]};
            for (unsigned i = 0; i < 3; i++) vel[i] = flat[i] * (0.5f + 0.001f * (float)(effectsRand(rand) % 100));
            SprayParticle *p = alloc(spray, SPRAY_GRAVEL, car, j, pos, vel);
            if (p) {
                p->size = 0.025f;
                p->grow = 0.0f;
                p->life = 30.0f;
                p->vel[1] = 0.1f + (float)(effectsRand(rand) % 100) / 1000.0f;
                p->pos[1] = p->floor = ground + p->size;
                p->texture = (uint8_t)(SPRAY_TEX_GRAVEL + effectsRand(rand) % 3);
            }
        }
        if (slip > 1.2f && surface != -1) {
            wheelSpot(record, j, -effectsRecordFloat(record, wheel + WHEEL_RADIUS), pos);
            const float lift[3] = {v[0], 0.05f, v[2]};
            for (unsigned i = 0; i < 3; i++) vel[i] = lift[i] * (0.5f + 0.001f * (float)(effectsRand(rand) % 1000));
            SprayParticle *p = alloc(spray, SPRAY_SMOKE, car, j, pos, vel);
            if (p) {
                for (unsigned i = 0; i < 4; i++) p->jitter[i] = (uint8_t)(effectsRand(rand) % 256);
                p->size = 0.2f;
                p->grow = 0.05f + (float)(effectsRand(rand) % 50) / 1000.0f;
                p->texture = SPRAY_TEX_SMOKE;
                p->pos[1] = ground + 0.5f * p->size;
                const float s = fminf(fmaxf(slip, 0.0f), 1.0f);
                p->life = 10.0f + 10.0f * (s * s);
            }
        }
    }
    if (rain && speed > 0.05f) {
        /* The size factor [0x8c112480] is 0.0 and nothing writes it: these have no area, but take slots. */
        const float k = speed * 0.0f;
        for (unsigned j = 0; j < 4; j++) {
            float pos[3];
            wheelSpot(record, j, 0.0f, pos);
            const float vel[3] = {v[0], 0.05f * k, v[2]};
            SprayParticle *p = alloc(spray, SPRAY_WET, car, j, pos, vel);
            if (p) {
                p->life = 5.0f;
                p->size = 0.2f * k;
                p->grow = 0.1f * k;
                p->texture = SPRAY_TEX_SMOKE;
            }
        }
    }
}

void smokeTick(Spray *spray, const uint8_t *const records[], unsigned count, int rain, uint32_t *rand)
{
    age(spray);
    for (unsigned i = 0; i < count; i++)
        if (records[i]) spawn(spray, records[i], i, rain, rand);
}

unsigned smokeDrawTexture(uint8_t texture)
{
    static const uint8_t draw[] = {0, 1, 2, 0, 0, 0, 1};
    return texture < sizeof draw ? draw[texture] : 0;
}

size_t smokeTriangles(const Spray *spray, unsigned drawTexture, const EffectCamera *camera, int viewedCar,
                      EffectVertex *out, size_t capacity)
{
    /* 0x8c05004e: an attached view hides front wheel particles, but the original decides it once, from the
     * newest particle's car, and then applies it to every car's particles. */
    const bool hideFront = spray->used >= 0 && viewedCar >= 0 && spray->slot[spray->used].car == viewedCar;
    size_t n = 0;
    for (int16_t i = spray->used; i >= 0 && n + 6 <= capacity; i = spray->slot[i].next) {
        const SprayParticle *p = &spray->slot[i];
        if (smokeDrawTexture(p->texture) != drawTexture || (hideFront && p->wheel <= 1)) continue;
        if (!p->alpha) continue; /* adds black */
        if (p->size == 0.0f && !p->jitter[0] && !p->jitter[1] && !p->jitter[2]) continue; /* no area */
        float at[3];
        effectsCameraSpace(camera, p->pos, at);
        if (!(at[2] > EFFECTS_NEAR_DEPTH)) continue;
        /* A square in the original's pixels: half side 4 * size * focal / w, each jitter byte 2 * focal /
         * (256 * w) more on its side; in the world it is taller than wide by the pixel aspect. */
        const float h = 4.0f * p->size / EFFECTS_W_PER_UNIT;
        const float step = 2.0f / (256.0f * EFFECTS_W_PER_UNIT);
        const float j0 = (float)p->jitter[0] * step, j1 = (float)p->jitter[1] * step,
                    j2 = (float)p->jitter[2] * step;
        const float right = h + j0, left = -(h + j2);
        const float aspect = effectsPixelAspect(camera);
        const float top0 = (h + j1) / aspect, top1 = (h + j2) / aspect;
        const float bottom = -h / aspect;
        const uint8_t g = p->alpha;
        const EffectVertex quad[4] = {
            effectsCameraVertex(camera, p->pos, right, top0, 1.0f, 0, 0, g, g, g),
            effectsCameraVertex(camera, p->pos, left, top1, 1.0f, 1, 0, g, g, g),
            effectsCameraVertex(camera, p->pos, right, bottom, 1.0f, 0, 1, g, g, g),
            effectsCameraVertex(camera, p->pos, left, bottom, 1.0f, 1, 1, g, g, g),
        };
        effectsQuad(quad, out + n);
        n += 6;
    }
    return n;
}
