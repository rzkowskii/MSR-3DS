#include "race_cars.h"
#include "ai_race.h"
#include <math.h>
#include <string.h>
/* N-car glue for the original CARS task tick 0x8c03bad4. Not original code itself: it sequences the verified ports
 * (vehicle_sim.c halves, carpairs_step.c, collision_step.c, ai_race.c) and owns the native-layout body image.
 * See race_cars.h and qa/integration/OPPONENTS-WIRE.md. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

#define A(rc, off) ((rc)->world.base + (uint32_t)(off))
static uint8_t *P(RaceCars *rc, uint32_t addr) { return rc->image + (addr - rc->world.base); }
static const uint8_t *PC(const RaceCars *rc, uint32_t addr) { return rc->image + (addr - rc->world.base); }
static void wf(RaceCars *rc, uint32_t a, float v) { memcpy(P(rc, a), &v, 4); }
static void wu(RaceCars *rc, uint32_t a, uint32_t v) { memcpy(P(rc, a), &v, 4); }
static float rf(const RaceCars *rc, uint32_t a) { float v; memcpy(&v, PC(rc, a), 4); return v; }
static uint8_t r8(const RaceCars *rc, uint32_t a) { return *PC(rc, a); }
static uint32_t bodyAddr(const RaceCars *rc, int i) { return rc->world.base + RACE_CARS_BODY_OFF + (uint32_t)i * RACE_CARS_BODY_STRIDE; }
static uint32_t shapeAddr(const RaceCars *rc, int i) { return rc->world.base + RACE_CARS_SHAPE_OFF + (uint32_t)i * RACE_CARS_SHAPE_STRIDE; }

void raceCarsGridSlot(float sx, float sz, float dx, float dz, int k, float *x, float *z)
{
    float l = sqrtf(dx * dx + dz * dz);
    if (!(l > 0)) { *x = sx; *z = sz; return; }
    dx /= l; dz /= l;
    int row = (k + 1) / 2;                 /* 1,1,2,2,3 */
    float side = (k & 1) ? -1.5f : 1.5f;   /* right-hand vector of travel (dx,dz) is (dz,-dx) */
    *x = sx - dx * 6.0f * (float)row + dz * side;
    *z = sz - dz * 6.0f * (float)row - dx * side;
}

static const float table[6][2] = {{-1.6f, 0.0f}, {1.6f, 1.5f}, {-1.6f, 10.0f}, {1.6f, 11.5f}, {-1.6f, 20.0f}, {1.6f, 21.5f}};

void raceCarsGridPlayer(float *x, float *z, float dx, float dz, int playerSlot)
{
    float l = sqrtf(dx * dx + dz * dz);
    if (!(l > 0) || playerSlot < 1 || playerSlot > 5) return;
    dx /= l; dz /= l;
    float side = table[playerSlot][0], back = table[playerSlot][1];
    *x = *x - dz * side - dx * back;
    *z = *z + dx * side - dz * back;
}

void raceCarsGridRetail(float px, float pz, float dx, float dz, int slot, int playerSlot, float *x, float *z)
{
    float l = sqrtf(dx * dx + dz * dz);
    if (!(l > 0) || slot < 0 || slot > 5 || playerSlot < 0 || playerSlot > 5) { *x = px; *z = pz; return; }
    dx /= l; dz /= l;
    float side = table[slot][0] - table[playerSlot][0], back = table[slot][1] - table[playerSlot][1];
    *x = px - dz * side - dx * back;       /* row0 = (-dz, dx), back row = (-dx, -dz) */
    *z = pz + dx * side - dz * back;
}

bool raceCarsGridSpread(const AiPath *path, int k, int carCount, float *x, float *z, float *dirX, float *dirZ)
{
    if (!path || !path->base || path->count < 2 || carCount < 2 || k < 1 || k >= carCount) return false;
    int seg = (path->count / carCount) * k;
    if (seg >= path->count) return false;
    const uint8_t *s = path->base + (size_t)seg * AI_SEG_SIZE;
    const uint8_t *n = path->base + (size_t)((seg + 1) % path->count) * AI_SEG_SIZE;
    float fx = aiSegF(n, 0) - aiSegF(s, 0), fz = aiSegF(n, 8) - aiSegF(s, 8);
    float l = sqrtf(fx * fx + fz * fz);
    if (!(l > 1e-4f) || !isfinite(l)) return false;
    *x = aiSegF(s, 0); *z = aiSegF(s, 8); *dirX = fx / l; *dirZ = fz / l;
    return true;
}

