/* Live-race glue for the original AI, see ai_race.h. Not original code itself: it loads the pack files, builds the
 * retail wall blob from the collision grid and sequences ai_brain.c around race_cars.c. */
#include "ai_race.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ai_branch.h"
#include "ai_speed.h"
#include "race_clock.h"
#include "race_start.h"

#define AIR_ROUTE_AT 0x8d000000u   /* synthetic retail addresses for the two loaded blobs (the same on host and 3DS) */
#define AIR_WALLS_AT 0x8e000000u
#define AIR_PLAYER_DEF 77          /* last definition slot; CARS.INI has 56 entries */
#define AIR_UNKNOWN_DEF 70         /* + car slot, for a roster without a definition index */
#define AIR_DRIVER 0x8c1a2ae4u
#define AIR_FILE_MAX (1u << 20)

struct AiRaceState {
    AiBrain brain;
    uint8_t *store, *slot, *walls;
    char scene[160];
    int cars;
    struct { int def; float rating; char ident[AIB_IDENT_LEN / 2]; } key[AIB_RT_CARS];
    RaceStart clock;
    int32_t timeMs, tickMs, doneMs;   /* doneMs: race time when the player's race ended (G+0x1df34) */
    float tickRate;
    bool loaded, playerDone;
    char notes[200];
};

static struct AiRaceState race;

static uint32_t drv(int i) { return AIR_DRIVER + (uint32_t)i * 0x28cu; }
static int32_t drvI(const RaceCars *rc, int i, uint32_t off) { return aiRS32(&rc->brain->brain.mem, drv(i) + off); }

void aiRaceUnload(void)
{
    free(race.store); free(race.slot); free(race.walls);
    memset(&race, 0, sizeof race);
}

const char *aiRaceNotes(void) { return race.notes; }

static void note(const char *text)
{
    size_t n = strlen(race.notes);
    snprintf(race.notes + n, sizeof race.notes - n, "%s%s", n ? "; " : "", text);
}

