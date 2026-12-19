/* Opponent rosters, car data and grid, see ai_opponents.h. Not original code itself: it reads the pack files that
 * tools/add_rosters.py makes from the owner's disc. */
#include "ai_opponents.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "asset_hash.h"
#include "event.h"
#include "event_kind.h"
#include "menus_flow.h"

#define ROSTER_LINE 256
#define ROSTER_BYTES ((AI_FIELD_MAX + 5) * ROSTER_LINE)
#define ROSTER_MAGIC "MSROPP3\n"

bool aiRaceNight(const CityDate *date, const char *circuit)
{
    int32_t gmt = 0;
    return citytimeAudioRacePhase(date, citytimeBankForCircuit(circuit), citytimeHomeGmt(), &gmt) == 4;
}

static bool slugValid(const char *s)
{
    if (!strcmp(s, "@scene")) return true;
    size_t n = strlen(s);
    return n && n < 32 && strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

/* One line (without its LF) into line; false at the end or when it does not fit. */
static bool nextLine(const char **at, const char *end, char line[ROSTER_LINE])
{
    if (*at >= end) return false;
    const char *lf = memchr(*at, '\n', (size_t)(end - *at));
    if (!lf || lf - *at >= ROSTER_LINE) return false;
    memcpy(line, *at, (size_t)(lf - *at));
    line[lf - *at] = 0;
    *at = lf + 1;
    return true;
}

const char *aiRosterParse(AiRoster *out, const void *data, size_t size, uint32_t eventFnv, unsigned expected, bool night)
{
    memset(out, 0, sizeof *out);
    const char *at = data, *end = at + size;
    char line[ROSTER_LINE], magic[32];
    if (size < 8 || memcmp(data, ROSTER_MAGIC, 8)) return "the roster is not MSROPP3 (rebuild the pack)";
    if (memchr(data, 0, size)) return "the roster holds a NUL byte";
    at += 8;
    snprintf(magic, sizeof magic, "event_fnv %08lx", (unsigned long)eventFnv);
    if (!nextLine(&at, end, line) || strcmp(line, magic)) return "the roster belongs to a different event packet";
    if (!nextLine(&at, end, line) || (strcmp(line, "pairs 0") && strcmp(line, "pairs 1"))) return "bad pairs row";
    out->pairs = line[6] == '1';
    float scale;
    int used = 0;
    if (!nextLine(&at, end, line) || sscanf(line, "chapter_scale %f%n", &scale, &used) != 1 || line[used])
        return "bad chapter_scale row";
    unsigned slots = 0;
    int count = 0;
    while (at < end) {
        if (!nextLine(&at, end, line)) return "the roster has an unfinished or too long line";
        if (count >= AI_FIELD_MAX) return "the roster has too many opponents";
        AiRosterRow *r = &out->row[count];
        char car[33], nightCar[33];
        int roof, nightRoof;
        unsigned long colour0, colour1;
        used = 0;
        if (sscanf(line, "opponent %32s %d %d %d %8lx %8lx %f %32s %d%n", car, &r->cardef, &r->grid, &roof, &colour0,
                   &colour1, &r->lane, nightCar, &nightRoof, &used) != 9 || (line[used] && line[used] != ' '))
            return "bad opponent row";
        if (!slugValid(car) || !slugValid(nightCar)) return "bad car folder name";
        if (r->cardef < 0 || r->cardef > 55) return "bad CARS.INI index";
        if (roof < 0 || roof > 2 || nightRoof < 0 || nightRoof > 2) return "bad roof";
        if (r->grid < 0 || r->grid >= (int)expected || (slots & 1u << r->grid)) return "bad grid slot";
        if (!isfinite(r->lane) || fabsf(r->lane) > 6.0f) return "bad lane";
        slots |= 1u << r->grid;
        const char *folder = night ? nightCar : car;
        memcpy(r->car, folder, strlen(folder) + 1);   /* slugValid: below 32 */
        r->roof = night ? nightRoof : roof;
        if (line[used] && strlen(line + used + 1) >= sizeof r->plate) return "bad plate";
        if (line[used]) memcpy(r->plate, line + used + 1, strlen(line + used + 1) + 1);
        count++;
    }
    if ((unsigned)count != expected) return "the roster count differs from the event packet";
    out->count = count;
    return NULL;
}

/* A whole file of at most capacity bytes. Returns its size, or -1. */
static long readSmall(const char *path, void *out, size_t capacity)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, capacity, f);
    bool whole = !ferror(f) && fgetc(f) == EOF;
    return fclose(f) == 0 && whole ? (long)n : -1;
}

