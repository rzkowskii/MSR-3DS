#include "saves_bonus.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Transient result flags written by the routines below (offset = RAM - 0x8c186044). */
enum {
    OFF_CIRCUIT_GAINED = 0x1FC,   /* 0x8c186240, 0x8c0c3970 route reward */
    OFF_BONUS_CAR_EARNED = 0x244, /* 0x8c186288 */
    OFF_BONUS_CAR = 0x248,        /* 0x8c18628c */
    OFF_BONUS_TRIED = 0x24C,      /* 0x8c186290 */
    OFF_BONUS_EARNED = 0x250,     /* 0x8c186294 */
    OFF_GARAGE_GAINED = 0x254,    /* 0x8c186298 */
    OFF_CHEAT_GAINED = 0x258,     /* 0x8c18629c */
    OFF_GARAGE_SLOTS = 0x3E4,     /* 0x8c186428 */
    OFF_CURRENT_RACE_IN_CHAPTER = 0x5D0  /* +8*chapter */
};

/* ------------------------------------------------------------------ INI */

void savesExtrasInit(SavesExtras *x)
{
    if (!x) return;
    memset(x, 0, sizeof *x);
    x->initialJokers = 3;   /* 0x8c01443e (E23); EXTRAS.INI overrides to 0 */
    x->maxJokers = 5;
    x->jokersEvery = 500.0f;
}

static void trim(const char **b, const char **e)
{
    while (*b < *e && isspace((unsigned char)**b)) (*b)++;
    while (*e > *b && isspace((unsigned char)(*e)[-1])) (*e)--;
}

static bool keyIs(const char *b, const char *e, const char *lit)
{
    size_t n = strlen(lit);
    return (size_t)(e - b) == n && !memcmp(b, lit, n);
}

static void copyText(char *dst, const char *b, const char *e)
{
    size_t n = (size_t)(e - b);
    if (n >= SAVES_BONUS_TEXT) n = SAVES_BONUS_TEXT - 1;
    memcpy(dst, b, n);
    dst[n] = 0;
}

