/* City clock, daylight window, time-of-day phase and fog/light keyframe interpolation.
 * Clean-room port from the MSR.BIN (Dreamcast USA Rev A) decode in lanes/2.4/README.md.
 * Every function names the retail routine it reproduces; oracle: lanes/2.4/tools/citytime_oracle.py.
 */
#ifndef MSR_CITYTIME_H
#define MSR_CITYTIME_H
#include <stdint.h>

/* 0x8c4b1b28 (system) and 0x8c1a3f7c (city) date blocks: six consecutive words. */
typedef struct { int32_t hour, minute, second, day, month, year; } CityDate;

/* One 0x54-byte LOCATIONS.INI [CITY] record at 0x8c1987a0 + city*0x54; only the fields
 * the clock/daylight code reads.  The day/dawn/dusk names follow the INI key order
 * (LongestDay/Dawn/Dusk then ShortestDay/Dawn/Dusk); the INI reader was not traced. */
typedef struct {
    int32_t gmt;        /* +0x38 */
    int32_t dayA;       /* +0x3c day number as the original stores it (qa/evidence/E5-light-and-fog.md) */
    float   dawnA;      /* +0x40 hours as h.mm (LongestDawn) */
    float   duskA;      /* +0x44 (LongestDusk) */
    int32_t dayB;       /* +0x48 (ShortestDay) */
    float   dawnB;      /* +0x4c (ShortestDawn) */
    float   duskB;      /* +0x50 (ShortestDusk) */
} CityDaylightRecord;

#define CITYTIME_KEYS 7
#define CITYTIME_KEY_FLOATS 10

/* One 0x34-byte keyframe of the table at 0x8c4b1980. */
typedef struct {
    float    value[CITYTIME_KEY_FLOATS]; /* +0x00..+0x24 interpolated linearly */
    uint32_t rgb;                        /* +0x28 0x00RRGGBB, interpolated per channel */
    uint32_t unknown2c;                  /* +0x2c not read by the update */
    int32_t  time;                       /* +0x30 seconds since midnight */
} CityKeyframe;

/* 0x8c4b1aec..0x8c4b1b18 written by the FOGSETUP update. */
typedef struct {
    float    value[CITYTIME_KEY_FLOATS];
    uint32_t rgb;     /* 0x8c4b1b14 */
    uint32_t extra;   /* 0x8c4b1b18 = [0x8c528ad0] */
} CityLightState;

/* 0x8c011cfc: system date -> city date. demoHour/forcedHour are [0x8c1ac1fc]/[0x8c1a3f44]
 * (0 = not set); forcedMinute is [0x8c109e0c] (30 in the image). */
void citytimeCityClock(const CityDate *sys, int32_t cityGmt, int32_t homeGmt,
                       int32_t demoHour, int32_t forcedHour, int32_t forcedMinute, CityDate *city);

/* The two hour overrides the original keeps in globals: 0x8c1ac1fc (the TOD cheat) and 0x8c1a3f44
 * (a quick race's time of day). They apply to every city clock whose caller passes 0. 0 = not set. */
void citytimeForceHour(int32_t cheatHour, int32_t raceHour);

/* 0x8c0228fc: city audio uses the system clock and the city's GMT offset. */
int32_t citytimeAudioClockSeconds(const CityDate *sys, int32_t cityGmt);

/* City audio bank variant 1 London, 2 San Francisco, 3 Tokyo. */
int citytimeAudioRaceLayout(const CityDate *sys, unsigned bank, int32_t homeGmt,
                            int32_t *cityGmt);

/* City bank 1 London, 2 San Francisco, 3 Tokyo from a circuit id such as "PACIFIC 01"; 0 if unknown. */
unsigned citytimeBankForCircuit(const char *circuit);

/* Same clock and daylight window; returns the sky phase digit 1 dawn, 2 day, 3 dusk, 4 night
 * (0 if none holds), or -1 for an unknown bank. */
