/* See citytime.h. Compile with -ffp-contract=off: the original rounds each FPU op. */
#include "citytime.h"
#include <string.h>

static const int32_t kMonthDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; /* 0x8c0f211c */
static const float kKeyFraction[CITYTIME_KEYS] = { 0.0f, 0.0625f, 0.25f, 0.5f, 0.75f, 0.9375f, 1.0f }; /* 0x8c528940 */

static int32_t forcedCheat, forcedRace;

void citytimeForceHour(int32_t cheatHour, int32_t raceHour)
{
    forcedCheat = cheatHour;
    forcedRace = raceHour;
}

void citytimeCityClock(const CityDate *sys, int32_t cityGmt, int32_t homeGmt,
                       int32_t demoHour, int32_t forcedHour, int32_t forcedMinute, CityDate *city)
{
    int32_t hour;
    if (!demoHour) demoHour = forcedCheat;
    if (!forcedHour) forcedHour = forcedRace;
    *city = *sys;                                   /* 0x8c011d04..0x8c011d1e */
    hour = sys->hour + (cityGmt - homeGmt) + 24;    /* 0x8c011d36..0x8c011d3e */
    if (demoHour != 0 || forcedHour != 0) {
        if (demoHour != 0) hour = demoHour % 24;    /* 0x8c02fb40 = signed remainder */
        if (forcedHour != 0) hour = forcedHour % 24;
        city->minute = forcedMinute;
        city->second = 0;
    }
    /* 0x8c011d7e: retail moves the day the opposite way to the hour wrap; 24 is kept. */
    while (hour > 24) { hour -= 24; city->day -= 1; }
    while (hour < 0) { hour += 24; city->day += 1; }
    city->hour = hour;
}

int32_t citytimeAudioClockSeconds(const CityDate *sys, int32_t cityGmt)
{
    int32_t hour = (sys->hour + cityGmt + 24) % 24;
    return hour * 3600 + sys->minute * 60 + sys->second;
}

unsigned citytimeBankForCircuit(const char *circuit)
{
    /* Same area to bank table as audioParseCityTable (audio_codec.c). */
    static const char *const areas[] = {
        "FISHERMANS", "FINANCIAL", "PACIFIC", "STJAMES", "TRAFALGAR",
        "WESTMINSTER", "ASAKUSA", "SHIBUYA", "SHINJUKU"
    };
    static const unsigned banks[] = {2, 1, 3};
    if (!circuit) return 0;
    for (unsigned i = 0; i < sizeof areas / sizeof areas[0]; ++i) {
        size_t n = strlen(areas[i]);
        if (!strncmp(circuit, areas[i], n) && circuit[n] == ' ') return banks[i / 3];
    }
    return 0;
}

int citytimeAudioRacePhase(const CityDate *sys, unsigned bank, int32_t homeGmt,
                           int32_t *cityGmt)
{
    /* LOCATIONS.INI uses the same seasonal dates and daylight hours in every city. The original stores the
     * dates as 1-based day numbers (retail RAM holds 172 and 355; qa/evidence/E5-light-and-fog.md). */
    static const CityDaylightRecord daylight = {
        .dayA = 172, .dawnA = 4.00f, .duskA = 22.30f,
        .dayB = 355, .dawnB = 8.00f, .duskB = 16.00f
    };
    static const int32_t offsets[] = {0, 0, -8, 9};
    if (bank == 0 || bank >= sizeof offsets / sizeof offsets[0]) return -1;
    *cityGmt = offsets[bank];
    CityDate city;
    citytimeCityClock(sys, *cityGmt, homeGmt, 0, 0, 30, &city);
    int32_t dawn, dusk, keyTimes[CITYTIME_KEYS];
    citytimeDaylight(&daylight, city.month, city.day, &dawn, &dusk, keyTimes);
    return citytimeSkyPhase(keyTimes, city.hour, city.minute, city.second);
}

int citytimeAudioRaceLayout(const CityDate *sys, unsigned bank, int32_t homeGmt,
                            int32_t *cityGmt)
{
    int phase = citytimeAudioRacePhase(sys, bank, homeGmt, cityGmt);
    return phase < 0 ? -1 : phase == 4;   /* sky phase 4 is the night test 0x8c0461ec */
}