bool savesExtrasAddIni(SavesExtras *x, const char *text, size_t len, SavesCarResolver car, void *user)
{
    if (!x || !text) return false;
    enum { NONE, BONUS, OPEN, VARS, OTHER } sec = NONE;
    SavesBonus *b = NULL;
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *bb = p, *e = nl ? nl : end;
        p = nl ? nl + 1 : end;
        const char *semi = memchr(bb, ';', (size_t)(e - bb));
        if (semi) e = semi;
        trim(&bb, &e);
        if (bb == e) continue;
        if (*bb == '[' && e[-1] == ']') {
            const char *nb = bb + 1, *ne = e - 1;
            trim(&nb, &ne);
            b = NULL;
            if (keyIs(nb, ne, "BONUS")) {
                sec = BONUS;
                /* 0x8c016708: count++, +2 = -1; more than 50 is an error */
                if (x->bonusCount >= SAVES_BONUSES) { x->bonusOverflow = true; sec = OTHER; continue; }
                b = &x->bonus[x->bonusCount++];
                memset(b, 0, sizeof *b);
                b->car = -1;
            } else if (keyIs(nb, ne, "OPEN CIRCUITS")) sec = OPEN;
            else if (keyIs(nb, ne, "GAME VARS")) sec = VARS;
            else sec = OTHER;
            continue;
        }
        const char *eq = memchr(bb, '=', (size_t)(e - bb));
        if (!eq) continue;
        const char *kb = bb, *ke = eq, *vb = eq + 1, *ve = e;
        trim(&kb, &ke);
        trim(&vb, &ve);
        while (vb < ve && *vb == '"') vb++;
        while (ve > vb && ve[-1] == '"') ve--;
        char val[64];
        size_t vn = (size_t)(ve - vb) < sizeof val - 1 ? (size_t)(ve - vb) : sizeof val - 1;
        memcpy(val, vb, vn);
        val[vn] = 0;
        if (sec == BONUS && b) {
            if (keyIs(kb, ke, "Name")) copyText(b->name, vb, ve);
            else if (keyIs(kb, ke, "Reward")) copyText(b->reward, vb, ve);
            else if (keyIs(kb, ke, "Chapter")) b->chapter1 = (int8_t)atoi(val);
            else if (keyIs(kb, ke, "Race")) b->race1 = (uint8_t)atoi(val);
            else if (keyIs(kb, ke, "Kudos")) b->kudos = (float)strtod(val, NULL);
            else if (keyIs(kb, ke, "Restrict")) {
                int idx = car ? car(user, val) : -2;
                if (idx != -2) b->car = (int8_t)idx;
                else {
                    int start = 0, stop = 0;
                    /* 0x8c0179c2: sscanf(value, "%d-%d", &start, &end); +1 = start/10, +0 = end/10 */
                    if (sscanf(val, "%d-%d", &start, &stop) == 2) {
                        b->timeStart10 = (uint8_t)(start / 10);
                        b->timeEnd10 = (uint8_t)(stop / 10);
                    }
                }
            }
        } else if (sec == OPEN && keyIs(kb, ke, "Circuit")) {
            /* 0x8c0179ea: store, count++, error once count > 9 (the store is unchecked) */
            if (x->openCount < SAVES_OPEN_CIRCUITS) copyText(x->open[x->openCount], vb, ve);
            x->openCount++;
            if (x->openCount > 9) x->openOverflow = true;
            if (x->openCount > SAVES_OPEN_CIRCUITS) x->openCount = SAVES_OPEN_CIRCUITS;
        } else if (sec == VARS) {
            if (keyIs(kb, ke, "JokersEvery")) x->jokersEvery = (float)strtod(val, NULL);
            else if (keyIs(kb, ke, "InitialJokers")) x->initialJokers = atoi(val);
            else if (keyIs(kb, ke, "MaxJokers")) x->maxJokers = atoi(val);
        }
    }
    return true;
}

void savesProfileApplyJokerDefaults(SavesProfile *p, const SavesExtras *x)
{
    if (!p || !x) return;
    savesSetI32(p, SAVES_OFF_JOKERS, x->initialJokers);
    savesSetF32(p, SAVES_OFF_NEXT_JOKER, x->jokersEvery);
}

/* ---------------------------------------------------------------- OPEN CIRCUITS */

static uint8_t *raceFlag(SavesProfile *p, int race)
{
    if (!p || race < 0 || race >= SAVES_RACES) return NULL;
    return p->data + SAVES_OFF_RACES + 16u * (size_t)race;
}

static bool same(const char *a, const char *b) { return a && b && !strcmp(a, b); }

bool savesOpenCircuit(SavesProfile *p, int race)
{
    uint8_t *flags = raceFlag(p, race);
    if (!flags || *flags) return false;
    *flags = 1;
    return true;
}

void savesOpenCircuits(SavesProfile *p, const SavesOpenContext *c)
{
    if (!p || !c || !c->extras) return;
    const SavesExtras *x = c->extras;
    for (int i = 0; i < x->openCount; i++) {
        if (!c->multiplayer) {
            if (i > 3) continue;
            for (int j = 0, race = c->raceFirst; j < c->raceCount; j++, race++) {
                const char *name = race >= 0 && race < c->raceCircuitCount ? c->raceCircuit[race] : NULL;
                if (same(x->open[i], name)) savesOpenCircuit(p, race);
            }
        } else {
            for (int r = 0; r < c->routeCount; r++)
                if (same(x->open[i], c->routeNames[r]) && c->mpRouteOpen) c->mpRouteOpen[r] = 1;
        }
    }
}

/* ---------------------------------------------------------------- BONUS */

int savesBonusFind(const SavesExtras *x, int chapter, int race)
{
    if (!x) return -1;
    for (int i = 0; i < x->bonusCount; i++)
        if ((int)x->bonus[i].chapter1 == chapter + 1 && (unsigned)x->bonus[i].race1 == (unsigned)(race + 1))
            return i;
    return -1;
}

