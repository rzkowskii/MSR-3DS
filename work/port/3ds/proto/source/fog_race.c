/* See fog_race.h. Compile with -ffp-contract=off: the original rounds each FPU op. */
#include "fog_race.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* 0x8c092b26 receives 150 x the area's draw distance. */
#define FOG_RACE_FAR_PER_DISTANCE 150.0f

static float lastFar;

/* The race on screen, kept for the clock refresh. The original builds its keys when the FOGSETUP task starts
 * (0x8c0453f8 -> 0x8c045408, at a load and again at a restart) and decides night at race set-up (0x8c01bd58);
 * its tick 0x8c04597e only reads them. */
static struct {
    bool armed;
    FogRaceTables tables;
    int area, rain, fog, night, homeGmt;
    int32_t times[CITYTIME_KEYS];
    CityDate seen;                    /* the console second last selected for */
    unsigned changes;
} race;

static uint32_t take32(const uint8_t **at)
{
    const uint8_t *b = *at;
    *at += 4;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static float takeF(const uint8_t **at)
{
    const uint32_t bits = take32(at);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static bool takeProfile(const uint8_t **at, FogRaceProfile *p)
{
    bool ok = true;
    for (unsigned i = 0; i < 2 * SCENE_FOG_KNOTS; ++i) {
        p->curve[i] = takeF(at);
        ok &= isfinite(p->curve[i]) && p->curve[i] >= 0.0f && p->curve[i] <= 1.0f;
    }
    p->rgb = take32(at);
    return ok && p->rgb <= 0xffffff;
}

bool fogRaceRead(FogRaceTables *out, const char *path)
{
    uint8_t bytes[FOG_RACE_PACK_SIZE + 1];
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    const size_t got = fread(bytes, 1, sizeof bytes, file);
    const bool readOk = !ferror(file);
    if (fclose(file) != 0 || !readOk || got != FOG_RACE_PACK_SIZE || memcmp(bytes, "MSRFOGR1", 8)) return false;

    FogRaceTables t;
    const uint8_t *at = bytes + 8;
    t.density = (uint16_t)(at[0] | at[1] << 8);
    t.clearNear = at[2];
    at += 4;
    bool ok = t.clearNear <= SCENE_FOG_ENTRIES;
    for (unsigned i = 0; i < CITYTIME_KEYS; ++i) ok &= takeProfile(&at, &t.key[i]);
    ok &= takeProfile(&at, &t.night);
    FogRaceWeather *weather[2] = {&t.rain, &t.fog};
    for (unsigned i = 0; i < 2; ++i) {
        ok &= takeProfile(&at, &weather[i]->target);
        weather[i]->levels = take32(&at);
        weather[i]->blend = takeF(&at);
        ok &= weather[i]->levels > 0 && weather[i]->blend >= 0.0f && weather[i]->blend <= 1.0f;
    }
    for (unsigned i = 0; i < FOG_RACE_CITIES; ++i) {
        CityDaylightRecord *c = &t.city[i];
        c->gmt = (int32_t)take32(&at);
        c->dayA = (int32_t)take32(&at);
        c->dawnA = takeF(&at);
        c->duskA = takeF(&at);
        c->dayB = (int32_t)take32(&at);
        c->dawnB = takeF(&at);
        c->duskB = takeF(&at);
        ok &= c->gmt >= -12 && c->gmt <= 14 && c->dayA >= 0 && c->dayA < 367 && c->dayB >= 0 && c->dayB < 367 &&
              c->dayA - c->dayB != 1 && c->dayB - c->dayA != 1;  /* the daylight code divides by the gap - 1 */
    }
    for (unsigned i = 0; i < FOG_RACE_AREAS; ++i) {
        memcpy(t.area[i].name, at, sizeof t.area[i].name);
        at += sizeof t.area[i].name;
        t.area[i].city = take32(&at);
        t.area[i].drawDistance = takeF(&at);
        ok &= !t.area[i].name[sizeof t.area[i].name - 1] && t.area[i].city < FOG_RACE_CITIES &&
              t.area[i].drawDistance > 0.0f && t.area[i].drawDistance < 100.0f;
    }
    if (!ok || at != bytes + FOG_RACE_PACK_SIZE) return false;
    *out = t;
    return true;
}

/* 0x8c04c7bc: blend the live profile toward the weather target scaled by level/levels (knot positions too;
 * the colour is not scaled). */
static void applyWeather(FogRaceProfile *p, const FogRaceWeather *w, int level)
{
    if (!level) return;
    const float share = (float)level / (float)w->levels;
    for (unsigned i = 0; i < 2 * SCENE_FOG_KNOTS; ++i) {
        const float goal = share * w->target.curve[i];
        float step = goal - p->curve[i];
        step = w->blend * step;
        p->curve[i] = step + p->curve[i];
    }
    uint32_t rgb = 0;
    for (unsigned shift = 0; shift <= 16; shift += 8) {
        const int c = (int)(p->rgb >> shift & 255), g = (int)(w->target.rgb >> shift & 255);
        float v = w->blend * (float)(g - c);
        v = v + (float)c;
        rgb |= ((uint32_t)(int)v & 255u) << shift;
    }
    p->rgb = rgb;
}

static int findArea(const FogRaceTables *tables, const char *circuit)
{
    if (!circuit) return -1;
    const char *space = strchr(circuit, ' ');
    const size_t length = space ? (size_t)(space - circuit) : strlen(circuit);
    for (unsigned i = 0; i < FOG_RACE_AREAS; ++i)
        if (strlen(tables->area[i].name) == length && !memcmp(circuit, tables->area[i].name, length)) return (int)i;
    return -1;
}

static void cityClock(const FogRaceTables *tables, int area, const CityDate *rtc, int homeGmt, CityDate *city)
{
    citytimeCityClock(rtc, tables->city[tables->area[area].city].gmt, homeGmt, 0, 0, 30, city);
}

/* One tick of FOGSETUP then RAINDROPS, for a night decision and key times already taken. */
static bool selectTick(const FogRaceTables *tables, int area, int night, const int32_t times[CITYTIME_KEYS],
                       const CityDate *city, int rain, int fog, FogRaceScene *out)
{
    FogRaceScene scene;
    scene.night = night;
    if (scene.night) {
        scene.profile = tables->night;
    } else {
        CityKeyframe keys[CITYTIME_KEYS];
        for (unsigned i = 0; i < CITYTIME_KEYS; ++i) {
            memcpy(keys[i].value, tables->key[i].curve, sizeof keys[i].value);
            keys[i].rgb = tables->key[i].rgb;
            keys[i].unknown2c = 0;
            keys[i].time = times[i];
        }
        CityLightState state;
        int32_t clamp;
        if (!citytimeLightUpdate(keys, times[6] - times[0], city->hour, city->minute, city->second,
                                 tables->density, &state, &clamp)) return false;
        memcpy(scene.profile.curve, state.value, sizeof scene.profile.curve);
        scene.profile.rgb = state.rgb;
    }
    applyWeather(&scene.profile, &tables->rain, rain);
    applyWeather(&scene.profile, &tables->fog, fog);
    if (!sceneFogTable(scene.scene.coefficient, scene.profile.curve, tables->clearNear)) return false;
    scene.scene.rgb = scene.profile.rgb;
    scene.scene.density = tables->density;
    scene.scene.passes = 0;
    scene.farClip = FOG_RACE_FAR_PER_DISTANCE * tables->area[area].drawDistance;
    *out = scene;
    return true;
}

static void keyTimes(const FogRaceTables *tables, int area, const CityDate *city, int32_t times[CITYTIME_KEYS])
{
    int32_t dawn, dusk;
    citytimeDaylight(&tables->city[tables->area[area].city], city->month, city->day, &dawn, &dusk, times);
}

static bool dateUsable(const CityDate *rtc)
{
    return rtc && rtc->month >= 1 && rtc->month <= 12 && rtc->day >= 1 && rtc->day <= 31 &&
           rtc->hour >= 0 && rtc->hour <= 23;
}

bool fogRaceSelect(const FogRaceTables *tables, const char *circuit, const CityDate *rtc, int homeGmt,
                   int rain, int fog, FogRaceScene *out)
{
    const int area = findArea(tables, circuit);
    if (area < 0 || !dateUsable(rtc) || rain < 0 || rain > (int)tables->rain.levels ||
        fog < 0 || fog > (int)tables->fog.levels) return false;
    CityDate city;
    cityClock(tables, area, rtc, homeGmt, &city);
    int32_t times[CITYTIME_KEYS];
    keyTimes(tables, area, &city, times);
    return selectTick(tables, area, citytimeIsNight(times, city.hour, city.minute, city.second), times, &city,
                      rain, fog, out);
}

bool fogRaceApply(SceneFog *scene, const char *path, const char *circuit, const CityDate *rtc,
                  bool skyLoaded, int rain, int fog)
{
    FogRaceScene selected;
    lastFar = 0.0f;
    race.armed = false;
    const int homeGmt = citytimeHomeGmt();
    if (!fogRaceRead(&race.tables, path) ||
        !fogRaceSelect(&race.tables, circuit, rtc, homeGmt, rain, fog, &selected)) return false;
    selected.scene.passes = (uint8_t)(SCENE_FOG_CITY | (skyLoaded ? SCENE_FOG_SKY : 0));
    *scene = selected.scene;
    lastFar = selected.farClip;

    race.area = findArea(&race.tables, circuit);
    race.rain = rain;
    race.fog = fog;
    race.homeGmt = homeGmt;
    race.night = selected.night;
    CityDate city;
    cityClock(&race.tables, race.area, rtc, homeGmt, &city);
    keyTimes(&race.tables, race.area, &city, race.times);
    race.seen = *rtc;
    race.changes = 0;
    race.armed = true;
    return true;
}

bool fogRaceRefresh(SceneFog *scene, const CityDate *rtc)
{
    if (!race.armed || !dateUsable(rtc) || !memcmp(&race.seen, rtc, sizeof *rtc)) return false;
    race.seen = *rtc;
    CityDate city;
    cityClock(&race.tables, race.area, rtc, race.homeGmt, &city);
    FogRaceScene selected;
    if (!selectTick(&race.tables, race.area, race.night, race.times, &city, race.rain, race.fog, &selected))
        return false;
    if (selected.scene.rgb == scene->rgb &&
        !memcmp(selected.scene.coefficient, scene->coefficient, sizeof scene->coefficient)) return false;
    memcpy(scene->coefficient, selected.scene.coefficient, sizeof scene->coefficient);
    scene->rgb = selected.scene.rgb;
    ++race.changes;
    return true;
}

void fogRaceRestart(const CityDate *rtc)
{
    if (!race.armed || !dateUsable(rtc)) return;
    CityDate city;
    cityClock(&race.tables, race.area, rtc, race.homeGmt, &city);
    keyTimes(&race.tables, race.area, &city, race.times);
    race.night = citytimeIsNight(race.times, city.hour, city.minute, city.second);
    memset(&race.seen, 0, sizeof race.seen);   /* month 0 is no date: the next refresh selects */
}

unsigned fogRaceChanges(void)
{
    return race.changes;
}

float fogRaceFarClip(void)
{
    return lastFar;
}