int32_t citytimeHoursToSeconds(float hhmm)
{
    int32_t h = (int32_t)hhmm;                      /* ftrc */
    float frac = hhmm - (float)h;
    float minutes = frac * 100.0f;                  /* 0x8c046024 */
    return h * 3600 + (int32_t)minutes * 60;
}

int32_t citytimeDayOfYear(int32_t month0, int32_t day0)
{
    int32_t sum = 0, i = 0;
    if (month0 > 0) {
        do { sum += kMonthDays[i]; i++; } while (i < month0);
    }
    return sum + day0;
}

void citytimeDaylight(const CityDaylightRecord *rec, int32_t month, int32_t day,
                      int32_t *dawnOut, int32_t *duskOut, int32_t keyTimes[CITYTIME_KEYS])
{
    int32_t doy = citytimeDayOfYear(month - 1, day - 1);
    int32_t lo, hi, s8, s4, s0, r4, dawn, dusk, i;
    float span;
    if (rec->dayA < rec->dayB) {
        lo = rec->dayA; hi = rec->dayB;
        s8 = citytimeHoursToSeconds(rec->dawnA); s4 = citytimeHoursToSeconds(rec->duskA);
        s0 = citytimeHoursToSeconds(rec->dawnB); r4 = citytimeHoursToSeconds(rec->duskB);
    } else {
        lo = rec->dayB; hi = rec->dayA;
        s8 = citytimeHoursToSeconds(rec->dawnB); s4 = citytimeHoursToSeconds(rec->duskB);
        s0 = citytimeHoursToSeconds(rec->dawnA); r4 = citytimeHoursToSeconds(rec->duskA);
    }
    if (doy >= lo && doy < hi) {                    /* 0x8c046080 */
        int32_t d = doy - lo, n = hi - lo - 1;
        dawn = s8 + ((s0 - s8) * d) / n;
        dusk = s4 + ((r4 - s4) * d) / n;
    } else {                                        /* 0x8c0460ba: wrap through the year end */
        int32_t d = doy - hi, n;
        if (d < 0) d += 365;
        n = (lo - hi) + 364;
        dawn = s0 + ((s8 - s0) * d) / n;
        dusk = r4 + ((s4 - r4) * d) / n;
    }
    *dawnOut = dawn;
    *duskOut = dusk;
    span = (float)(dusk - dawn);
    for (i = 0; i < CITYTIME_KEYS; i++) {           /* 0x8c04613e fmac */
        float product = span * kKeyFraction[i];
        float sum = product + (float)dawn;
        keyTimes[i] = (int32_t)sum;
    }
}

static int32_t citytimeOffset(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s,
                              int32_t *span)
{
    *span = keyTimes[6] - keyTimes[0];
    return h * 3600 + m * 60 + s - keyTimes[0];
}

int citytimeIsNight(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s)
{
    int32_t span, t = citytimeOffset(keyTimes, h, m, s, &span);
    return t < 0 || t > span;
}

int citytimeIsDawnPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s)
{
    int32_t span, t = citytimeOffset(keyTimes, h, m, s, &span);
    if (t < 0 || t > span) return 0;
    return t < (int32_t)((float)span * 0.1f);
}

static int32_t citytimeDayEnd(int32_t span)
{
    float f = (float)span;
    float late = f * 0.8f;                          /* 0x8c0463c4 */
    float early = f * 0.1f;                         /* 0x8c0463c0, fmac adds the rounded product */
    return (int32_t)(early + late);
}

int citytimeIsDayPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s)
{
    int32_t span, t = citytimeOffset(keyTimes, h, m, s, &span);
    if (t < 0 || t > span) return 0;
    if (t < (int32_t)((float)span * 0.1f)) return 0;
    return t < citytimeDayEnd(span);
}

int citytimeIsDuskPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s)
{
    int32_t span, t = citytimeOffset(keyTimes, h, m, s, &span);
    if (t < 0 || t > span) return 0;
    return t >= citytimeDayEnd(span);
}