unsigned savesBonusConditionFor(const SavesBonus *b, int32_t ident, float hour)
{
    volatile float start = (float)b->timeStart10 / 10.0f;   /* fr14 */
    volatile float stop = (float)b->timeEnd10 / 10.0f;      /* fr15 */
    unsigned bits = 0;
    if (b->car == -1 || (int32_t)b->car == ident) bits = 1;
    if ((b->timeEnd10 | b->timeStart10) == 0) return bits | 2;
    float t = hour, s = start, f = stop;
    if (f > s) { if (t > s && !(t > f)) bits |= 2; }       /* 0x8c013be8..0x8c013bf6 */
    else if (t > s || !(t > f)) bits |= 2;                /* 0x8c013bf8..0x8c013c02 */
    return bits;
}

unsigned savesBonusCondition(const SavesExtras *x, int index, const SavesProfile *p, float hour)
{
    if (!x || !p || index < 0 || index >= x->bonusCount) return 0;
    int32_t slot = savesGetI32(p, SAVES_OFF_CURRENT_SLOT);
    int32_t ident = -1;
    if (slot != -1) ident = savesGetI32(p, SAVES_OFF_GARAGE + 0x40u * (size_t)slot + 4);
    return savesBonusConditionFor(&x->bonus[index], ident, hour);
}

void savesOpenTimeAttack(SavesProfile *p, const uint8_t *raceMode, const char *const *raceCircuit,
                         int raceCount, const char *const *circuits, int circuitCount)
{
    if (!p || !raceMode || !raceCircuit || !circuits) return;
    for (int c = 0; c < circuitCount; c++) {
        for (int race = 0; race < raceCount && race < SAVES_RACES; race++) {
            if (raceMode[race] != 2 || !same(raceCircuit[race], circuits[c])) continue;
            uint8_t *flags = raceFlag(p, race);
            if ((*flags & 0x80) || !*flags) *flags = (uint8_t)((*flags | 1) & 0x7f);
            break;
        }
    }
}

int savesCheatUnlock(SavesProfile *p, const char *const *cheatName, int cheatCount, const char *name)
{
    if (!p || !cheatName) return -1;
    for (int i = 0; i < cheatCount; i++) {
        if (!same(cheatName[i], name)) continue;
        if (SAVES_OFF_CHEATS_ON + (size_t)i < SAVES_DATA_SIZE) p->data[SAVES_OFF_CHEATS_ON + (size_t)i] = 1;
        return i;
    }
    return -1;
}

int savesBonusRaceStart(SavesProfile *p, const SavesExtras *x)
{
    if (!p || !x) return -1;
    int32_t ch = savesGetI32(p, SAVES_OFF_CURRENT_CHAPTER);
    if (ch < 0 || ch >= SAVES_CHAPTERS) return -1;
    int i = savesBonusFind(x, ch, savesGetI32(p, OFF_CURRENT_RACE_IN_CHAPTER + 8u * (size_t)ch));
    if (i < 0) return -1;
    size_t so = SAVES_OFF_BONUS_STATE + 4u * (size_t)i;
    uint32_t st = savesGetU32(p, so);
    if (st & 8) return -1;
    savesSetU32(p, so, (st | 1) & 0xfb);
    return i;
}

float savesLocalHour(int hour, int minute, int second, bool haveZone, int cityGmt, int homeGmt)
{
    volatile float h = (float)hour;
    if (haveZone) h = h + (float)(cityGmt - homeGmt);   /* 0x8c07d6ce..0x8c07d6e8 */
    if (!(24.0f > h)) h = h - 24.0f;                    /* one wrap each way, as the original */
    if (0.0f > h) h = h + 24.0f;
    volatile float m = (float)minute / 100.0f;
    volatile float s = (float)second / 10000.0f;
    volatile float frac = m + s;
    volatile float t = frac + h;
    return t;
}