void raceCarsImageInit(RaceCars *rc, const CollisionGrid *grid)
{
    memset(rc->image, 0, sizeof rc->image);
    CarpairsWorld *w = &rc->world;
    memset(w, 0, sizeof *w);
    w->image = rc->image; w->base = RACE_CARS_IMAGE_BASE; w->size = RACE_CARS_IMAGE_SIZE;
    w->pool = RACE_CARS_IMAGE_BASE + RACE_CARS_POOL_OFF;
    w->grid = grid;
    w->wallsDisabled = false;              /* 0x8c114894 == 0 in the image */
    w->speedWeights = false; w->speedWeight = 10.0f;
    w->maxSubsteps = 400;                  /* port-only safety cap, as in tools/check_carpairs.py */
    /* Pool (0x8c545758) as the init 0x8c09d48e leaves it: stamp, free list over every node, empty active list and hash.
     * UNVERIFIED: 0x8c09d48e itself was not decoded; carpairsStep only needs a consistent free list and empty hash. */
    uint32_t pool = w->pool;
    wu(rc, pool + 0, 1u);
    for (uint32_t k = 0; k < RACE_CARS_NODES; k++) {
        uint32_t n = A(rc, RACE_CARS_NODE_OFF + k * RACE_CARS_NODE_STRIDE);
        wu(rc, n, k + 1 < RACE_CARS_NODES ? n + RACE_CARS_NODE_STRIDE : 0u);
    }
    wu(rc, pool + 4, A(rc, RACE_CARS_NODE_OFF));
    wu(rc, pool + 0x2190, 0); wf(rc, pool + 0x2194, 0.3f); wu(rc, pool + 0x2198, 0);
}

/* 0x8c09d830 fields + the template fields collision_step.c takes from VehicleSim.bodyTemplate every tick. The body's persistent
 * solver state (+0x5c..+0x70, +0x88 world hull, +0xd0.. saved pose) stays in the image across ticks, as in the original. */
void raceCarsPutBody(RaceCars *rc, int i, const CollisionStepBody *b, uint32_t next)
{
    uint32_t a = bodyAddr(rc, i), sh = shapeAddr(rc, i);
    wu(rc, a + 0, next);
    wf(rc, a + 0x04, b->solver.position.x); wf(rc, a + 0x08, b->solver.position.z);
    wf(rc, a + 0x0c, b->orientationCos); wf(rc, a + 0x10, b->orientationSin);
    wf(rc, a + 0x14, b->solver.velocity.x); wf(rc, a + 0x18, b->solver.velocity.z); wf(rc, a + 0x1c, b->solver.angularRate);
    wf(rc, a + 0x44, b->extentX); wf(rc, a + 0x48, b->extentZ); wf(rc, a + 0x4c, b->radius);
    wf(rc, a + 0x50, b->solver.inverseInertia); wf(rc, a + 0x54, b->solver.weight); wf(rc, a + 0x58, b->baseWeight);
    *P(rc, a + 0x5f) = b->pending; *P(rc, a + 0x60) = (uint8_t)b->solver.isStatic;
    wu(rc, a + 0xc8, sh);
    wu(rc, sh, b->hullCount);
    for (uint32_t k = 0; k < 8; k++) {
        wf(rc, sh + 4 + 8 * k, k < b->hullCount ? b->hull[k].x : 0.0f);
        wf(rc, sh + 8 + 8 * k, k < b->hullCount ? b->hull[k].z : 0.0f);
    }
}

/* The fields 0x8c09d888 reads back (+0x04..+0x1c, +0x62/+0x63, +0x64..+0x70) plus the solver bookkeeping. b must hold the
 * exported body (template fields). */
void raceCarsGetBody(const RaceCars *rc, int i, CollisionStepBody *b)
{
    uint32_t a = bodyAddr(rc, i);
    b->solver.position.x = rf(rc, a + 0x04); b->solver.position.z = rf(rc, a + 0x08);
    b->orientationCos = rf(rc, a + 0x0c); b->orientationSin = rf(rc, a + 0x10);
    b->solver.velocity.x = rf(rc, a + 0x14); b->solver.velocity.z = rf(rc, a + 0x18); b->solver.angularRate = rf(rc, a + 0x1c);
    b->solver.weight = rf(rc, a + 0x54);
    b->solver.contactClass = (int8_t)r8(rc, a + 0x5c); b->contactCount = r8(rc, a + 0x5d); b->pending = r8(rc, a + 0x5f);
    b->solver.hitMask = (int8_t)r8(rc, a + 0x62); b->solver.closingFlag = (int8_t)r8(rc, a + 0x63);
    b->solver.record.x = rf(rc, a + 0x64); b->solver.record.z = rf(rc, a + 0x68);
    b->solver.recordNormal.x = rf(rc, a + 0x6c); b->solver.recordNormal.z = rf(rc, a + 0x70);
    b->aabbMinX = rf(rc, a + 0x34); b->aabbMinZ = rf(rc, a + 0x38); b->aabbMaxX = rf(rc, a + 0x3c); b->aabbMaxZ = rf(rc, a + 0x40);
}

