/* See car_pack.h. */
#include "car_pack.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAR_PACK_MAGIC "MSRCARS1\n"
#define CAR_PACK_MAX_BYTES 65536u

uint32_t carPackCrc32(const void *data, size_t len)
{
    const unsigned char *b = data;
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; i++) {
        crc ^= b[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));   /* zlib / IEEE 802.3 */
    }
    return ~crc;
}

/* Second pass over the same text: FirstCarChallengeRace and the Car= keys of the [CAR CHALLENGE] blocks. */
static bool scanChallenges(CarPack *cp, const char *text, size_t len, char idents[][CAR_STR])
{
    const char *p = text, *end = text + len;
    bool inChallenge = false, haveFirst = false;
    cp->challengeCount = 0;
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
                inChallenge = (size_t)(le - s) == 15 && !memcmp(s, "[CAR CHALLENGE]", 15);
                if (inChallenge) {
                    if (cp->challengeCount >= CAR_PACK_CHALLENGE_MAX) return false;
                    idents[cp->challengeCount][0] = 0;
                    cp->challengeCount++;
                }
            } else {
                const char *eq = memchr(s, '=', (size_t)(le - s));
                if (!eq) return false;
                const char *k = eq, *v = eq + 1;
                while (k > s && isspace((unsigned char)k[-1])) k--;
                while (v < le && isspace((unsigned char)*v)) v++;
                size_t kl = (size_t)(k - s), vl = (size_t)(le - v);
                if (inChallenge && kl == 3 && !memcmp(s, "Car", 3)) {
                    if (vl == 0 || vl >= CAR_STR) return false;
                    memcpy(idents[cp->challengeCount - 1], v, vl);
                    idents[cp->challengeCount - 1][vl] = 0;
                } else if (kl == 21 && !memcmp(s, "FirstCarChallengeRace", 21)) {
                    char num[16];
                    if (vl == 0 || vl >= sizeof num) return false;
                    memcpy(num, v, vl);
                    num[vl] = 0;
                    char *endp;
                    long n = strtol(num, &endp, 10);
                    if (*endp || n < 0 || n >= SAVES_MAX_RACES) return false;
                    cp->firstChallengeRace = (int)n;
                    haveFirst = true;
                }
            }
        }
        p = eol + (eol < end);
    }
    if (!haveFirst || cp->challengeCount <= 0) return false;
    for (int i = 0; i < cp->challengeCount; i++) if (!idents[i][0]) return false;
    return true;
}

bool carPackParse(CarPack *cp, const char *text, size_t len)
{
    static char idents[CAR_PACK_CHALLENGE_MAX][CAR_STR];
    static const char *names[CAR_PACK_CHALLENGE_MAX];
    memset(cp, 0, sizeof *cp);
    const size_t magic = sizeof CAR_PACK_MAGIC - 1;
    if (len <= magic || memcmp(text, CAR_PACK_MAGIC, magic) != 0) return false;
    text += magic;
    len -= magic;
    /* trailer ";END cars=N challenges=M first=F crc=XXXXXXXX\n" is the last line: a truncated file lacks it. The CRC-32
     * covers every byte before the trailer line (magic included), so an edited Ident, Group or Style is refused here
     * even though the console does not check PACK-SHA256. */
    int tc = 0, tm = 0, tf = 0, used = 0;
    unsigned tcrc = 0;
    const char *last = len ? text + len - 1 : text;
    if (len < 8 || *last != '\n') return false;
    const char *ls = last;
    while (ls > text && ls[-1] != '\n') ls--;
    if (sscanf(ls, ";END cars=%d challenges=%d first=%d crc=%8x%n", &tc, &tm, &tf, &tcrc, &used) != 4 || ls + used != last)
        return false;
    if (carPackCrc32(text - magic, (size_t)(ls - text) + magic) != (uint32_t)tcrc) return false;

    if (!carListParse(&cp->list, text, len)) goto bad;
    if (cp->list.carCount <= 0 || cp->list.carCount != tc) goto bad;
    if (!scanChallenges(cp, text, len, idents) || cp->challengeCount != tm || cp->firstChallengeRace != tf) goto bad;
    if (cp->firstChallengeRace + cp->challengeCount > SAVES_MAX_RACES) goto bad;

    cp->carCount = cp->list.carCount;
    cp->groupCount = cp->list.groupCount;
    if (cp->groupCount <= 0 || cp->groupCount > CAR_GROUP_MAX) goto bad;
    for (int g = 0; g < cp->groupCount; g++) {
        cp->groups[g].carCount = cp->list.groups[g].carCount;
        cp->groups[g].firstCar = cp->list.groups[g].firstCar;
        cp->groups[g].chapter = cp->list.groups[g].chapter;
    }
    for (int i = 0; i < cp->challengeCount; i++) names[i] = idents[i];
    for (int c = 0; c < cp->carCount; c++) {
        int idx = carChallengeIndex(&cp->list, c, names, cp->challengeCount);
        if (idx < 0) { cp->notFound++; cp->carChallengeRace[c] = 0; }      /* 0x8c013e98: none found -> race 0 */
        else cp->carChallengeRace[c] = cp->firstChallengeRace + idx;
    }
    return true;
bad:
    memset(cp, 0, sizeof *cp);
    return false;
}

CarPackStatus carPackLoad(CarPack *cp, const char *root)
{
    char path[256];
    memset(cp, 0, sizeof *cp);
    int n = snprintf(path, sizeof path, "%s%s", root, CAR_PACK_FILE);
    if (n <= 0 || (size_t)n >= sizeof path) return CAR_PACK_BAD;
    FILE *f = fopen(path, "rb");
    if (!f) return CAR_PACK_ABSENT;
    char *data = malloc(CAR_PACK_MAX_BYTES + 1);
    if (!data) { fclose(f); return CAR_PACK_BAD; }
    size_t got = fread(data, 1, CAR_PACK_MAX_BYTES + 1, f);
    bool ok = !ferror(f) && got > 0 && got <= CAR_PACK_MAX_BYTES;
    fclose(f);
    ok = ok && carPackParse(cp, data, got);
    free(data);
    return ok ? CAR_PACK_OK : CAR_PACK_BAD;
}

bool carPackMatchesPack(const CarPack *cp, const MenusPack *pack)
{
    if (!cp || !pack || cp->challengeCount <= 0) return false;
    int count = 0;
    for (int i = 0; i < pack->eventCount; i++) {
        bool inBlock = i >= cp->firstChallengeRace && i < cp->firstChallengeRace + cp->challengeCount;
        bool mode8 = pack->events[i].mode == CAR_PACK_CHALLENGE_MODE;
        if (mode8) count++;
        if (mode8 != inBlock) return false;
    }
    return count == cp->challengeCount;
}