static int groupByName(const SavesBonusRewardContext *c, const char *name)
{
    /* 0x8c013e48: index of the matching group name, 0 when none */
    int g = 0;
    for (; g < c->groupCount; g++) if (same(name, c->groupName[g])) break;
    return g == c->groupCount ? 0 : g;
}

SavesRewardKind savesBonusGrant(SavesProfile *p, const SavesBonusRewardContext *c, const SavesBonus *b)
{
    if (!p || !c || !b) return SAVES_REWARD_NONE;
    const char *r = b->reward;
    for (int i = 0; i < c->carCount; i++) {
        if (!same(r, c->carAltName[i])) continue;
        int g = groupByName(c, c->carGroup[i]);
        size_t o = SAVES_OFF_GROUP_FLAGS + 4u * (size_t)g;
        savesSetU32(p, o, savesGetU32(p, o) | 1);
        savesSetI32(p, OFF_BONUS_CAR, c->groupFirstCar ? c->groupFirstCar[g] : 0);
        savesSetI32(p, OFF_BONUS_CAR_EARNED, 1);
        return SAVES_REWARD_CAR;
    }
    if (same(r, "JOKERS")) {
        savesSetI32(p, SAVES_OFF_JOKER_GAINED, 1);
        savesSetI32(p, SAVES_OFF_JOKERS, savesGetI32(p, SAVES_OFF_JOKERS) + 3);
        savesSetI32(p, SAVES_OFF_JOKERS_GAINED, savesGetI32(p, SAVES_OFF_JOKERS_GAINED) + 3);
        return SAVES_REWARD_JOKERS;
    }
    if (same(r, "GARAGE_SLOT")) {
        int32_t n = savesGetI32(p, OFF_GARAGE_SLOTS);
        if (n < 6) {
            savesSetI32(p, OFF_GARAGE_SLOTS, n + 1);
            savesSetI32(p, OFF_GARAGE_GAINED, 1);
        }
        return SAVES_REWARD_GARAGE;
    }
    if (savesCheatUnlock(p, c->cheatName, c->cheatCount, r) >= 0) {
        savesSetI32(p, OFF_CHEAT_GAINED, 1);
        return SAVES_REWARD_CHEAT;
    }
    for (int i = 0; i < c->routeCount; i++) {
        if (!same(r, c->routeNames[i])) continue;
        savesSetI32(p, OFF_CIRCUIT_GAINED, 1);
        uint8_t *f = raceFlag(p, c->raceFirst + i);
        if (f) *f |= 1;
        return SAVES_REWARD_CIRCUIT;
    }
    return SAVES_REWARD_NONE;
}

int savesBonusEvaluate(SavesProfile *p, const SavesExtras *x, const SavesBonusRewardContext *c,
                       float raceScore, float hour, SavesRewardKind *granted)
{
    if (granted) *granted = SAVES_REWARD_NONE;
    if (!p || !x || savesGetI32(p, SAVES_OFF_CURRENT_MODE) != 8) return -1;
    int32_t ch = savesGetI32(p, SAVES_OFF_CURRENT_CHAPTER);
    int32_t race = savesGetI32(p, OFF_CURRENT_RACE_IN_CHAPTER + 8u * (size_t)ch);
    int i = savesBonusFind(x, ch, race);
    if (i < 0) return -1;   /* 0x8c013afe(-1) == 0 */
    if ((savesBonusCondition(x, i, p, hour) & 3) != 3) return -1;
    size_t so = SAVES_OFF_BONUS_STATE + 4u * (size_t)i;
    uint32_t st = savesGetU32(p, so);
    if (!(st & 1)) return -1;
    st &= 0xfe;
    savesSetU32(p, so, st);
    if (st & 8) return -1;
    savesSetI32(p, OFF_BONUS_TRIED, 1);
    if (x->bonus[i].kudos > raceScore) return i;
    savesSetU32(p, so, st | 8);
    savesSetI32(p, OFF_BONUS_EARNED, 1);
    savesSetI32(p, SAVES_OFF_BONUSES_EARNED, savesGetI32(p, SAVES_OFF_BONUSES_EARNED) + 1);
    SavesRewardKind k = savesBonusGrant(p, c, &x->bonus[i]);
    if (granted) *granted = k;
    return i;
}

