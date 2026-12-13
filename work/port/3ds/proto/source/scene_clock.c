#include "scene_clock.h"

#include <string.h>

static const struct {
    const char *name;
    int gmt;
    int city;
} areas[] = {
    {"FISHERMANS", -8, 0}, {"FINANCIAL", -8, 0}, {"PACIFIC", -8, 0},
    {"STJAMES", 0, 1}, {"TRAFALGAR", 0, 1}, {"WESTMINSTER", 0, 1},
    {"ASAKUSA", 9, 2}, {"SHINJUKU", 9, 2}, {"SHIBUYA", 9, 2},
};

/* The three LOCATIONS.INI records share these seasonal values.
 * See lanes/2.4/tools/citytime_oracle.py and its retained results. */
static const CityDaylightRecord daylight = {
    .dayA = 172, .dawnA = 4.00f, .duskA = 22.30f,
    .dayB = 355, .dawnB = 8.00f, .duskB = 16.00f,
};

static bool validRtc(const CityDate *rtc)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!rtc || rtc->year < 1 || rtc->year > 9999 || rtc->month < 1 || rtc->month > 12 ||
        rtc->hour < 0 || rtc->hour > 23 || rtc->minute < 0 || rtc->minute > 59 ||
        rtc->second < 0 || rtc->second > 59) return false;
    int monthDays = days[rtc->month - 1];
    if (rtc->month == 2 && rtc->year % 4 == 0 && (rtc->year % 100 != 0 || rtc->year % 400 == 0))
        ++monthDays;
    return rtc->day >= 1 && rtc->day <= monthDays;
}

static int sceneArea(const char *circuit)
{
    if (!circuit) return -1;
    const char *suffix = strchr(circuit, ' ');
    if (!suffix || strlen(suffix) != 3 || suffix[1] < '0' || suffix[1] > '9' ||
        suffix[2] < '0' || suffix[2] > '9') return -1;
    size_t areaLength = (size_t)(suffix - circuit);
    for (unsigned i = 0; i < sizeof areas / sizeof areas[0]; ++i) {
        if (strlen(areas[i].name) == areaLength && !memcmp(circuit, areas[i].name, areaLength))
            return (int)i;
    }
    return -1;
}

bool sceneClockSelect(const char *circuit, const CityDate *rtc, int homeGmt, ScenePhase *phase)
{
    int area = sceneArea(circuit);
    if (area < 0 || !phase || homeGmt < -12 || homeGmt > 14 || !validRtc(rtc)) return false;
    CityDate city;
    int32_t dawn, dusk, keys[CITYTIME_KEYS];
    citytimeCityClock(rtc, areas[area].gmt, homeGmt, 0, 0, 30, &city);
    citytimeDaylight(&daylight, city.month, city.day, &dawn, &dusk, keys);
    int selected = citytimeSkyPhase(keys, city.hour, city.minute, city.second);
    if (selected < SCENE_DAWN || selected > SCENE_NIGHT) return false;
    *phase = (ScenePhase)selected;
    return true;
}

bool sceneSkyName(const char *circuit, ScenePhase phase, unsigned variant, char out[8])
{
    int area = sceneArea(circuit);
    if (area < 0 || !out || phase < SCENE_DAWN || phase > SCENE_NIGHT || variant < 1 || variant > 3)
        return false;
    citytimeSkyName(areas[area].city, phase, (int)variant - 1, out);
    return true;
}
