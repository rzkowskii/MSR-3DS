#include "saves_unlock.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ Pak LZ */

size_t savesUnpak(const uint8_t *in, size_t inLen, uint8_t *out, size_t cap)
{
    if (!in || !out || inLen < 8 || memcmp(in, "Pak\x1b", 4)) return 0;
    size_t size = (size_t)in[4] | (size_t)in[5] << 8 | (size_t)in[6] << 16;
    if (size > cap) return 0;
    size_t pos = 8, n = 0;
    uint32_t flags = 0;
    unsigned nflag = 0, remaining = 0, shift = 0, mask = 0, dist = 0;
    while (n < size) {
        if (remaining == 0 && nflag == 0) {
            if (pos + 4 > inLen) return 0;
            flags = (uint32_t)in[pos] << 24 | (uint32_t)in[pos + 1] << 16 | (uint32_t)in[pos + 2] << 8 | in[pos + 3];
            pos += 4;
            unsigned k = flags & 3;
            shift = 14 - k;
            mask = 0x3fffu >> k;
        }
        if (flags & 0x80000000u) {
            if (remaining == 0) {
                if (pos + 2 > inLen) return 0;
                unsigned w = (unsigned)in[pos] << 8 | in[pos + 1];
                pos += 2;
                remaining = (w >> shift) + 3;
                dist = (w & mask) + 1;
            }
            if (dist > n) return 0;
            out[n] = out[n - dist];
            n++;
            remaining--;
        } else {
            if (pos >= inLen) return 0;
            out[n++] = in[pos++];
        }
        if (remaining == 0) {
            nflag++;
            flags <<= 1;
            if (nflag == 30) nflag = 0;
        }
    }
    return n;
}

/* ------------------------------------------------------------------ INI */

/* Section -> mode table at 0x8c109e48 (race sections only). */
static const struct { const char *name; uint8_t mode; } MODES[] = {
    { "HOTLAP", 0 }, { "TIMED RUN", 1 }, { "TIMEATTACK", 2 }, { "ONE ON ONE", 3 },
    { "HEAD TO HEAD", 4 }, { "STREET RACE", 5 }, { "CHALLENGE", 6 }, { "CHAMPIONSHIP", 7 },
    { "CAR CHALLENGE", 8 }
};

void savesChaptersInit(SavesChapterTable *t)
{
    if (t) memset(t, 0, sizeof *t);
    if (t) for (int i = 0; i < SAVES_MAX_RACES; i++) t->raceChapter[i] = -1;
}

static void trim(const char **b, const char **e)
{
    while (*b < *e && isspace((unsigned char)**b)) (*b)++;
    while (*e > *b && isspace((unsigned char)(*e)[-1])) (*e)--;
}

static bool eqi(const char *b, const char *e, const char *lit)
{
    size_t n = strlen(lit);
    if ((size_t)(e - b) != n) return false;
    for (size_t i = 0; i < n; i++) if (tolower((unsigned char)b[i]) != tolower((unsigned char)lit[i])) return false;
    return true;
}

static float number(const char *b, const char *e)
{
    char tmp[64];
    size_t n = (size_t)(e - b);
    if (n >= sizeof tmp) n = sizeof tmp - 1;
    memcpy(tmp, b, n);
    tmp[n] = 0;
    return (float)strtod(tmp, NULL);
}

static void finishChapter(SavesChapterTable *t, SavesChapter *c, float base)
{
    volatile float cum = base;
    if (t->chapterCount > 1) cum = base + t->chapters[t->chapterCount - 2].cumBase;
    c->cumBase = cum;
}

