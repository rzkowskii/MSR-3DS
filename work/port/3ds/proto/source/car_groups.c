/* CARS.INI car list, style groups, CAR CHALLENGE map and model file names. See car_groups.h for the original
 * addresses this mirrors. Clean-room: no retail data in this file. */
#include "car_groups.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copyTrim(char *dst, const char *s, const char *e)
{
    while (s < e && isspace((unsigned char)*s)) s++;
    while (e > s && isspace((unsigned char)e[-1])) e--;
    size_t n = (size_t)(e - s);
    if (n >= CAR_STR) n = CAR_STR - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

static uint8_t byteInt(const char *v)
{
    /* sscanf("%d") then a byte store: optional sign and digits, wrapped to 8 bits */
    return (uint8_t)strtol(v, NULL, 10);
}

/* 0x8c016304 */
static void buildGroups(CarList *l)
{
    l->groupCount = 0;
    l->outOfOrder = 0;
    for (int i = 0; i < l->carCount; i++) {
        int g = 0;
        for (; g < l->groupCount; g++) {
            if (strcmp(l->cars[i].group, l->cars[l->groups[g].groupCar].group) == 0) {
                if (g != l->groupCount - 1) l->outOfOrder++;
                l->groups[g].carCount++;
                break;
            }
        }
        if (g == l->groupCount && g < CAR_GROUP_MAX) {
            const char *style = l->cars[i].style;
            int n;
            l->groups[g].groupCar = i;
            l->groups[g].firstCar = i;
            l->groups[g].carCount = 1;
            if (strncmp(style, "CHAPTER_", 8) == 0) {
                n = 0;
                sscanf(style, "CHAPTER_%d", &n);
                n -= 1;
            } else if (strncmp(style, "FREE_", 5) == 0) {
                n = -1;
            } else {
                n = -2;
            }
            l->groups[g].chapter = (int8_t)n;
            l->groupCount++;
        }
    }
}

bool carListParse(CarList *l, const char *text, size_t len)
{
    memset(l, 0, sizeof *l);
    const char *p = text, *end = text + len;
    CarEntry *cur = NULL;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        if (!eol) eol = end;
        const char *le = eol;
        const char *semi = memchr(p, ';', (size_t)(le - p));
        if (semi) le = semi;
        while (le > p && isspace((unsigned char)le[-1])) le--;
        const char *s = p;
        while (s < le && isspace((unsigned char)*s)) s++;
        if (s < le) {
            if (*s == '[') {
                if (le[-1] != ']') return false;
                char sec[CAR_STR];
                copyTrim(sec, s + 1, le - 1);
                cur = NULL;
                if (strcmp(sec, "CAR") == 0) {
                    if (l->carCount >= CAR_LIST_MAX) return false;
                    cur = &l->cars[l->carCount++];
                }
            } else {
                const char *eq = memchr(s, '=', (size_t)(le - s));
                if (!eq) return false;
                if (cur) {
                    char key[CAR_STR], val[CAR_STR];
                    copyTrim(key, s, eq);
                    copyTrim(val, eq + 1, le);
                    if (!strcmp(key, "Model")) strcpy(cur->model, val);
                    else if (!strcmp(key, "Name")) strcpy(cur->name, val);
                    else if (!strcmp(key, "Ident")) strcpy(cur->ident, val);
                    else if (!strcmp(key, "Style")) strcpy(cur->style, val);
                    else if (!strcmp(key, "Group")) strcpy(cur->group, val);
                    else if (!strcmp(key, "Topless")) cur->topless = byteInt(val);
                    else if (!strcmp(key, "Hard")) cur->hard = byteInt(val);
                    else if (!strcmp(key, "Soft")) cur->soft = byteInt(val);
                    else if (!strcmp(key, "RegPlate")) { size_t n = strlen(val); if (n >= sizeof cur->regPlate) n = sizeof cur->regPlate - 1; memcpy(cur->regPlate, val, n); cur->regPlate[n] = 0; }
                    else if (!strcmp(key, "Colour")) {
                        /* a name waits in the next free slot until its ColourWords line counts it */
                        if (cur->colourCount < CAR_COLOURS_MAX) strcpy(cur->colours[cur->colourCount].name, val);
                    } else if (!strcmp(key, "ColourWords")) {
                        unsigned long w0, w1;
                        char *e1, *e2;
                        w0 = strtoul(val, &e1, 16);
                        w1 = strtoul(e1, &e2, 16);
                        if (e1 != val && e2 != e1 && cur->colourCount < CAR_COLOURS_MAX && cur->colours[cur->colourCount].name[0]) {
                            cur->colours[cur->colourCount].c0 = (uint32_t)w0;
                            cur->colours[cur->colourCount].c1 = (uint32_t)w1;
                            cur->colourCount++;
                        }
                    }
                }
            }
        }
        p = eol + (eol < end);
    }
    buildGroups(l);
    return true;
}

/* 0x8c013e98: first matching record wins */
int carChallengeIndex(const CarList *l, int car, const char *const *challengeCars, int challengeCount)
{
    if (car < 0 || car >= l->carCount) return -1;
    for (int i = 0; i < challengeCount; i++)
        if (strcmp(challengeCars[i], l->cars[car].ident) == 0) return i;
    return -1;
}

/* 0x8c035ae8, 0x8c035b90..0x8c035c8a */
const char *carRoofVariant(const CarEntry *c, int lod, int preference)
{
    if (lod) {
        if (c->hard) return "hrd";
        if (c->soft) return "sft";
        if (c->topless) return "nrm";
        return NULL;
    }
    if (preference == 0 && c->topless) return "nrm";
    if (preference == 2 && c->soft) return "sft";
    if (preference == 1 && c->hard) return "hrd";
    if (c->topless) return "nrm";
    if (c->soft) return "sft";
    if (c->hard) return "hrd";
    return NULL;
}

bool carModelFile(const CarEntry *c, int lod, int preference, char *out, size_t cap)
{
    const char *roof = carRoofVariant(c, lod, preference);
    if (!roof) return false;
    int n = snprintf(out, cap, "%s.%s_%s", c->model, roof, lod ? "cth" : "fec");
    if (n < 0 || (size_t)n >= cap) return false;
    for (char *q = out; *q; q++) *q = (char)toupper((unsigned char)*q);
    return true;
}
