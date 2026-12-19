#include "effects_world.h"
#include "camera_3ds.h" /* camMirrorOn */
#include "camera_race.h"
#include "diag.h"
#include "citytime.h"
#include "effects_draw.h"
#include "effects_flare.h"
#include "effects_flare_draw.h"
#include "effects_gantry_draw.h"
#include "effects_lights_draw.h"
#include "effects_particles.h"
#include "effects_shadow_skid.h"
#include "fog_race.h"
#include "prop_scenery_draw.h"
#include "qa_campose.h"
#include <math.h>
#include <time.h>

static bool shadows, scenery, lights, lightsAtNight, clockKnown;
static float sceneryFar; /* the race's far distance, 0 = unknown */
static const float MIRROR_FAR = 0.4f; /* x the unreduced far (0x8c109ffc, 0x8c01d292) */
static bool mirrorDrawn;              /* this frame's effect buffer already holds the mirror's view */
static bool particles;
static bool flares;
static bool gantry;
static int fogSeen; /* the event's Fog level, known from the first draw */
static int32_t cityGmt;

static bool currentDate(CityDate *date)
{
    if (qaCamposeActive()) {
        qaCamposeSceneDate(date);
        return true;
    }
    const time_t now = time(NULL);
    struct tm c;
    if (now == (time_t)-1 || !gmtime_r(&now, &c)) return false;
    *date = (CityDate){c.tm_hour, c.tm_min, c.tm_sec, c.tm_mday, c.tm_mon + 1, c.tm_year + 1900};
    return true;
}

void effectsWorldLoad(const char *topRoot, const char *circuitRoot, const char *fogPath, const char *circuit,
                      bool night, int cars, const CityDate *sceneDate)
{
    effectsWorldUnload();
    shadows = effectsShadowSkidLoad(topRoot);
    scenery = propSceneryLoad(circuitRoot, night, cars);
    lights = effectsLightsLoad(circuitRoot, night);
    lightsAtNight = night;
    particles = effectsParticlesLoad(topRoot, night);
    gantry = effectsGantryLoad(topRoot, night);
    if ((shadows || scenery || lights || particles || gantry) && !effectsDrawInit(camMirrorOn() ? 2 : 1)) {
        effectsWorldUnload();
        return;
    }
    CityDate date;
    if (!scenery && !shadows) return;
    if (sceneDate && sceneDate->year > 0) date = *sceneDate;
    else if (!currentDate(&date)) return;
    if (scenery)
        clockKnown = citytimeAudioRacePhase(&date, citytimeBankForCircuit(circuit), citytimeHomeGmt(), &cityGmt) >= 0;
    /* This race's own distance: fogRaceFarClip() is only set when the race takes its fog from the tables. */
    static FogRaceTables tables;
    static FogRaceScene scene;
    if (fogRaceRead(&tables, fogPath) && fogRaceSelect(&tables, circuit, &date, citytimeHomeGmt(), 0, 0, &scene))
        sceneryFar = scene.farClip;
}

void effectsWorldCar(const char *topRoot, const char *vehicleId)
{
    flares = effectsFlareLoad(topRoot, vehicleId);
    if (flares && !shadows && !scenery && !lights && !particles && !gantry && !effectsDrawInit(camMirrorOn() ? 2 : 1)) {
        effectsFlareUnload();
        flares = false;
    }
}

void effectsWorldStartLine(const char *circuitRoot, const GatePoint *gate0, const CollisionGrid *grid)
{
    float pts[6];
    const float *raw = NULL;
    if (gate0) {
        pts[0] = gate0[0].x; pts[1] = gate0[0].y; pts[2] = gate0[0].z;
        pts[3] = gate0[1].x; pts[4] = gate0[1].y; pts[5] = gate0[1].z;
        raw = pts;
    }
    gantry = effectsGantryPrepare(circuitRoot, raw, grid);
    if (gantry && !effectsDrawViews() && !effectsDrawInit(camMirrorOn() ? 2 : 1)) {
        effectsGantryUnload();
        gantry = false;
    }
}

void effectsWorldSetLens(float focalX, float focalY)
{
    effectsLightsSetLens(focalX, focalY);
    effectsFlareSetLens(focalX, focalY);
}