bool savesChaptersAddIni(SavesChapterTable *t, const char *text, size_t len, bool chapterFile)
{
    if (!t || !text) return false;
    enum { NONE, CHAPTER, OTHER } sec = NONE;
    SavesChapter *ch = NULL;      /* chapter whose races this file adds */
    float base = 0.0f;
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end;
        const char *b = p, *e = le;
        p = nl ? nl + 1 : end;
        const char *semi = memchr(b, ';', (size_t)(e - b));
        if (semi) e = semi;
        trim(&b, &e);
        if (b == e) continue;
        if (*b == '[' && e[-1] == ']' && e - b >= 2) {
            if (sec == CHAPTER) finishChapter(t, ch, base);
            const char *nb = b + 1, *ne = e - 1;
            trim(&nb, &ne);
            if ((size_t)(ne - nb) == 7 && !memcmp(nb, "CHAPTER", 7)) {
                if (t->chapterCount >= SAVES_CHAPTERS) return false;
                ch = &t->chapters[t->chapterCount++];
                memset(ch, 0, sizeof *ch);
                ch->firstRace = t->raceCount;
                base = 0.0f;
                sec = CHAPTER;
                continue;
            }
            sec = OTHER;
            for (size_t m = 0; m < sizeof MODES / sizeof MODES[0]; m++) {
                if ((size_t)(ne - nb) != strlen(MODES[m].name) || memcmp(nb, MODES[m].name, (size_t)(ne - nb))) continue;
                if (t->raceCount >= SAVES_MAX_RACES) return false;
                int r = t->raceCount++;
                t->raceMode[r] = MODES[m].mode;
                t->raceChapter[r] = -1;
                if (chapterFile && ch) {
                    int slot = ch->raceCount++;
                    t->raceChapter[r] = (int8_t)(ch - t->chapters);
                    if (slot < ch->kudosCount) {
                        volatile float th = ch->cumBase + ch->kudos[slot];
                        t->raceThreshold[r] = th;
                        t->raceHasThreshold[r] = true;
                    }
                }
                break;
            }
            continue;
        }
        if (sec != CHAPTER) continue;
        const char *eq = memchr(b, '=', (size_t)(e - b));
        if (!eq) continue;
        const char *kb = b, *ke = eq, *vb = eq + 1, *ve = e;
        trim(&kb, &ke);
        trim(&vb, &ve);
        while (vb < ve && *vb == '"') vb++;
        while (ve > vb && ve[-1] == '"') ve--;
        if (eqi(kb, ke, "aiperformancescale")) ch->aiScale = number(vb, ve);
        else if (eqi(kb, ke, "basekudos")) base = number(vb, ve);
        else if (eqi(kb, ke, "kudos") && ch->kudosCount < (int)(sizeof ch->kudos / sizeof ch->kudos[0]))
            ch->kudos[ch->kudosCount++] = number(vb, ve);
    }
    if (sec == CHAPTER) finishChapter(t, ch, base);
    return true;
}

/* ---------------------------------------------------------------- unlocks */

static uint8_t *raceByte(SavesProfile *p, int race)
{
    if (race < 0 || race >= SAVES_RACES) return NULL;
    return p->data + SAVES_OFF_RACES + 16u * (size_t)race;
}

bool savesRaceComplete(const SavesProfile *p, int race)
{
    uint8_t f = savesRaceFlags(p, race);
    return (f & 1) && (f & 8) && (f & 4);
}

static size_t groupOff(int g) { return SAVES_OFF_GROUP_FLAGS + 4u * (size_t)g; }

static float min0(float x) { return x > 0.0f ? 0.0f : x; }   /* fcmp/gt: NaN is kept */

float savesUnlockPassTotal(float total, float event, float style, float penalty)
{
    volatile float t = total;
    t = t - min0(event);
    t = t - min0(style);
    t = t - min0(penalty);
    return t;
}

int savesOpenFreeGroups(SavesProfile *p, const SavesUnlockContext *c)
{
    if (!p || !c || !c->groups) return 0;
    int groups = c->groupCount < SAVES_GROUPS ? c->groupCount : SAVES_GROUPS;
    int changed = 0;
    for (int g = 0; g < groups; g++) {
        if (c->groups[g].chapter != -1) continue;
        uint32_t v = savesGetU32(p, groupOff(g));
        if (v & 1) continue;
        savesSetU32(p, groupOff(g), v | 1);
        changed++;
        if (!c->carChallengeRace) continue;
        for (int j = 0; j < c->groups[g].carCount; j++) {
            int car = c->groups[g].firstCar + j;
            if (car < 0 || car >= c->carCount) continue;
            uint8_t *f = raceByte(p, c->carChallengeRace[car]);
            if (f && !(*f & 1)) *f |= 1;
        }
    }
    return changed;
}

static void openUnlockedCarChallenges(SavesProfile *p, const SavesUnlockContext *c, int groups)
{
    if (!c->carChallengeRace) return;
    for (int g = 0; g < groups; g++) {
        if (!(savesGetU32(p, groupOff(g)) & 1)) continue;
        for (int j = 0; j < c->groups[g].carCount; j++) {
            int car = c->groups[g].firstCar + j;
            if (car < 0 || car >= c->carCount) continue;
            uint8_t *f = raceByte(p, c->carChallengeRace[car]);
            if (f) *f |= 1;
        }
    }
}

void savesOpenFreeCarGroups(SavesProfile *p, const SavesUnlockContext *c)
{
    if (!p || !c || !c->groups || c->groupCount <= 0) return;
    int groups = c->groupCount < SAVES_GROUPS ? c->groupCount : SAVES_GROUPS;
    /* The new-profile pass at 0x8c01911e seeds bit 0 for FREE groups. */
    for (int g = 0; g < groups; g++) {
        if (c->groups[g].chapter != -1) continue;
        size_t off = groupOff(g);
        savesSetU32(p, off, savesGetU32(p, off) | 1);
    }
    openUnlockedCarChallenges(p, c, groups);
}