static bool present(const char *root, const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s%s", root, name);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static const char *aiFiles(const char *packRoot, const char *sceneRoot)
{
    if (!present(packRoot, "ai_data.bin")) return "ai_data.bin is not in the pack";
    if (!present(sceneRoot, "ai_path.bin")) return "ai_path.bin is not in this circuit's pack";
    if (!present(sceneRoot, "ai_speed.bin")) return "ai_speed.bin is not in this circuit's pack";
    return NULL;
}

static bool readParams(const char *path, VehicleCarParams *out, uint32_t *fnv)
{
    uint8_t bytes[VEHICLE_PARAMS_BYTES];
    if (readSmall(path, bytes, sizeof bytes) != (long)sizeof bytes || vehicleParamsLoad(out, bytes, sizeof bytes)) return false;
    if (fnv) *fnv = assetFnv32(ASSET_FNV32_INIT, bytes, sizeof bytes);
    return true;
}

/* Parameters, contact body, Ident and declared files of one car folder. */
static const char *loadCar(AiField *f, int k, const AiFieldRequest *q, const char *slug)
{
    const bool scene = !strcmp(slug, "@scene");
    char *dir = f->dir[k];
    if (scene) {
        assetPathFrom(q->sceneRoot, dir, sizeof f->dir[k], "");
    } else {
        const MenusVehicle v = {.slug = slug, .sharedCircuit = true};
        if (!menusVehicleRegionPath(&v, q->packRoot, q->circuit, "", dir, sizeof f->dir[k])) dir[0] = 0;
    }
    if (!dir[0]) return "no car folder for this circuit's region";
    char path[ASSET_ROOT_BYTES + 200];
    AssetConfig *a = &f->assets[k];
    snprintf(path, sizeof path, "%s%s", dir, scene ? "manifest.txt" : "vehicle_export.txt");
    if (loadAssetConfig(a, path, true, scene ? "MSR3" : "MSRVEXPORT1", NULL) || !a->mesh[0] || !a->vehicleId[0])
        return "a car folder is missing or has a bad descriptor";
    uint32_t fnv = 0;
    snprintf(path, sizeof path, "%sselected_carparams.bin", dir);
    if (!readParams(path, &f->params[k], &fnv) ||
        (a->vehicleParamsFnv[0] && fnv != (uint32_t)strtoul(a->vehicleParamsFnv, NULL, 16)))
        return "a car's handling parameters are missing or differ from its descriptor";
    char mesh[ASSET_ROOT_BYTES + 200];
    snprintf(path, sizeof path, "%sselected_body.bin", dir);
    assetPathFrom(dir, mesh, sizeof mesh, a->mesh);
    const uint32_t meshFnv = (uint32_t)strtoul(a->vehicleMeshFnv, NULL, 16);
    if (contactBodyRead(&f->body[k], path, mesh, a->vehicleMeshFnv[0] ? &meshFnv : NULL) != ASSET_PACKET_READY)
        return "a car's contact body is missing or invalid";
    size_t idLen = strlen(a->vehicleId);
    if (idLen >= sizeof f->ident[k]) idLen = sizeof f->ident[k] - 1;
    memcpy(f->ident[k], a->vehicleId, idLen);
    f->ident[k][idLen] = '\0';
    return NULL;
}

const char *aiFieldLoad(AiField *out, const AiFieldRequest *q)
{
    memset(out, 0, sizeof *out);
    if (!q->expected || q->expected > AI_FIELD_MAX) return "more opponents than the race holds";
    char path[256], text[ROSTER_BYTES];
    snprintf(path, sizeof path, "%s%s", q->sceneRoot, q->rosterRel);
    long size = readSmall(path, text, sizeof text);
    if (size < 0) return "this race stage has no roster in the pack";
    AiRoster roster;
    const char *error = aiRosterParse(&roster, text, (size_t)size, q->eventFnv, q->expected, q->night);
    if (!error) error = aiFiles(q->packRoot, q->sceneRoot);
    for (int k = 0; !error && k < roster.count; k++) {
        error = loadCar(out, k, q, roster.row[k].car);
        out->spec[k] = (RaceOpponentSpec){.params = &out->params[k], .body = &out->body[k],
            .laneOffset = roster.row[k].lane, .source = RACE_INPUT_AI, .gridPlus1 = roster.row[k].grid + 1,
            .cardefPlus1 = roster.row[k].cardef + 1, .ident = out->ident[k]};
        out->roof[k] = roster.row[k].roof;
        memcpy(out->plate[k], roster.row[k].plate, sizeof out->plate[k]);
    }
    if (error) { memset(out, 0, sizeof *out); return error; }
    out->count = roster.count;
    out->pairs = roster.pairs;
    snprintf(out->playerIdent, sizeof out->playerIdent, "%s", q->playerIdent ? q->playerIdent : "");
    const char *at = q->playerRoot ? strstr(q->playerRoot, "vehicles/retail-") : NULL;
    int number = at ? atoi(at + strlen("vehicles/retail-")) : 0;
    out->playerCardefPlus1 = number >= 1 && number <= 56 ? number : 0;
    return NULL;
}

const char *aiFieldLoadQuickRace(AiField *out, const char *packRoot, const char *sceneRoot, const char *circuit,
                                 bool night, bool wet, const char *playerRoot, const char *playerIdent,
                                 const MenusPack *pack, const QrFieldPlan *plan)
{
    memset(out, 0, sizeof *out);
    if (!plan || plan->oppCount <= 0 || plan->oppCount > AI_FIELD_MAX) return "no Quick Race opponents selected";
    const char *error = aiFiles(packRoot, sceneRoot);
    AiFieldRequest q = {.packRoot = packRoot, .sceneRoot = sceneRoot, .circuit = circuit, .night = night,
                        .playerRoot = playerRoot, .playerIdent = playerIdent};
    for (int k = 0; !error && k < plan->oppCount; k++) {
        const QrGridEntry *e = &plan->opp[k];
        int roof = 0;
        const char *slug = qrFindVehicleSlug(pack, e->carIdx, e->colour, night, wet, &roof);
        if (!slug) slug = "@scene";
        error = loadCar(out, k, &q, slug);
        out->spec[k] = (RaceOpponentSpec){.params = &out->params[k], .body = &out->body[k],
            .laneOffset = 0.0f, .source = RACE_INPUT_AI, .gridPlus1 = e->gridSlot + 1,
            .cardefPlus1 = e->carIdx + 1, .ident = out->ident[k]};
        out->roof[k] = roof;
        snprintf(out->plate[k], sizeof out->plate[k], "%s", e->plate);
    }
    if (error) { memset(out, 0, sizeof *out); return error; }
    out->count = plan->oppCount;
    out->pairs = true;
    snprintf(out->playerIdent, sizeof out->playerIdent, "%s", playerIdent ? playerIdent : "");
    const char *at = playerRoot ? strstr(playerRoot, "vehicles/retail-") : NULL;
    int number = at ? atoi(at + strlen("vehicles/retail-")) : 0;
    out->playerCardefPlus1 = number >= 1 && number <= 56 ? number : 0;
    return NULL;
}

const char *aiFieldLoadDemo(AiField *out, const char *packRoot, const char *sceneRoot, const char *circuit,
                            bool night, const char *playerRoot, const char *playerIdent,
                            const MenusPack *pack, const QrDemoPlan *demo)
{
    memset(out, 0, sizeof *out);
    if (!demo || demo->carCount <= 0) return "demo has no cars";
    const char *error = aiFiles(packRoot, sceneRoot);
    if (error) return error;
    AiFieldRequest q = {.packRoot = packRoot, .sceneRoot = sceneRoot, .circuit = circuit, .night = night,
                        .playerRoot = playerRoot, .playerIdent = playerIdent};
    int oppCount = demo->carCount > 1 ? demo->carCount - 1 : 0;
    if (oppCount > AI_FIELD_MAX) oppCount = AI_FIELD_MAX;
    for (int k = 0; !error && k < oppCount; k++) {
        int roof = 0;
        const char *slug = qrFindVehicleSlug(pack, demo->carIdx[k + 1], demo->colour[k + 1], night, false, &roof);
        if (!slug) slug = "@scene";
        error = loadCar(out, k, &q, slug);
        out->spec[k] = (RaceOpponentSpec){.params = &out->params[k], .body = &out->body[k],
            .laneOffset = 0.0f, .source = RACE_INPUT_AI, .gridPlus1 = k + 1,
            .cardefPlus1 = demo->carIdx[k + 1] + 1, .ident = out->ident[k]};
        out->roof[k] = roof;
        snprintf(out->plate[k], sizeof out->plate[k], "%s", demo->plate[k + 1]);
    }
    if (error) { memset(out, 0, sizeof *out); return error; }
    out->count = oppCount;
    out->pairs = true;
    snprintf(out->playerIdent, sizeof out->playerIdent, "%s", playerIdent ? playerIdent : "");
    out->playerCardefPlus1 = demo->carIdx[0] >= 0 && demo->carIdx[0] < 56 ? demo->carIdx[0] + 1 : 0;
    return NULL;
}

const char *aiFieldLoadDeveloper(AiField *out, const char *sceneRoot, const VehicleCarParams *player)
{
    memset(out, 0, sizeof *out);
    out->pairs = true;
    char path[256], text[ROSTER_BYTES + 1], line[ROSTER_LINE];
    snprintf(path, sizeof path, "%sselected_opponents.txt", sceneRoot);
    if (!present(sceneRoot, "selected_opponents.txt")) return NULL;
    long size = readSmall(path, text, ROSTER_BYTES);
    if (size < 8 || memcmp(text, "MSROPP1\n", 8)) return "selected_opponents.txt is not MSROPP1";
    if (text[size - 1] != '\n') text[size++] = '\n';   /* hand-written files may lack the last LF */
    const char *at = text + 8, *end = text + size;
    int count = 0;
    while (at < end) {
        if (!nextLine(&at, end, line)) return "selected_opponents.txt has a too long line";
        if (!strcmp(line, "pairs 0") || !strcmp(line, "pairs 1")) { out->pairs = line[6] == '1'; continue; }
        char rel[192];
        float lane;
        int used = 0;
        if (count >= AI_FIELD_MAX || sscanf(line, "opponent %191s %f%n", rel, &lane, &used) != 2 || line[used] ||
            !isfinite(lane) || fabsf(lane) > 6.0f) return "bad opponent row in selected_opponents.txt";
        if (!strcmp(rel, "-")) out->params[count] = *player;
        else {
            if (!validAssetRelativePath(rel)) return "bad car parameter path";
            assetPathFrom(sceneRoot, path, sizeof path, rel);
            if (!readParams(path, &out->params[count], NULL)) return "car parameter file missing or invalid";
        }
        out->spec[count] = (RaceOpponentSpec){.params = &out->params[count], .laneOffset = lane, .source = RACE_INPUT_AI};
        count++;
    }
    if (count && !present(sceneRoot, "ai_path.bin")) return "ai_path.bin is not in this circuit's pack";
    out->count = count;
    return NULL;
}

const char *aiFieldPlace(RaceOpponentSpec *spec, int count, bool spread, const AiPath *path, float px, float pz,
                         float dirX, float dirZ)
{
    for (int k = 0; k < count; k++) {
        RaceOpponentSpec *o = &spec[k];
        o->dirX = dirX;
        o->dirZ = dirZ;
        if (spread) {
            if (!raceCarsGridSpread(path, k + 1, count + 1, &o->spawnX, &o->spawnZ, &o->dirX, &o->dirZ)) return NULL;
        } else
            raceCarsGridRetail(px, pz, dirX, dirZ, o->gridPlus1 ? o->gridPlus1 - 1 : k, count, &o->spawnX, &o->spawnZ);
    }
    return spread ? "ai-line" : "slots";
}

void aiFieldPlayer(const AiField *field, RaceCars *cars)
{
    if (cars->count < 1) return;
    cars->car[0].ident = field->playerIdent[0] ? field->playerIdent : NULL;
    cars->car[0].cardefPlus1 = field->playerCardefPlus1;
}

bool aiSetupNeedsOpponents(const EventSetup *s)
{
    return eventKindSupport(s) == EVENT_KIND_NEEDS_OPPONENTS || (s->mode == EVENT_TIMED_RUN && s->opponentCount > 0);
}

bool aiEventNeedsOpponents(const MenusEvent *e)
{
    if (!e) return false;
    /* The menu catalog counts opponents only for some modes (its R rows), so the kind decides, not the count. */
    const EventSetup s = {.mode = (uint8_t)e->mode, .subtype = e->subtype, .opponentCount = 1};
    return aiSetupNeedsOpponents(&s);
}

/* True when the stage's event packet (event.c: "MSRE", version, opponent count at byte 160 from version 2) says the
 * race has no opponents. */
static bool packetWithoutOpponents(const char *path)
{
    unsigned char head[164];
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const size_t n = fread(head, 1, sizeof head, f);
    fclose(f);
    if (n < 8 || memcmp(head, "MSRE", 4)) return false;
    if (head[4] == 1) return true;
    return n == sizeof head && head[4] == 2 && !head[160] && !head[161] && !head[162] && !head[163];
}

static uint8_t menuAnswer[MENUS_MAX_EVENTS][MENUS_MAX_EVENT_CIRCUITS];   /* 0 not asked, 1 offered, 2 refused */

void aiOpponentsMenuForget(void) { memset(menuAnswer, 0, sizeof menuAnswer); }

const char *aiOpponentsMenuBlocker(const char *packRoot, const char *circuitDir, int race, int stage)
{
    static const char *const why = "Opponent data is not in this pack";
    if (race < 0 || race >= MENUS_MAX_EVENTS || stage < 0 || stage >= MENUS_MAX_EVENT_CIRCUITS || !circuitDir) return why;
    uint8_t *answer = &menuAnswer[race][stage];
    if (!*answer) {
        char scene[ASSET_ROOT_BYTES], name[64], head[8];
        assetPathFrom(packRoot, scene, sizeof scene, circuitDir);
        char path[ASSET_ROOT_BYTES + sizeof name];
        snprintf(name, sizeof name, "events/R%03d_C%d.opponents", race, stage);
        snprintf(path, sizeof path, "%s%s", scene, name);
        FILE *f = fopen(path, "rb");
        bool roster = f && fread(head, 1, sizeof head, f) == sizeof head && !memcmp(head, ROSTER_MAGIC, sizeof head);
        if (f) fclose(f);
        snprintf(path, sizeof path, "%sevents/R%03d_C%d.bin", scene, race, stage);
        *answer = scene[0] && (packetWithoutOpponents(path) || (roster && !aiFiles(packRoot, scene))) ? 1 : 2;
    }
    return *answer == 1 ? NULL : why;
}