static void drop(RaceCars *rc, int i)
{
    if (i <= 0 || !rc->car[i].live) return;
    rc->car[i].live = false; rc->failures++;
}

int raceCarsInit(RaceCars *rc, VehicleSim *player, const ContactBody *body, const CollisionGrid *grid,
                 const VehicleSimConfig *playerConfig, const Route *route,
                 const RaceOpponentSpec *opp, int oppCount, bool pairs)
{
    if (!rc || !player || !body || !grid || !playerConfig || oppCount < 0 || (oppCount && !opp)) return 0;
    memset(rc, 0, sizeof *rc);
    rc->pairs = pairs;
    VehicleSimState st;
    vehicleSimGetState(player, &st);
    rc->car[0] = (RaceCar){.sim = player, .source = RACE_INPUT_PAD, .live = true};
    rc->car[0].drawOffset = st.y - player->spawnGroundY;
    int n = 1;
    for (int k = 0; k < oppCount && n < RACE_CARS_MAX; k++) {
        const RaceOpponentSpec *o = &opp[k];
        if (!o->params) { rc->failures++; continue; }
        VehicleSimConfig vc = *playerConfig;
        vc.control = (o->source == RACE_INPUT_GHOST) ? 2 : 0; vc.slot = n; vc.sharedGround = &player->ground;   /* AI/Ghost car, list slot n */
        VehicleSim *s = &rc->own[n - 1];
        if (vehicleSimInit(s, o->params, o->body ? o->body : body, grid, &vc, o->spawnX, o->spawnZ, o->dirX, o->dirZ)) { rc->failures++; continue; }
        RaceInputSource src = o->source;
        if (src == RACE_INPUT_PAD) src = RACE_INPUT_SCRIPT;                       /* one human only (+0x410 numbering) */
        DriveReplaySim *script = NULL;
        if (src == RACE_INPUT_SCRIPT) {
            DriveReplaySimConfig dc;
            driveReplaySimConfigForRate(&dc, vc.tickRate);
            dc.laneOffset = o->laneOffset;
            script = &rc->script[n - 1];
            if (!route || driveReplaySimInit(script, route, &dc)) { vehicleSimFree(s); rc->failures++; continue; }
        }
        vehicleSimGetState(s, &st);
        rc->car[n] = (RaceCar){.sim = s, .source = src, .script = script, .live = true, .rosterSlot = k + 1,
                              .cardefPlus1 = o->cardefPlus1, .ident = o->ident};
        rc->car[n].drawOffset = st.y - s->spawnGroundY;
        n++;
    }
    rc->count = n;
    raceCarsImageInit(rc, grid);
    for (int i = 0; i < n; i++) {
        CollisionStepBody b;
        vehicleSimBodyExport(rc->car[i].sim, &b);
        raceCarsPutBody(rc, i, &b, 0);
    }
    return n;
}

void raceCarsFree(RaceCars *rc)
{
    if (!rc) return;
    for (int i = 1; i < rc->count; i++) vehicleSimFree(rc->car[i].sim);
    /* Retain car[] roster identities for diagnostics after simulation failure. */
    rc->count = 0;
    rc->brain = NULL;   /* aiRaceUnload may follow; a later race without opponents must not reach it */
}

void raceCarsSetRunning(RaceCars *rc, int running)
{
    if (aiRacePlayerDone(rc)) running = 1;   /* the original holds nobody after the finish */
    for (int i = 0; i < rc->count; i++) if (rc->car[i].live) vehicleSimSetRunning(rc->car[i].sim, running);
}

void raceCarsSetCar0Ai(RaceCars *rc)
{
    if (rc && rc->count >= 1) rc->car[0].source = RACE_INPUT_AI;
}

/* Per-body path (pairs off, original [carset+0x1df14] != 0, or the fallback after a rejected carpairsStep frame). */
static int collidePerBody(RaceCars *rc, const CollisionGrid *grid)
{
    for (int i = 0; i < rc->count; i++) {
        if (!rc->car[i].live) continue;
        int r = vehicleSimCollide(rc->car[i].sim, grid);
        if (r) { if (i == 0) return 20 + r; drop(rc, i); }
    }
    return 0;
}