void savesApplyChapterCarUnlocks(SavesProfile *p, const SavesUnlockContext *c)
{
    if (!p || !c || !c->table || !c->groups || c->groupCount <= 0) return;
    const SavesChapterTable *t = c->table;
    int groups = c->groupCount < SAVES_GROUPS ? c->groupCount : SAVES_GROUPS;
    /* 4. chapter completion -> CHAPTER_n car groups */
    for (int i = 0; i < t->chapterCount; i++) {
        const SavesChapter *ch = &t->chapters[i];
        bool all = true;
        for (int j = 0; j < ch->raceCount; j++) {
            int race = ch->firstRace + j;
            if (!savesRaceComplete(p, race) ||
                (c->completionVerified && !c->completionVerified(c->completionUser, race))) all = false;
        }
        if (!all || ch->raceCount <= 1) continue;
        for (int g = 0; g < groups; g++) {
            if (c->groups[g].chapter != i) continue;
            uint32_t v = savesGetU32(p, groupOff(g));
            if (v & 1) continue;
            savesSetU32(p, groupOff(g), v | 1 | 2);
            savesSetI32(p, SAVES_OFF_AWARD_CAR, c->groups[g].firstCar);
            savesSetI32(p, SAVES_OFF_CAR_EARNED, 1);
        }
    }
    /* 5. each car of an unlocked group opens its CAR CHALLENGE record */
    openUnlockedCarChallenges(p, c, groups);
}

void savesApplyUnlocks(SavesProfile *p, const SavesUnlockContext *c, float kudos)
{
    if (!p || !c || !c->table) return;
    const SavesChapterTable *t = c->table;
    int groups = c->groupCount < SAVES_GROUPS ? c->groupCount : SAVES_GROUPS;
    int races = t->raceCount < SAVES_RACES ? t->raceCount : SAVES_RACES;

    /* 1. races 0x8c0194d6..0x8c01953e */
    for (int i = 0; i < races; i++) {
        if (!t->raceHasThreshold[i] || kudos < t->raceThreshold[i] || t->raceMode[i] == 8) continue;
        uint8_t *f = raceByte(p, i);
        if (*f != 0) continue;
        *f |= 1;
        savesSetI32(p, SAVES_OFF_LAST_RACE_UNLOCKED, i);
        savesSetI32(p, SAVES_OFF_RACES_UNLOCKED, savesGetI32(p, SAVES_OFF_RACES_UNLOCKED) + 1);
        if (kudos == SAVES_CHEAT_KUDOS) *f = 0x80;
        else *f &= 0x7f;
    }
    /* 2. cheat bit on groups 0x8c019540..0x8c0195bc */
    for (int g = 0; g < groups; g++) {
        uint32_t v = savesGetU32(p, groupOff(g));
        if (!c->cheat) { if (v & 0x80) savesSetU32(p, groupOff(g), 0); }
        else if (v == 0) savesSetU32(p, groupOff(g), v | 0x81);
    }
    /* FUN_8c01939c: OPEN CIRCUITS, called at 0x8c0195c0 */
    if (c->open) savesOpenCircuits(p, c->open);
    /* 3. chapters 0x8c0195d0.. */
    int nch = t->chapterCount;
    for (int i = 0; i < nch; i++) {
        if (kudos < t->chapters[i].cumBase) continue;
        size_t o = SAVES_OFF_CHAPTER_FLAGS + 8u * (size_t)i;
        if (savesGetI32(p, o) != 0) continue;
        if (i == nch - 1) {
            if (savesGetI32(p, SAVES_OFF_CURRENT_CHAPTER) == nch - 2) {
                savesSetI32(p, o, 1);
                savesSetI32(p, SAVES_OFF_FINAL_CHAPTER, 1);
            }
        } else savesSetI32(p, o, 1);
        if (savesGetI32(p, o) != 0) {
            savesSetI32(p, SAVES_OFF_CHAPTER_REACHED, 1);
            savesSetI32(p, SAVES_OFF_HIGHEST_CHAPTER, i);
            savesSetI32(p, SAVES_OFF_CHAPTER_REACHED_INDEX, i);
        }
    }
    savesApplyChapterCarUnlocks(p, c);
    /* 6. Jokers 0x8c0197d6..0x8c019820: strict kudos > next */
    while (kudos > savesNextJoker(p) && savesJokers(p) < c->jokerMax) {
        volatile float next = savesNextJoker(p) + c->jokerEvery;
        savesSetF32(p, SAVES_OFF_NEXT_JOKER, next);
        savesSetI32(p, SAVES_OFF_JOKERS, savesJokers(p) + 1);
        savesSetI32(p, SAVES_OFF_JOKER_GAINED, 1);
        savesSetI32(p, SAVES_OFF_JOKERS_GAINED, savesGetI32(p, SAVES_OFF_JOKERS_GAINED) + 1);
    }
}