int citytimeAudioRacePhase(const CityDate *sys, unsigned bank, int32_t homeGmt,
                           int32_t *cityGmt);

/* 0x8c045f2c: h.mm float hours -> seconds (minutes truncated after *100). */
int32_t citytimeHoursToSeconds(float hhmm);

/* 0x8c045f52: (month-1, day-1) -> 0-based day of year, February always 28. */
int32_t citytimeDayOfYear(int32_t month0, int32_t day0);

/* 0x8c045fa4: dawn/dusk for (month, day) and the seven keyframe times
 * (dawn + {0, 1/16, 1/4, 1/2, 3/4, 15/16, 1} * (dusk - dawn)). */
void citytimeDaylight(const CityDaylightRecord *rec, int32_t month, int32_t day,
                      int32_t *dawn, int32_t *dusk, int32_t keyTimes[CITYTIME_KEYS]);

/* Phase predicates over the keyframe times (key[0]..key[6]); h/m/s is the city clock. */
int citytimeIsNight(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s);      /* 0x8c04619c */
int citytimeIsDawnPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s);  /* 0x8c046204 */
int citytimeIsDayPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s);   /* 0x8c046298 */
int citytimeIsDuskPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s);  /* 0x8c046324 */

/* 0x8c076a20 sky texture choice: phase digit 1 dawn, 2 day, 3 dusk, 4 night (later tests win;
 * returns 0 if none holds, where the original leaves its stack slot unset). */
int citytimeSkyPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s);
/* Variant (0-based, name digit = variant+1) from [0x8c1a3f34]/[0x8c1a3f38]; rand is
 * sceneryRand-compatible (0x8c02fc08) and is called at most once. */
int citytimeSkyVariant(int32_t setting34, int32_t setting38, int32_t (*nextRand)(void));
/* "SkyCPV": C = city+1, P = phase, V = variant+1 (COMMON.GHD type-0x13 names). */
void citytimeSkyName(int32_t city, int32_t phase, int32_t variant, char out[8]);

/* Sky texture name for a race in the city of `bank` (1 London, 2 San Francisco, 3 Tokyo) at the
 * system clock: phase from citytimeAudioRacePhase, variant from citytimeSkyVariant with the
 * weather set by citytimeSkyWeather ([0x8c1a3f34] rain, [0x8c1a3f38] fog; qa/evidence/E5-light-and-fog.md), name from citytimeSkyName.
 * City index for the name digit: San Francisco 0, London 1, Tokyo 2 (msr_lang.h MSRC_*;
 * qa/sky-render-evidence.md puts London at index one). Returns the phase digit (name filled),
 * 0 if no phase holds, -1 for an unknown bank. */
/* The player's time zone in whole hours ([0x8c1a4110]): the one value the original's city clock 0x8c011cfc subtracts.
 * Set at race load from the pack's scene_home_gmt; 0 until set. citytimeSkyChoice, the race fog and the world effects use it. */
void citytimeSetHomeGmt(int32_t homeGmt);
int32_t citytimeHomeGmt(void);
/* The race's rain (0..5) and fog (0..2) levels for citytimeSkyChoice; 0, 0 until set. */
void citytimeSkyWeather(int32_t rain, int32_t fog);
int citytimeSkyChoice(const CityDate *sys, unsigned bank, int32_t (*nextRand)(void), char out[8]);

/* 0x8c04597e race-active path ([0x8c1ac2c8] != 0, [0x8c1a3f30] == 0, [0x8c53b380] == 0).
 * span is [0x8c5288f8]; *clampOut receives [0x8c5288f4]. Returns 0 when the original leaves
 * the output untouched (time strictly inside the table but in no closed segment), else 1. */
int citytimeLightUpdate(const CityKeyframe keys[CITYTIME_KEYS], int32_t span,
                        int32_t h, int32_t m, int32_t s, uint32_t extra,
                        CityLightState *out, int32_t *clampOut);

#endif
