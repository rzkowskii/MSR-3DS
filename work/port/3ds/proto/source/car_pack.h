#ifndef MSR_CAR_PACK_H
#define MSR_CAR_PACK_H
/* Item 4.7: the car groups and the car -> CAR CHALLENGE race map for FsessStore (steps 4 and 5 of the unlock pass
 * 0x8c0194ac), built from car_groups.txt in the pack root (tools/car_groups_pack.py, format MSRCARS1: a reduced
 * CARS.INI plus the Car= keys of CAR_CHALLENGES.INI, ending in a CRC-32 trailer). The groups come from car_groups.c (0x8c016304); the race of a
 * car is the global index FirstCarChallengeRace (0x8c1a2a2c) + position of the first [CAR CHALLENGE] whose Car equals
 * the car's Ident (0x8c013e98), and race 0 when none matches (that function returns 0 after "Cannot Find Car
 * Challenge for %s"). No retail data in this file. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "car_groups.h"
#include "saves_unlock.h"
#include "menus_pack.h"

#define CAR_PACK_FILE "car_groups.txt"
#define CAR_PACK_CHALLENGE_MAX 128
#define CAR_PACK_CHALLENGE_MODE 8      /* game mode of the CAR CHALLENGE race section (0x8c109e48 table) */

typedef struct {
    CarList list;
    SavesCarGroup groups[CAR_GROUP_MAX];
    int32_t carChallengeRace[CAR_LIST_MAX];
    int groupCount, carCount;
    int firstChallengeRace, challengeCount;
    int notFound;                       /* cars with no CAR CHALLENGE (mapped to race 0) */
} CarPack;

typedef enum { CAR_PACK_OK, CAR_PACK_ABSENT, CAR_PACK_BAD } CarPackStatus;

/* CRC-32 (zlib polynomial) used by the file trailer. */
uint32_t carPackCrc32(const void *data, size_t len);

/* Parse the text of car_groups.txt. False (and *cp zeroed) on any framing, count or range error. */
bool carPackParse(CarPack *cp, const char *text, size_t len);

/* Read `<root>car_groups.txt` (<= 64 KiB) and parse it. ABSENT = file does not exist (older pack): not an error. */
CarPackStatus carPackLoad(CarPack *cp, const char *root);

/* The mode-8 races of the frontend catalog must be exactly the challenge block of this file
 * (same first index, same count), else the file belongs to another disc or catalog. */
bool carPackMatchesPack(const CarPack *cp, const MenusPack *pack);

#endif