/* ---------------------------------------------------------------- frontend pack */

static const char *packVar(const MenusPack *pack, const char *key)
{
    for (int i = 0; i < pack->varCount; i++)
        if (!strcmp(pack->vars[i].key, key)) return pack->vars[i].value;
    return NULL;
}

bool savesExtrasFromPack(SavesExtras *x, const MenusPack *pack)
{
    savesExtrasInit(x);
    if (!x || !pack) return false;
    const char *v;
    if ((v = packVar(pack, "InitialJokers"))) x->initialJokers = atoi(v);
    if ((v = packVar(pack, "MaxJokers"))) x->maxJokers = atoi(v);
    if ((v = packVar(pack, "JokersEvery"))) x->jokersEvery = (float)strtod(v, NULL);
    for (int i = 0; i < pack->bonusCount && i < SAVES_BONUSES; i++) {
        const MenusBonus *in = &pack->bonuses[i];
        SavesBonus *b = &x->bonus[x->bonusCount++];
        b->chapter1 = (int8_t)in->chapter1;
        b->race1 = (uint8_t)in->race1;
        b->kudos = in->kudos;
        b->car = (int8_t)in->car;
        b->timeStart10 = (uint8_t)in->timeStart10;
        b->timeEnd10 = (uint8_t)in->timeEnd10;
        copyText(b->reward, in->reward, in->reward + strlen(in->reward));
        copyText(b->name, in->name, in->name + strlen(in->name));
    }
    for (int i = 0; i < pack->openCount && i < SAVES_OPEN_CIRCUITS; i++) {
        const char *name = pack->openCircuits[i];
        copyText(x->open[x->openCount++], name, name + strlen(name));
    }
    return pack->bonusCount > 0 || pack->openCount > 0;
}

bool savesPackContexts(SavesPackTables *t, const MenusPack *pack, const SavesExtras *x,
                       SavesOpenContext *open, SavesBonusRewardContext *reward)
{
    if (!t || !pack || !x) return false;
    memset(t, 0, sizeof *t);
    int first = pack->eventCount, routes = pack->routeCount;
    for (int i = 0; i < routes; i++) {
        t->routeNames[i] = pack->routes[i].circuit;
        if (pack->routes[i].race >= 0 && pack->routes[i].race < SAVES_RACES) {
            t->raceCircuit[pack->routes[i].race] = pack->routes[i].circuit;
            t->raceMode[pack->routes[i].race] = 2;   /* the appended Time Attack races */
        }
    }
    /* [TIMEATTACK] sections among the catalog races (static mode 2). */
    for (int i = 0; i < pack->eventCount && i < SAVES_RACES; i++) {
        if (pack->events[i].mode != 2 || !pack->events[i].circuitCount) continue;
        t->raceCircuit[i] = pack->events[i].circuits[0];
        t->raceMode[i] = 2;
    }
    bool styles = pack->carCount > 0;
    for (int g = 0; g < pack->carGroupCount; g++) {
        const MenusCarGroup *group = &pack->carGroups[g];
        t->groupName[g] = group->name;
        t->groupFirstCar[g] = group->firstCar;
        for (int j = 0; j < group->carCount; j++) t->carGroup[group->firstCar + j] = group->name;
    }
    for (int i = 0; i < pack->carCount; i++) {
        t->carStyle[i] = pack->cars[i].style;
        if (!pack->cars[i].style) styles = false;
    }
    for (int i = 0; i < pack->cheatCount; i++) t->cheatName[i] = pack->cheats[i];
    if (open)
        *open = (SavesOpenContext){.extras = x, .multiplayer = false, .raceFirst = first, .raceCount = routes,
            .raceCircuit = t->raceCircuit, .raceCircuitCount = SAVES_RACES,
            .routeNames = t->routeNames, .routeCount = routes};
    if (reward)
        *reward = (SavesBonusRewardContext){.carAltName = t->carStyle, .carGroup = t->carGroup,
            .carCount = pack->carCount, .groupName = t->groupName, .groupFirstCar = t->groupFirstCar,
            .groupCount = pack->carGroupCount, .cheatName = t->cheatName, .cheatCount = pack->cheatCount,
            .routeNames = t->routeNames, .routeCount = routes, .raceFirst = first};
    return routes > 0 && styles && pack->cheatCount > 0;
}