int citytimeLightUpdate(const CityKeyframe keys[CITYTIME_KEYS], int32_t span,
                        int32_t h, int32_t m, int32_t s, uint32_t extra,
                        CityLightState *out, int32_t *clampOut)
{
    int32_t cur = h * 3600 + m * 60 + s - keys[0].time;
    int32_t t, seg = -1, ta = 0, tb = 0, dt, dn, i;
    if (cur < 0) cur = 0;
    if (cur > span) cur = span;
    *clampOut = cur;
    t = cur + keys[0].time;
    for (i = 0; i < CITYTIME_KEYS - 1; i++) {       /* last matching closed segment wins */
        if (keys[i].time <= t && t <= keys[i + 1].time) { seg = i; ta = keys[i].time; tb = keys[i + 1].time; }
    }
    if (seg == -1) {
        if (t < keys[0].time) { seg = 0; t = keys[0].time; }
        else if (t <= keys[6].time) return 0;
        else { seg = 5; t = keys[6].time; }
        ta = keys[seg].time; tb = keys[seg + 1].time;
    }
    dt = t - ta;
    dn = tb - ta;
    for (i = 0; i < CITYTIME_KEY_FLOATS; i++) {
        float a = keys[seg].value[i], b = keys[seg + 1].value[i];
        float v = b - a;
        v = v * (float)dt;
        v = v / (float)dn;
        out->value[i] = v + a;
    }
    {
        uint32_t ca = keys[seg].rgb, cb = keys[seg + 1].rgb;
        int32_t r0 = (int32_t)((ca >> 16) & 0xff), r1 = (int32_t)((cb >> 16) & 0xff);
        int32_t g0 = (int32_t)((ca >> 8) & 0xff), g1 = (int32_t)((cb >> 8) & 0xff);
        int32_t b0 = (int32_t)(ca & 0xff), b1 = (int32_t)(cb & 0xff);
        int32_t r = r0 + ((r1 - r0) * dt) / dn;
        int32_t g = g0 + ((g1 - g0) * dt) / dn;
        int32_t b = b0 + ((b1 - b0) * dt) / dn;
        out->rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    out->extra = extra;
    return 1;
}

int citytimeSkyPhase(const int32_t keyTimes[CITYTIME_KEYS], int32_t h, int32_t m, int32_t s)
{
    int phase = 0;
    if (citytimeIsDawnPhase(keyTimes, h, m, s)) phase = 1;     /* 0x8c076aba */
    if (citytimeIsDayPhase(keyTimes, h, m, s)) phase = 2;
    if (citytimeIsDuskPhase(keyTimes, h, m, s)) phase = 3;
    if (citytimeIsNight(keyTimes, h, m, s)) phase = 4;         /* 0x8c0461ec */
    return phase;
}

static int32_t citytimeRandBit(int32_t r)
{
    return r >= 0 ? (r & 1) : -((-r) & 1);
}

int citytimeSkyVariant(int32_t setting34, int32_t setting38, int32_t (*nextRand)(void))
{
    if (setting34 == 0) {
        if (setting38 != 0) return citytimeRandBit(nextRand()) + 1;  /* 0x8c076a52 */
        return nextRand() % 3;                                     /* 0x8c076a6c, 0x8c02fb40 */
    }
    if (setting34 >= 3) return 2;                              /* 0x8c076ab4 */
    return citytimeRandBit(nextRand()) + 1;
}

void citytimeSkyName(int32_t city, int32_t phase, int32_t variant, char out[8])
{
    out[0] = 'S'; out[1] = 'k'; out[2] = 'y';
    out[3] = (char)('1' + city); out[4] = (char)('0' + phase); out[5] = (char)('1' + variant);
    out[6] = 0; out[7] = 0;
}

static int32_t skyRain, skyFog, skyHomeGmt;

void citytimeSetHomeGmt(int32_t homeGmt) { skyHomeGmt = homeGmt; }

int32_t citytimeHomeGmt(void) { return skyHomeGmt; }

void citytimeSkyWeather(int32_t rain, int32_t fog)
{
    skyRain = rain;
    skyFog = fog;
}

int citytimeSkyChoice(const CityDate *sys, unsigned bank, int32_t (*nextRand)(void), char out[8])
{
    static const int32_t cityIndex[] = {-1, 1, 0, 2};   /* bank 1 London, 2 San Francisco, 3 Tokyo */
    int32_t gmt;
    int phase = citytimeAudioRacePhase(sys, bank, skyHomeGmt, &gmt);
    if (phase <= 0) return phase;
    citytimeSkyName(cityIndex[bank], phase, citytimeSkyVariant(skyRain, skyFog, nextRand), out);
    return phase;
}
