/* Race fog and draw distance from the original's own values (queue V1, evidence qa/evidence/E5-light-and-fog.md).
 * The tables are game data: tools/dump_light_fog.py --pack writes them from the owner's MSR.BIN and
 * LOCATIONS.INI into fog_race.bin in the pack root. Nothing here holds a value from the game.
 *
 * Original: FOGSETUP 0x8c04597e (day keys or the night profile), then RAINDROPS 0x8c04c7bc (rain, then fog),
 * table build 0x8c02c094 (scene_fog.c), far clip 150 x IngameDrawDistance (0x8c01cae8, 0x8c092b26). */
#ifndef MSR_FOG_RACE_H
#define MSR_FOG_RACE_H

#include "citytime.h"
#include "scene_fog.h"
#include <stdbool.h>
#include <stdint.h>

enum { FOG_RACE_CITIES = 3, FOG_RACE_AREAS = 9, FOG_RACE_PACK_SIZE = 732 };

typedef struct {
    float curve[2 * SCENE_FOG_KNOTS]; /* five (position, fog amount) knots */
    uint32_t rgb;                     /* 0x00RRGGBB */
} FogRaceProfile;

typedef struct {
    FogRaceProfile target;
    uint32_t levels;                  /* the level is divided by this */
    float blend;                      /* share of the way to the target */
} FogRaceWeather;

typedef struct {
    char name[12];
    uint32_t city;
    float drawDistance;               /* IngameDrawDistance */
} FogRaceArea;

typedef struct {
    uint16_t density;
    uint8_t clearNear;
    FogRaceProfile key[CITYTIME_KEYS];
    FogRaceProfile night;
    FogRaceWeather rain, fog;
    CityDaylightRecord city[FOG_RACE_CITIES];
    FogRaceArea area[FOG_RACE_AREAS];
} FogRaceTables;

typedef struct {
    FogRaceProfile profile;
    SceneFog scene;                   /* table, colour, density; passes left to the caller */
    float farClip;
    int night;                        /* decided once, at race load, as the original does */
} FogRaceScene;

bool fogRaceRead(FogRaceTables *out, const char *path);
/* `circuit` is the port's circuit id ("STJAMES 27"). rtc is the system clock; rain is 0..5, fog 0..2.
 * False if the circuit or a value is unusable; *out is then untouched. */
bool fogRaceSelect(const FogRaceTables *tables, const char *circuit, const CityDate *rtc, int homeGmt,
                   int rain, int fog, FogRaceScene *out);

/* One call for a race load: reads `path`, selects for the event's rain (0..5) and fog (0..2) levels and fills `scene` (city and, when
 * skyLoaded, sky passes). Returns false and leaves `scene` alone when the pack has no fog_race.bin or
 * the circuit is unknown. The far clip of the last successful call is fogRaceFarClip() (0 if none). */
bool fogRaceApply(SceneFog *scene, const char *path, const char *circuit, const CityDate *rtc,
                  bool skyLoaded, int rain, int fog);
float fogRaceFarClip(void);

/* The fog follows the city clock during the race (original: FOGSETUP 0x8c04597e then RAINDROPS, every tick).
 * Call with the system clock between frames, only for a scene that fogRaceApply filled, and not while paused (the
 * original's day path stops on the pause flag [0x8c53b380]). Selects at most once per
 * clock second, with the night decision, key times, weather and home zone of the load. True only when the table or
 * the colour of `scene` changed (the caller then rebuilds the GPU table); passes and density are left alone. */
bool fogRaceRefresh(SceneFog *scene, const CityDate *rtc);
/* Race restart: the original runs the race set-up again (0x8c01c9e8 -> 0x8c01bbc4), which decides night anew from
 * the clock (0x8c01bd58), and starts its tasks again, FOGSETUP's key builder included (0x8c073e1c switches to the
 * race list 0x8c10a910): night and key times are both taken from the date now. The next refresh selects. */
void fogRaceRestart(const CityDate *rtc);
/* Changes reported by fogRaceRefresh since the load. */
unsigned fogRaceChanges(void);

#endif