bool savesPackCircuitGmt(const MenusPack *pack, const char *circuit, int *gmt)
{
    if (!pack || !circuit || !gmt) return false;
    for (int i = 0; i < pack->routeCount; i++) {
        if (!pack->routes[i].hasGmt || strcmp(pack->routes[i].circuit, circuit)) continue;
        *gmt = pack->routes[i].gmt;
        return true;
    }
    return false;
}

bool savesPackHomeGmt(const MenusPack *pack, int *gmt)
{
    const char *v = pack && gmt ? packVar(pack, "HomeTimeZone") : NULL;
    if (!v) return false;
    *gmt = atoi(v);
    return true;
}

/* ---------------------------------------------------------------- records */

bool savesRecordReplace(SavesProfile *p, int race, uint8_t mode, SavesRaceScoreFn score, void *user)
{
    if (!p || race < 0 || race >= SAVES_RACES || mode == 2 || mode == 8) return false;
    uint8_t *cur = p->data + SAVES_OFF_RACES + 16u * (size_t)race;
    uint8_t *best = p->data + SAVES_OFF_BEST_RECORDS + 16u * (size_t)race;
    float now = score ? score(user, race, cur) : 0.0f;
    float old = score ? score(user, race, best) : 0.0f;
    if ((best[0] & 2) && old > now) return false;
    savesSetI32(p, SAVES_OFF_RECORD_SET, 1);
    memcpy(best, cur, 16);
    memcpy(p->data + SAVES_OFF_DRIVER_NAMES + 12u * (size_t)race, p->data + SAVES_OFF_NICKNAME, 12);
    int32_t slot = savesGetI32(p, SAVES_OFF_MP_SLOT);
    if ((uint32_t)best[1] == ((uint32_t)slot | 0x80u) && slot >= 0 && slot < SAVES_GARAGE_SLOTS)
        best[1] = p->data[SAVES_OFF_GARAGE + 0x40u * (size_t)slot + 4];
    return true;
}

static void kudosRecord(SavesProfile *p, size_t off, float now)
{
    float old = savesGetF32(p, off);
    if (old != 0.0f && old > now) return;
    savesSetF32(p, off, now);
    memcpy(p->data + off + 4, p->data + SAVES_OFF_NICKNAME, 12);
}

void savesChapterRecords(SavesProfile *p, int chapterCount, SavesChapterScoreFn score, void *user,
                         float kudosTotal)
{
    if (!p) return;
    for (int i = 0; i < chapterCount && i < SAVES_CHAPTERS; i++)
        kudosRecord(p, SAVES_OFF_CHAPTER_RECORDS + 16u * (size_t)i, score ? score(user, i) : 0.0f);
    kudosRecord(p, SAVES_OFF_KUDOS_RECORD, kudosTotal);
}

/* ---------------------------------------------------------------- garage discard & Jokers */

static bool discardCountedMode(uint8_t mode)
{
    return mode == 0 || mode == 1 || mode == 3 || mode == 5 || mode == 6;
}

float savesGarageSlotKudos(const SavesProfile *p, int slot, int raceCount,
                           const uint8_t *raceMode, SavesRaceScoreFn score, void *user)
{
    if (!p || slot < 0 || slot >= SAVES_GARAGE_SLOTS || !raceMode || !score) return 0.0f;
    const uint8_t tag = (uint8_t)(0x80u | (unsigned)slot);
    int n = raceCount < SAVES_RACES ? raceCount : SAVES_RACES;
    volatile float sum = 0.0f;
    for (int i = 0; i < n; i++) {
        if (!discardCountedMode(raceMode[i])) continue;
        const uint8_t *rec = p->data + SAVES_OFF_RACES + 16u * (size_t)i;
        if (rec[1] == tag) sum = sum + score(user, i, rec);
    }
    return sum;
}