/* Car slot i's record, NULL for a car that is out; returns the number of slots. Also resolves opponent lamp models. */
static unsigned carRecords(const VehicleSim *player, const RaceCars *opponents, const uint8_t *records[RACE_CARS_MAX])
{
    unsigned count = 1;
    records[0] = player->car;
    for (int i = 1; opponents && i < opponents->count && i < RACE_CARS_MAX; i++) {
        if (opponents->car[i].live) {
            records[count] = opponents->car[i].sim->car;
            if (flares && opponents->car[i].ident) effectsFlareSetSlot(count, opponents->car[i].ident);
        } else {
            records[count] = NULL;
        }
        count++;
    }
    return count;
}

void effectsWorldReset(void)
{
    if (flares) effectsFlareReset();
    if (shadows) effectsShadowSkidReset();
    if (scenery) propSceneryReset();
    if (particles) effectsParticlesReset();
}

void effectsWorldSetTyreSmoke(bool on) { effectsParticlesSetSmoke(on); }

void effectsWorldTick(const VehicleSim *player, const RaceCars *opponents, float cameraX)
{
    if (qaCamposeActive()) return;
    if (scenery) propSceneryTick();
    if ((!shadows && !particles && !flares) || !player) return;
    const uint8_t *records[RACE_CARS_MAX] = {0};
    const unsigned count = carRecords(player, opponents, records);
    /* Headlights are on at night or in Fog 2 (car+0x3cc, 0x8c0361a0). */
    if (flares) effectsFlareTickCars(records, count, lightsAtNight || fogSeen == 2);
    effectsShadowSkidTick(records, count, cameraX);
    /* The event's Rain level is the one the tyre model was given ([0x8c1a3f34] in the original). */
    if (particles) effectsParticlesTick(records, count, cameraX, player->config.gripCondition);
}

void effectsWorldPose(const float eye[3], const float at[3], const float up[3], const uint8_t *carRecord,
                      int rainLevel, int fogLevel)
{
    fogSeen = fogLevel;
    if (flares) {
        effectsFlareReset();
        if (carRecord) {
            const uint8_t *records[1] = {carRecord};
            /* 0x8c036310 ramps fade[0] by 0.2 per tick: 5 ticks bring lit head/tail lamps to full strength. */
            for (int i = 0; i < 5; i++) effectsFlareTickCars(records, 1, lightsAtNight || fogLevel == 2);
        }
    }
    if (!particles) return;
    if (rainLevel < 2 || !eye || !at || !up) {
        effectsParticlesPoseRain(NULL, 0);
        return;
    }
    float f[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(fl > 1.0e-5f)) {
        effectsParticlesPoseRain(NULL, 0);
        return;
    }
    for (int i = 0; i < 3; i++) f[i] /= fl;
    float r[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]};
    const float rl = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (!(rl > 1.0e-5f)) {
        effectsParticlesPoseRain(NULL, 0);
        return;
    }
    for (int i = 0; i < 3; i++) r[i] /= rl;
    const float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const EffectCamera cam = {{eye[0], eye[1], eye[2]}, {r[0], r[1], r[2]}, {u[0], u[1], u[2]}, {f[0], f[1], f[2]}, 0.0f};
    effectsParticlesPoseRain(&cam, rainLevel);
}

static void drawStanding(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float farLimit,
                         float clipFar, bool sceneFog, bool mirror);

void effectsWorldDrawOpaque(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float clipFar,
                            bool sceneFog)
{
    if (!shadows && !scenery && !lights && !particles && !flares && !gantry) return;
    if (!mirrorDrawn) effectsDrawFrame();
    mirrorDrawn = false;
    effectsDrawNextView();
    drawStanding(view, modelViewLoc, uvScaleLoc, eye, sceneryFar, clipFar, sceneFog, false);
}

/* Day light sprites, start-line overhead gantry, and animated scenery; far is the view's far distance. */
static void drawStanding(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float farLimit,
                         float clipFar, bool sceneFog, bool mirror)
{
    const float at[3] = {eye.x, eye.y, eye.z};
    /* Day sprites are cut-outs that write depth; night sprites wait for effectsWorldDrawDecals. */
    if (lights && !lightsAtNight) {
        effectsDrawBegin(view, modelViewLoc, uvScaleLoc);
        effectsLightsDraw(view, at, sceneFog, mirror);
        effectsDrawEnd();
    }
    if (gantry) {
        effectsDrawBegin(view, modelViewLoc, uvScaleLoc);
        effectsGantryDraw(sceneFog);
        effectsDrawEnd();
    }
    if (!scenery) return;
    CityDate date, city;
    if (clockKnown && currentDate(&date)) {
        citytimeCityClock(&date, cityGmt, citytimeHomeGmt(), 0, 0, 30, &city);
        propSceneryClock(city.hour, city.minute, city.second);
    }
    effectsDrawBegin(view, modelViewLoc, uvScaleLoc);
    propSceneryDraw(at, farLimit, clipFar, sceneFog);
    effectsDrawEnd();
}