/* physics block: 0x8c09d830 for every car, one 0x8c09c214(list, 1), 0x8c09d888 for every car */
static int collide(RaceCars *rc, const CollisionGrid *grid)
{
    if (!rc->pairs) return collidePerBody(rc, grid);
    /* The original runs the multi-body pass from the start word on (0x8c03be04). */
    if (rc->brain ? !aiRaceStarted(rc) : !vehicleSimBodyCollisionActive(rc->car[0].sim)) {
        for (int i = 0; i < rc->count; i++)
            if (rc->car[i].live) rc->car[i].sim->lastContacts = 0;
        return 0;
    }
    CollisionStepBody b[RACE_CARS_MAX];
    uint32_t next = 0;
    for (int i = rc->count - 1; i >= 0; i--) {
        if (!rc->car[i].live) continue;
        if (vehicleSimBodyExport(rc->car[i].sim, &b[i])) { if (i == 0) return 21; drop(rc, i); continue; }
        raceCarsPutBody(rc, i, &b[i], next);
        next = bodyAddr(rc, i);
    }
    uint32_t list = A(rc, RACE_CARS_LIST_OFF);
    wu(rc, list, next);
    if (!carpairsStep(&rc->world, list, true, &rc->last)) {
        /* Rejected frame: car records are untouched (import has not run). Rebuild the image and use the per-body path. */
        rc->failures++;
        raceCarsImageInit(rc, grid);
        return collidePerBody(rc, grid);
    }
    rc->pairContacts += rc->last.pairContacts;
    for (int i = 0; i < rc->count; i++) {
        RaceCar *c = &rc->car[i];
        if (!c->live) continue;
        raceCarsGetBody(rc, i, &b[i]);
        c->sim->lastContacts = b[i].contactCount;          /* diagnostic: contacts registered in the last substep */
        if (vehicleSimBodyImport(c->sim, &b[i])) { if (i == 0) return 23; drop(rc, i); continue; }
        uint16_t fl; memcpy(&fl, c->sim->car + 0x344, 2);
        c->pairFrames += fl == 8;
    }
    return 0;
}

int raceCarsTick(RaceCars *rc, const CollisionGrid *grid, const VehicleSimInput *playerInput)
{
    rc->ticks++;
    if (rc->brain) aiRaceTickBegin(rc);
    /* Test driver (RACE_INPUT_SCRIPT): reads the state left by the previous tick. */
    for (int i = 1; i < rc->count; i++) {
        RaceCar *c = &rc->car[i];
        if (c->source != RACE_INPUT_GHOST) c->input = (VehicleSimInput){0};
        if (!c->live || c->source != RACE_INPUT_SCRIPT || !c->sim->running) continue;
        VehicleSimState st; vehicleSimGetState(c->sim, &st);
        Race r = {.x = st.x, .y = st.y, .z = st.z, .yaw = st.yaw, .speed = st.speed};
        driveReplaySimInput(c->script, &r, &c->input.steer, &c->input.pedal);
    }
    /* LOOP A, i = 0..n-1 */
    for (int i = 0; i < rc->count; i++) {
        RaceCar *c = &rc->car[i];
        if (!c->live) continue;
        if (i == 0 && c->source == RACE_INPUT_PAD) c->input = *playerInput;
        if (rc->brain) aiRaceCarBegin(rc, i);
        int r;
        if ((c->source == RACE_INPUT_AI && rc->brain) || c->source == RACE_INPUT_GHOST) {
            if (c->source == RACE_INPUT_GHOST) c->sim->directInput = 1;
            r = vehicleSimDynamicsRaw(c->sim);    /* 0x8c0a5538 / 0x8c0acba4 wrote car+0x320..+0x332 */
        } else {
            vehicleSimInputSet(c->sim, &c->input);
            r = vehicleSimDynamics(c->sim);
        }
        if (r) { if (i == 0) return 10 + r; drop(rc, i); continue; }
        if (rc->brain) aiRaceCarStepped(rc, i);
    }
    if (rc->brain) aiRaceTickOrder(rc);
    int r = collide(rc, grid);
    if (!r && rc->brain) {
        aiRaceTickEnd(rc);
        if (!rc->goTick && aiRaceStarted(rc)) rc->goTick = rc->ticks;
        /* The solver imports the X/Z displacement in metres per tick. Track
         * the peak here so a short spike between log windows is not lost. */
        for (int i = 0; i < rc->count; i++) {
            if (!rc->car[i].live) continue;
            const VehicleSim *sim = rc->car[i].sim;
            if (sim->running && !rc->firstRunningTick) rc->firstRunningTick = rc->ticks;
            float x, z;
            memcpy(&x, sim->car + 0x40, 4);
            memcpy(&z, sim->car + 0x48, 4);
            float step = x*x + z*z;
            if (step > rc->peakStepSquared) {
                rc->peakStepSquared = step;
                rc->peakTick = rc->ticks;
                rc->peakSlot = (unsigned)i;
            }
        }
    }
    return r;
}
