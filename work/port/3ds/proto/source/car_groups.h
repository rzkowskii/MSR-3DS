#ifndef MSR_CAR_GROUPS_H
#define MSR_CAR_GROUPS_H
/* CARS.INI car list, unlock style groups and the car -> CAR CHALLENGE map (item 3.2).
 *
 * Original code (MSR.BIN):
 *   0x8c016bac  CAR section loader: string keys Model +0x00, Name +0x04, Ident +0x08, Style +0x0c, Group +0x10
 *               (definition stride 0x1bc, base 0x8c191c48, count 0x8c1a2ab4); Topless +0x28, Hard +0x29, Soft +0x2a.
 *   0x8c016304  group builder: walks the cars in file order; a car joins the group whose Group string equals its own
 *               (strcmp 0x8c098a70), else opens a new group {+0 Group, +4 count=1, +8 first car, +0xc chapter byte}
 *               at 0x8c1a216c (stride 0x10, count 0x8c1a2adc). Chapter byte from the FIRST car's Style:
 *               "CHAPTER_%d" -> n-1, "FREE_" prefix -> -1, anything else (BONUS_, CHEAT_) -> -2.
 *               A car matching a group that is not the last one prints "Car %s Store out of group order" (debug only).
 *   0x8c013e98  car -> CAR CHALLENGE: first race in [first, first+count) of the CAR CHALLENGE block whose +0 string
 *               equals the car's Ident; none -> prints a debug message naming the car and returns race 0.
 *   0x8c035ae8  async model file name "async\\%s.%s_%s" (Model, roof, lod), see carModelFile().
 * Strings are kept as offsets into caller-owned text (no allocation). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAR_LIST_MAX 64
#define CAR_GROUP_MAX 50
#define CAR_STR 40

#define CAR_COLOURS_MAX 13
typedef struct { char name[CAR_STR]; uint32_t c0, c1; } CarColour;   /* car +0x120 table entry: name, +4, +8 */

typedef struct {
    char model[CAR_STR], name[CAR_STR], ident[CAR_STR], style[CAR_STR], group[CAR_STR];
    uint8_t topless, hard, soft;        /* +0x28 +0x29 +0x2a, "%d" truncated to a byte */
    /* Only a pack's car_groups.txt carries these (E29: RegPlate, then Colour = <name> / ColourWords = <c0> <c1> pairs):
     * regPlate "" and colourCount 0 when the pack has none. */
    char regPlate[9];
    int colourCount;
    CarColour colours[CAR_COLOURS_MAX];
} CarEntry;

typedef struct {
    int carCount;
    CarEntry cars[CAR_LIST_MAX];
    int groupCount;
    struct { int groupCar;  int32_t carCount, firstCar; int8_t chapter; } groups[CAR_GROUP_MAX];
    int outOfOrder;                     /* count of "Store out of group order" diagnostics */
} CarList;

/* Parse decoded CARS.INI text ([CAR] sections only) and build the groups as 0x8c016304 does.
 * Returns false on overflow or a malformed line. */
bool carListParse(CarList *l, const char *text, size_t len);

/* Car index -> CAR CHALLENGE position within the CAR_CHALLENGES.INI [CAR CHALLENGE] list (0-based), from that file's
 * Car= keys, in file order; -1 when not found (the original then uses global race 0). */
int carChallengeIndex(const CarList *l, int car, const char *const *challengeCars, int challengeCount);

/* 0x8c035ae8 roof/LOD choice. lod: 0 = "fec" (wrapper 0x8c052476, honours the preference word 0x8c18936c:
 * 0 topless, 1 hard, 2 soft), 1 = "cth" (wrapper 0x8c05248c, fixed order hard, soft, topless).
 * Returns "nrm"/"hrd"/"sft", or NULL when the car has no roof flag (the original then formats an unrelated pointer). */
const char *carRoofVariant(const CarEntry *c, int lod, int preference);

/* "async\\%s.%s_%s" without the folder, upper-cased as on the disc: e.g. "MX5.HRD_FEC". */
bool carModelFile(const CarEntry *c, int lod, int preference, char *out, size_t cap);

#endif