static uint8_t *readFile(const char *root, const char *name, uint32_t *size)
{
    char path[256];
    snprintf(path, sizeof path, "%s%s", root, name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *out = NULL;
    if (n > 0 && (unsigned long)n <= AIR_FILE_MAX && fseek(f, 0, SEEK_SET) == 0) out = malloc((size_t)n);
    bool whole = out && fread(out, 1, (size_t)n, f) == (size_t)n;
    if (fclose(f) != 0 || !whole) { free(out); return NULL; }
    *size = (uint32_t)n;
    return out;
}

/* Row of the grip table 0x8c0f75a8 = position of the area in LOCATIONS.INI [AREA] order (0x8c01bbc4 -> 0x8c013114;
 * qa/evidence/E4-residuals.md). Only row 0 differs from the others. */
static int areaRow(const char *sceneRoot)
{
    static const char *const areas[9] = {"FISHERMANS", "FINANCIAL", "PACIFIC", "STJAMES", "TRAFALGAR",
                                         "WESTMINSTER", "ASAKUSA", "SHIBUYA", "SHINJUKU"};
    uint32_t size = 0;
    char *text = (char *)readFile(sceneRoot, "manifest.txt", &size);
    int row = -1;
    for (uint32_t i = 0; text && row < 0 && i + 11 < size; i++) {
        if ((i && text[i - 1] != '\n') || memcmp(text + i, "circuit_id=", 11)) continue;
        for (int k = 0; k < 9; k++) {
            size_t n = strlen(areas[k]);
            if (i + 11 + n < size && !memcmp(text + i + 11, areas[k], n) && text[i + 11 + n] == ' ') row = k;
        }
    }
    free(text);
    return row;
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

/* The retail wall blob (wallquery.h) from the pack's collision grid. The grid keeps the original's cell order and
 * edge records; triangles are left out (the AI ray only skips them) and both edge lists are written as the first. */
static uint8_t *wallBlob(const CollisionGrid *g, uint32_t *size)
{
    if (!g || !g->cells || !g->vertices || !(g->cellSize > 0.0f)) return NULL;
    size_t n = 0x41c + (size_t)g->vertexCount * 12;
    for (uint32_t i = 0; i < g->cellCount; i++) n += 24 + (size_t)g->cells[i].edgeCount * 8;
    if (n >= 0x01000000u) return NULL;
    uint8_t *blob = calloc(1, n);
    if (!blob) return NULL;
    float inv = 1.0f / g->cellSize;
    memcpy(blob + 0x0c, &g->originX, 4); memcpy(blob + 0x10, &g->originZ, 4);
    memcpy(blob + 0x14, &g->cellSize, 4); memcpy(blob + 0x18, &inv, 4);
    memcpy(blob + 0x41c, g->vertices, (size_t)g->vertexCount * 12);
    uint32_t last[256] = {0};
    size_t at = 0x41c + (size_t)g->vertexCount * 12;
    for (uint32_t i = 0; i < g->cellCount; i++) {
        const CollisionCell *c = &g->cells[i];
        uint32_t b = ((uint32_t)c->z & 15u) * 16u + ((uint32_t)c->x & 15u);
        if (last[b]) put32(blob + last[b], (uint32_t)at - last[b]);   /* chain: next, relative to the node */
        else put32(blob + 0x1c + b * 4, (uint32_t)at);
        last[b] = (uint32_t)at;
        put32(blob + at + 4, (uint32_t)(uint16_t)c->x | (uint32_t)(uint16_t)c->z << 16);
        put32(blob + at + 12, c->edgeCount);
        at += 24;
        for (uint32_t k = 0; k < c->edgeCount; k++, at += 8) {
            const CollisionEdge *e = &c->edges[k];
            memcpy(blob + at, &e->a, 2); memcpy(blob + at + 2, &e->b, 2);
            put32(blob + at + 4, e->unknownA | (uint32_t)e->unknownB << 16);
        }
    }
    *size = (uint32_t)n;
    return blob;
}

static void copyIn(RaceCars *rc, int i) { memcpy(aiBrainCar(&rc->brain->brain, i), rc->car[i].sim->car, 0x508); }
static void copyOut(RaceCars *rc, int i) { memcpy(rc->car[i].sim->car, aiBrainCar(&rc->brain->brain, i), 0x508); }

static const char *load(const AiRaceRequest *q, AiBrainRace *setup, uint32_t *containerSize, uint32_t *slotSize,
                        uint32_t *wallSize)
{
    uint32_t packSize = 0, speedSize = 0;
    uint8_t *pack = readFile(q->packRoot, "ai_data.bin", &packSize);
    if (!pack) return "ai_data.bin missing or unreadable";
    race.store = malloc(aiBrainStorageSize());
    int rc = race.store ? aiBrainOpen(&race.brain, race.store, pack, packSize) : -2;
    free(pack);
    if (rc) return rc == -1 ? "ai_data.bin invalid" : "no memory for the AI";
    uint8_t *path = readFile(q->sceneRoot, "ai_path.bin", containerSize);
    if (!path) return "ai_path.bin missing or unreadable";
    uint8_t *speed = readFile(q->sceneRoot, "ai_speed.bin", &speedSize);
    if (!speed) { free(path); return "ai_speed.bin missing or unreadable"; }
    race.slot = malloc((size_t)*containerSize + speedSize);
    if (race.slot) {
        memcpy(race.slot, path, *containerSize);
        memcpy(race.slot + *containerSize, speed, speedSize);
        *slotSize = *containerSize + speedSize;
    }
    free(path); free(speed);
    if (!race.slot) return "no memory for the AI line";
    int row = areaRow(q->sceneRoot);
    if (row < 0) return "manifest.txt names no known area";
    setup->areaRow = row;
    race.walls = wallBlob(q->grid, wallSize);
    if (!race.walls) return "no wall grid for the AI";
    return NULL;
}

const char *aiRaceStart(RaceCars *rc, const AiRaceRequest *q)
{
    if (!rc || !q || !q->packRoot || !q->sceneRoot || !q->grid) return "bad request";
    rc->brain = NULL;
    if (!q->setup || !q->config || !q->config->blanks) return "no race event";
    int n = rc->count;
    const bool demoAllAi = n >= 1 && rc->car[0].source == RACE_INPUT_AI;
    if (n < (demoAllAi ? 1 : 2) || n > AIB_RT_CARS) return "no opponents";
    float rate = q->config->refresh / (float)q->config->blanks;
    if (!(rate >= 20.0f && rate <= 120.0f)) return "bad tick rate";

    AiBrainRace setup = {.carCount = n, .humanCount = demoAllAi ? 0 : 1, .raceType = q->setup->mode,
                         .subType = q->setup->mode == EVENT_CHALLENGE ? q->setup->subtype : 0,
                         .rain = q->setup->rain, .chapter = -1};
    bool unknownDef = false;
    for (int i = 0; i < n; i++) {
        const RaceCar *c = &rc->car[i];
        int def = c->cardefPlus1 ? c->cardefPlus1 - 1 : i ? AIR_UNKNOWN_DEF + i : AIR_PLAYER_DEF;
        unknownDef |= i && !c->cardefPlus1;
        float rating;
        memcpy(&rating, &c->sim->params.def[0x20 / 4], 4);   /* CARS.INI Scale */
        if (!isfinite(rating) || rating <= 0.0f) return "a car has no CARS.INI Scale";
        setup.car[i].control = (!demoAllAi && i == 0) ? 1 : 0;
        setup.car[i].carDef = def;
        setup.car[i].rating = rating;
        setup.car[i].startDelay = q->startDelay ? q->startDelay[i] : 4.0f;
        setup.car[i].ident = c->ident && c->ident[0] ? c->ident : "UNKNOWN";
    }

    bool keep = race.loaded && !strcmp(race.scene, q->sceneRoot) && race.cars == n && race.tickRate == rate;
    for (int i = 0; keep && i < n; i++)
        keep = race.key[i].def == setup.car[i].carDef && race.key[i].rating == setup.car[i].rating &&
               !strncmp(race.key[i].ident, setup.car[i].ident, sizeof race.key[i].ident - 1);
    uint32_t containerSize = 0, slotSize = 0, wallSize = 0;
    if (keep) {
        setup.areaRow = aiRS32(&race.brain.mem, 0x8c1a3f28u);
    } else {
        aiRaceUnload();
        const char *error = load(q, &setup, &containerSize, &slotSize, &wallSize);
        if (error) { aiRaceUnload(); return error; }
    }
    race.notes[0] = 0;
    if (unknownDef) note("roster gives no CARS.INI index or Ident (rubber band and pace use each car's own Scale)");
    /* chapter AIPerformanceScale: used by the original only when G+0xdc == 8, which its chapter race menus write
     * (0x8c06840a; qa/evidence/E4-residuals.md) */
    int chapter = q->setup->chapter;
    float scale = chapter >= 0 && chapter < 25 && q->setup->raceIndex >= 0 ?
                  aiRF(&race.brain.mem, 0x8c1a1f78u + (uint32_t)chapter * 20u + 16u) : 0.0f;
    if (scale > 0.0f) { setup.career = 8; setup.chapter = chapter; setup.chapterScale = scale; }
    else if (q->setup->raceIndex >= 0) note("ai_data.bin has no chapter AIPerformanceScale: scale 1.0");

    AiMem *m = &race.brain.mem;
    for (int i = 0; i < n; i++) {
        uint32_t def = (uint32_t)setup.car[i].carDef;
        memcpy(rc->car[i].sim->car + 0x41c, &def, 4);        /* car+0x41c = D+0 (CARS init) */
    }
    if (aiBrainRaceSetup(&race.brain, &setup)) { aiRaceUnload(); return "race setup rejected"; }
    rc->brain = &race;
    /* ENTRY_EXIT init 0x8c073bb0 (no intro camera in the port) and the race clock of 0x8c07db88 */
    aiW32(m, 0x8c53b380u, 0); aiW32(m, 0x8c53b384u, 0); aiW32(m, 0x8c53b388u, 0); aiW32(m, 0x8c53bb00u, 0);
    const char *error = NULL;
    if (!keep) {
        int r = aiBrainSetRoute(&race.brain, race.slot, containerSize, slotSize, AIR_ROUTE_AT);
        if (r == AIB_ROUTE_NO_SPEEDS) error = "ai_speed.bin has no speed records";
        else if (r != AI_ROUTE_OK) error = "ai_path.bin rejected by the route loader";
        else if (aiBrainSetWalls(&race.brain, race.walls, wallSize, AIR_WALLS_AT)) error = "wall grid not mapped";
        else if (race.brain.speedWarn) {
            static char warnMsg[96];
            snprintf(warnMsg, sizeof warnMsg, "speed records (disc fallback 0x8c0766a4):%s%s%s",
                     (race.brain.speedWarn & AI_SPEED_COUNT_MISMATCH) ? " count-mismatch" : "",
                     (race.brain.speedWarn & AI_SPEED_NO_IDENT) ? " no-ident" : "",
                     (race.brain.speedWarn & AI_SPEED_NO_ENTRY) ? " no-entry" : "");
            note(warnMsg);
        }
    }
    /* After the route load, as in the original: the loader 0x8c0a6544 writes a default placement (car k on segment k)
     * into the car records, and the CARS init then places the cars. */
    /* The CARS init settles each car with the AI load factors the route load wrote (0x8c076864 -> 0x8c0ae9a2); the
     * port placed and settled the opponents before the AI was loaded, so they are settled again. */
    for (int i = demoAllAi ? 0 : 1; !error && i < n; i++) {
        VehicleSim *sim = rc->car[i].sim;
        vehicleSimSettleAi(sim, aiRF(m, 0x8c114af0u), aiRF(m, 0x8c114af4u));
        VehicleSimState st;
        vehicleSimGetState(sim, &st);
        rc->car[i].drawOffset = st.y - sim->spawnGroundY;
        CollisionStepBody body;
        vehicleSimBodyExport(sim, &body);
        raceCarsPutBody(rc, i, &body, 0);
    }
    for (int i = 0; i < n; i++) copyIn(rc, i);
    if (!error && aiBrainRaceStart(&race.brain)) error = "race start touched unmapped memory";
    if (error) { rc->brain = NULL; aiRaceUnload(); return error; }

    race.loaded = true;
    race.playerDone = false;
    race.cars = n;
    race.tickRate = rate;
    snprintf(race.scene, sizeof race.scene, "%s", q->sceneRoot);
    for (int i = 0; i < n; i++) {
        race.key[i].def = setup.car[i].carDef;
        race.key[i].rating = setup.car[i].rating;
        snprintf(race.key[i].ident, sizeof race.key[i].ident, "%s", setup.car[i].ident);
        if (i) rc->car[i].source = RACE_INPUT_AI;
    }
    rc->car[0].source = demoAllAi ? RACE_INPUT_AI : RACE_INPUT_PAD;
    memset(&race.clock, 0, sizeof race.clock);
    raceStartReset(&race.clock, false);
    race.timeMs = 0;
    race.tickMs = raceClockStep(q->config->refresh, q->config->blanks);
    return NULL;
}

/* ---- tick ------------------------------------------------------------------------------------------------------- */
void aiRaceTickBegin(RaceCars *rc)
{
    struct AiRaceState *s = rc->brain;
    raceStartTimer(&s->clock, s->tickRate, false);
    raceStartPresentation(&s->clock);
    s->timeMs += s->tickMs;                       /* 0x8c07e0a8, before the brain */
    for (int i = 0; i < rc->count; i++) if (rc->car[i].live) copyIn(rc, i);
    AiBrainClock clk = {.started = (int)s->clock.go, .raceTimeMs = s->timeMs, .clock = s->clock.seconds};
    aiBrainTickBegin(&s->brain, &clk);
}

void aiRaceCarBegin(RaceCars *rc, int i)
{
    struct AiRaceState *s = rc->brain;
    AiMem *m = &s->brain.mem;
    VehicleSim *sim = rc->car[i].sim;
    copyIn(rc, i);                                /* the start flags may have changed since TickBegin */
    aiBrainCarOutput(&s->brain, i);
    if (rc->car[i].source == RACE_INPUT_AI) {
        copyOut(rc, i);
        float steer;
        memcpy(&steer, sim->car + 0x320, 4);
        /* Keep the wheel pose finite if the controller lost its target. */
        rc->car[i].input.steer = isfinite(steer) ? -steer : 0.0f;
    }
    sim->directInput = aiR32(m, drv(i) + 0x220) != 0;
    /* globals the handling reads: the driver's scale D+0x44 (previous tick) and the AI load factors */
    sim->config.driverScale = aiRF(m, drv(i) + 0x44);
    sim->tune.aiGripBase = aiRF(m, 0x8c114af0u);
    sim->tune.aiGripPedal = aiRF(m, 0x8c114af4u);
}

void aiRaceCarStepped(RaceCars *rc, int i) { copyIn(rc, i); }

void aiRaceTickOrder(RaceCars *rc) { aiBrainTickOrder(&rc->brain->brain); }

void aiRaceTickEnd(RaceCars *rc)
{
    for (int i = 0; i < rc->count; i++) if (rc->car[i].live) copyIn(rc, i);
    aiBrainPostTick(&rc->brain->brain);
}

bool aiRaceStarted(const RaceCars *rc) { return rc->brain && rc->brain->clock.go; }
bool aiRacePlayerDone(const RaceCars *rc) { return rc->brain && rc->brain->playerDone; }

bool aiRaceHolding(const RaceCars *rc)
{
    if (!aiRacePlayerDone(rc)) return false;
    /* raceStartExitDue takes a zero stamp for "not finished": count from 1 s */
    return !raceStartExitDue(1.0f + (float)(rc->brain->timeMs - rc->brain->doneMs) / 1000.0f, 1.0f);
}

/* ---- finish and order ------------------------------------------------------------------------------------------- */
static void handPlayerToAi(RaceCars *rc)
{
    copyIn(rc, 0);
    aiBrainHandToAi(&rc->brain->brain, 0);
    copyOut(rc, 0);
    rc->car[0].source = RACE_INPUT_AI;
    rc->brain->playerDone = true;
    rc->brain->doneMs = rc->brain->timeMs;
}

void aiRaceCarFinished(RaceCars *rc, int i)
{
    if (!rc->brain || i < 0 || i >= rc->count || drvI(rc, i, 0x224)) return;
    AiMem *m = &rc->brain->brain.mem;
    aiW32(m, drv(i) + 0x220, 1);
    aiW32(m, drv(i) + 0x224, 1);
    aiW32(m, drv(i) + 0x228, (uint32_t)drvI(rc, i, 0x1f4) + 1u);
    aiW32(m, drv(i) + 0x22c, (uint32_t)rc->brain->timeMs);
    if (!i) handPlayerToAi(rc);
}

void aiRaceCarLapped(RaceCars *rc, int i)
{
    if (!rc->brain || i < 0 || i >= rc->count) return;
    AiMem *m = &rc->brain->brain.mem;
    aiW32(m, drv(i) + 0x224, 1);
    aiW32(m, drv(i) + 0x228, (uint32_t)drvI(rc, i, 0x1f4) + 1u);
    aiW32(m, drv(i) + 0x22c, (uint32_t)rc->brain->timeMs);
}

void aiRacePlayerEnd(RaceCars *rc, bool finished)
{
    if (!rc->brain || rc->brain->playerDone) return;
    if (finished) { aiRaceCarFinished(rc, 0); return; }
    handPlayerToAi(rc);
    aiW32(&rc->brain->brain.mem, drv(0) + 0x220, 1);
}

const uint8_t *aiRaceDrivers(const RaceCars *rc) { return rc->brain ? aiBrainDriver(&rc->brain->brain, 0) : NULL; }
AiBrain *aiRaceBrain(const RaceCars *rc) { return rc->brain ? &rc->brain->brain : NULL; }
float aiRaceLapLength(const RaceCars *rc) { return rc->brain ? aiRF(&rc->brain->brain.mem, 0x8c548a2cu) : 0.0f; }

float aiRaceProgress(const RaceCars *rc, int i)
{
    if (!rc->brain || i < 0 || i >= rc->count) return 0.0f;
    const uint8_t *A = aiBrainBlock(&rc->brain->brain, i);
    float progress;
    memcpy(&progress, A + 0x38, 4);
    return (float)(int8_t)A[0x128] * aiRaceLapLength(rc) + progress;
}

int aiRaceRank(const RaceCars *rc, int i)
{
    if (!rc->brain || i < 0 || i >= rc->count) return 0;
    return drvI(rc, i, 0x1f4) + 1;
}

int aiRacePlace(const RaceCars *rc, int i)
{
    if (!rc->brain || i < 0 || i >= rc->count) return 0;
    int key = drvI(rc, i, 0x220) ? drvI(rc, i, 0x228) : drvI(rc, i, 0x1f4) + 7;
    return key > 6 ? key - 6 : key;
}

const char *aiRaceSummary(const RaceCars *rc)
{
    static char text[96];
    if (!rc->brain) return "places=none";
    int used = snprintf(text, sizeof text, "places=");
    for (int i = 0; i < rc->count && used < (int)sizeof text - 4; i++)
        used += snprintf(text + used, sizeof text - (size_t)used, "%s%d", i ? "," : "", aiRacePlace(rc, i));
    snprintf(text + used, sizeof text - (size_t)used, " held_ms=%ld pair_contacts=%u",
             (long)(rc->brain->playerDone ? rc->brain->timeMs - rc->brain->doneMs : 0), rc->pairContacts);
    return text;
}

void aiRaceFillGrid(const RaceCars *rc, EvsGrid *g)
{
    if (!rc->brain || !g->known || !g->finished[0] || g->cars != rc->count || !drvI(rc, 0, 0x224)) return;
    int own = drvI(rc, 0, 0x228), order[AIB_RT_CARS], key[AIB_RT_CARS], n = 0;
    for (int i = 1; i < rc->count; i++, n++) {           /* 0x8c0c2640: finished by place, others by rank */
        key[i] = drvI(rc, i, 0x220) ? drvI(rc, i, 0x228) : drvI(rc, i, 0x1f4) + 7;
        int k = n;
        for (; k > 0 && key[order[k - 1]] > key[i]; k--) order[k] = order[k - 1];
        order[k] = i;
    }
    for (int k = 0; k < n; k++) {
        int i = order[k];
        if (k < own - 1) { g->finished[i] = true; g->finishMs[i] = g->finishMs[0] - (own - 1 - k); }
        else if (g->finished[i]) g->finishMs[i] = g->finishMs[0] + (k + 1);
        else g->gates[i] = (unsigned)(n - k);
    }
}