float savesGarageDiscardLoss(const SavesProfile *p, int slot, float carScale, int raceCount,
                             const uint8_t *raceMode, SavesRaceScoreFn score, void *user)
{
    SavesGarageSlot g;
    if (!savesGarageGet(p, slot, &g) || !g.used) return 0.0f;
    float k = savesGarageSlotKudos(p, slot, raceCount, raceMode, score, user);
    if (!(k > 0.0f)) return 0.0f;
    volatile float rate = 0.05f * carScale;   /* 0x8c112ba8 = 0.05f (E22) */
    volatile float loss = k * rate;
    return loss;
}

bool savesGarageDiscard(SavesProfile *p, int slot, float carScale, int raceCount,
                        const uint8_t *raceMode, SavesRaceScoreFn score, void *user,
                        float *lossOut)
{
    if (lossOut) *lossOut = 0.0f;
    SavesGarageSlot g;
    if (!savesGarageGet(p, slot, &g) || !g.used) return false;
    float k = savesGarageSlotKudos(p, slot, raceCount, raceMode, score, user);
    float loss = 0.0f;
    if (k > 0.0f) {
        volatile float rate = 0.05f * carScale;
        volatile float prod = k * rate;
        loss = prod;
    }
    savesSetF32(p, SAVES_OFF_KUDOS_DISCARDED, savesKudosDiscarded(p) + loss);
    const uint8_t tag = (uint8_t)(0x80u | (unsigned)slot);
    const uint8_t carByte = (uint8_t)g.carIdent;
    int n = raceCount < SAVES_RACES ? raceCount : SAVES_RACES;
    for (int i = 0; i < n; i++) {
        uint8_t *cur = p->data + SAVES_OFF_RACES + 16u * (size_t)i;
        if (cur[1] == tag) cur[1] = carByte;
        uint8_t *best = p->data + SAVES_OFF_BEST_RECORDS + 16u * (size_t)i;
        if (best[1] == tag) best[1] = carByte;
    }
    for (int i = SAVES_PAST_CARS - 1; i > 0; i--) {
        SavesPastCar prev;
        if (savesPastCarGet(p, i - 1, &prev)) savesPastCarSet(p, i, &prev);
    }
    SavesPastCar entry = {.carIdent = (int8_t)g.carIdent, .kudosGained = k, .odometerM = g.odometerM};
    memcpy(entry.registration, g.registration, sizeof entry.registration);
    savesPastCarSet(p, 0, &entry);
    savesSetI32(p, SAVES_OFF_CURRENT_SLOT, -1);
    savesSetI32(p, SAVES_OFF_GARAGE + 0x40u * (size_t)slot, 0);   /* 0x8c0558a8: clear used only */
    if (lossOut) *lossOut = loss;
    return true;
}

bool savesCarIsCheat(const char *style)
{
    return style && !strncmp(style, "CHEAT", 5);
}

bool savesJokerConsume(SavesProfile *p, int race, int roundIndex, bool armed, bool isRestart)
{
    uint8_t *flags = raceFlag(p, race);
    if (!flags) return false;
    if (roundIndex == 0) *flags &= (uint8_t)~0x10u;
    if (armed) {
        if (!isRestart) {
            int32_t j = savesJokers(p);
            if (j <= 0) return false;
            savesSetI32(p, SAVES_OFF_JOKERS, j - 1);
            savesSetI32(p, SAVES_OFF_JOKERS_PLAYED, savesGetI32(p, SAVES_OFF_JOKERS_PLAYED) + 1);
        }
        *flags |= 0x10u;
        return true;
    }
    return (*flags & 0x10u) != 0;
}