/* A car's shadow comes only with a drawn body (0x8c03699a). The body is a model draw: not drawn when farther than
 * the view's far plus the model's radius plus 5 on any axis (0x8c0dcc0a), nor when outside the view (0x8c093634,
 * 0x8c037b8e). The hull's corner stands for the model's radius, a sphere of it for the model's box. */
static bool mirrorShowsCar(const VehicleSim *car, const C3D_Mtx *view, const float camera[3], float farLimit)
{
    const float x = car->wallSpec.hullHalfX, z = car->wallSpec.hullHalfZ;
    const float radius = sqrtf(x * x + z * z), reach = farLimit + radius + 5.0f;
    float d[3];
    for (int i = 0; i < 3; i++) {
        d[i] = effectsRecordFloat(car->car, 48 + 4 * i) - camera[i];
        if (farLimit > 0.0f && !(fabsf(d[i]) <= reach)) return false;
    }
    /* The look-at matrix's rows are the camera's right, up and backward axes. */
    float at[3];
    for (int i = 0; i < 3; i++) at[i] = view->r[i].x * d[0] + view->r[i].y * d[1] + view->r[i].z * d[2];
    const float depth = -at[2], tanY = CAM_MIRROR_TAN_Y, tanX = CAM_MIRROR_TAN_Y * CAM_MIRROR_ASPECT;
    return depth >= -radius && fabsf(at[0]) <= tanX * depth + radius * sqrtf(1.0f + tanX * tanX) &&
           fabsf(at[1]) <= tanY * depth + radius * sqrtf(1.0f + tanY * tanY);
}

/* Road decals, night lights, car lamps, smoke and rain. A view that follows the car from an attached preset (the
 * bumper and in-car cameras, and the rear mirror) does not draw the player's own car (0x8c036388..0x8c03642c), so
 * neither its shadow nor its lamps; night headlight beams (0x8c0d0d70) still project onto the road ahead. */
static void drawLying(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float eyeLift,
                      const VehicleGroundGrid *ground, const VehicleSim *player, const RaceCars *opponents,
                      const EffectsPosedCar *posed, bool hideOwnCar, int fogLevel, bool mirror)
{
    const bool posedMark = shadows && !player && posed && posed->record && !hideOwnCar &&
                           posed->halfX > 0.0f && posed->halfZ > 0.0f;
    const bool marks = shadows && player, glows = lights && lightsAtNight;
    const bool air = particles && (player || (qaCamposeActive() && qaCamposeRain() >= 2));
    const bool lamps = flares && player;
    if (!marks && !posedMark && !glows && !air && !lamps) return;
    const float farLimit = mirror ? MIRROR_FAR * sceneryFar : 0.0f;
    const bool ownHidden = mirror || hideOwnCar;
    effectsDrawBegin(view, modelViewLoc, uvScaleLoc);
    if (marks) {
        const float camera[3] = {eye.x, eye.y + eyeLift, eye.z};
        const bool tvCamera = !mirror && !qaCamposeActive() && camTvActive();
        if (!ownHidden)
            effectsShadowDraw(ground, player->car, player->wallSpec.hullHalfX, player->wallSpec.hullHalfZ, camera,
                              fogLevel, tvCamera);
        for (int i = 1; opponents && i < opponents->count && i < RACE_CARS_MAX; i++) {
            const RaceCar *o = &opponents->car[i];
            if (o->live && (!mirror || mirrorShowsCar(o->sim, view, camera, farLimit)))
                effectsShadowDraw(ground, o->sim->car, o->sim->wallSpec.hullHalfX, o->sim->wallSpec.hullHalfZ,
                                  camera, fogLevel, tvCamera);
        }
        effectsSkidDraw(camera, fogLevel, tvCamera, farLimit);
        /* Night headlight road beams (0x8c0d0d70, outside the own-car-hidden check in 0x8c036350:685). */
        if (lightsAtNight && flares) {
            float headLamp[3];
            if (!mirror && effectsFlareHeadLamp(0, headLamp))
                effectsBeamDraw(ground, player->car, headLamp, true);
            for (int i = 1; opponents && i < opponents->count && i < RACE_CARS_MAX; i++) {
                const RaceCar *o = &opponents->car[i];
                if (!o->live || (mirror && !mirrorShowsCar(o->sim, view, camera, farLimit))) continue;
                if (o->ident) effectsFlareSetSlot((unsigned)i, o->ident);
                if (effectsFlareHeadLamp((unsigned)i, headLamp))
                    effectsBeamDraw(ground, o->sim->car, headLamp, false);
            }
        }
    } else if (posedMark) {
        const float at[3] = {eye.x, eye.y, eye.z};
        effectsShadowDraw(ground, posed->record, posed->halfX, posed->halfZ, at, fogLevel, false);
        float headLamp[3];
        if (lightsAtNight && flares && effectsFlareHeadLamp(0, headLamp))
            effectsBeamDraw(ground, posed->record, headLamp, true);
    }
    if (glows) {
        const float at[3] = {eye.x, eye.y, eye.z};
        effectsLightsDraw(view, at, false, mirror);
    }
    if (lamps) {
        const float at[3] = {eye.x, eye.y, eye.z};
        const uint8_t *records[RACE_CARS_MAX] = {0};
        const unsigned count = carRecords(player, opponents, records);
        if (ownHidden) records[0] = NULL;
        effectsFlareDraw(view, at, records, count, lightsAtNight || fogLevel == 2, mirror);
        /* The rain drops near a lit lamp take its colour; each view's car draw adds it again (0x8c0482de). */
        if (air && effectsParticlesLampsWanted()) {
            static RainLamp rainLamps[EFFECTS_FLARE_SLOTS * EFFECTS_FLARE_CAR_LAMPS];
            effectsParticlesLamps(rainLamps, effectsFlareRainLamps(at, records, count, lightsAtNight || fogLevel == 2,
                                                                   rainLamps, sizeof rainLamps / sizeof *rainLamps));
        }
    }
    if (air) {
        if (mirror) effectsParticlesDrawMirror(view, eye);
        else effectsParticlesDraw(view, eye, ownHidden);
    }
    effectsDrawEnd();
}

void effectsWorldDrawDecals(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float eyeLift,
                            const VehicleGroundGrid *ground, const VehicleSim *player, const RaceCars *opponents,
                            const EffectsPosedCar *posed, bool hideOwnCar, int fogLevel)
{
    fogSeen = fogLevel;
    drawLying(view, modelViewLoc, uvScaleLoc, eye, eyeLift, ground, player, opponents, posed, hideOwnCar, fogLevel,
              false);
}

void effectsWorldDrawMirror(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float eyeLift,
                            const VehicleGroundGrid *ground, const VehicleSim *player, const RaceCars *opponents,
                            int fogLevel, float clipFar, bool sceneFog)
{
    if ((!shadows && !scenery && !lights && !particles && !flares && !gantry) || effectsDrawViews() < 2) return;
    effectsDrawFrame();
    mirrorDrawn = true;
    drawStanding(view, modelViewLoc, uvScaleLoc, eye, MIRROR_FAR * sceneryFar, clipFar, sceneFog, true);
    drawLying(view, modelViewLoc, uvScaleLoc, eye, eyeLift, ground, player, opponents, NULL, true, fogLevel, true);
}

void effectsWorldPlaceVram(void)
{
    /* A handful of small textures cover much of the screen at launch.
     * Use the same limits, linear fallback and wake restore as the city. */
    if (flares) effectsFlarePlaceVram();
    if (particles) effectsParticlesPlaceVram();
    if (shadows) effectsShadowSkidPlaceVram(lightsAtNight);
    if (lights) effectsLightsPlaceVram();
}

void effectsWorldUnload(void)
{
    if (effectsDrawViews() > 1) {
        unsigned mirrorPeak, mainPeak, refused;
        effectsDrawPeaks(&mirrorPeak, &mainPeak, &refused);
        diagLog("MIRROR effects peak_vertices mirror=%u main=%u lists_refused=%u", mirrorPeak, mainPeak, refused);
    }
    effectsShadowSkidUnload();
    propSceneryUnload();
    effectsLightsUnload();
    effectsFlareUnload();
    effectsParticlesUnload();
    effectsGantryUnload();
    effectsDrawExit();
    shadows = scenery = lights = lightsAtNight = clockKnown = false;
    particles = false;
    flares = false;
    gantry = false;
    mirrorDrawn = false;
    fogSeen = 0;
    sceneryFar = 0.0f;
}
