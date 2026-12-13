#ifndef MSR_CAR_OPTIONS_H
#define MSR_CAR_OPTIONS_H
/* Garage record options of one car: REGISTRATION, COLOUR, DAYTIME, NIGHTTIME, RAINING, WINDOWS, TRANSMISSION, ABS.
 * Rules and record layer only; the page is T6's (qa/evidence/E27-car-options-page-and-record.md).
 *
 * Original code (MSR.BIN, USA Rev A):
 *   0x8c0524f8  default staged record of a car (staging base 0x8c5368f4, copied to the garage slot by 0x8c053c16 / 0x8c052732)
 *   0x8c0352d0  default roof style (wet, night)        0x8c035368  roof style made valid for the car
 *   0x8c053f94  roof choice list (Topless, Softtop, Hardtop)   0x8c053e8c / 0x8c053e08  colour list and its callback
 *   0x8c054028  full page (CarCheat on): REGISTRATION, COLOUR, DAYTIME, NIGHTTIME, RAINING, WINDOWS, TRANSMISSION, ABS, CONTINUE
 *   0x8c05437c  CAR CHALLENGE page: COLOUR, WINDOWS, then TRANSMISSION and ABS when its flag is set, CONTINUE
 *   0x8c035240  consumer: the record word read at race start is +8 (day), +0xc (night) or +0x10 (rain), see caoRoofForConditions.
 * The staged record is 16 words; garage slot words keep the layout of SavesGarageSlot (saves_profile.h). */
#include <stdbool.h>
#include <stdint.h>
#include "saves_profile.h"

#define CAO_ROOF_TOPLESS 0      /* record value and CARS.INI flag byte +0x28 */
#define CAO_ROOF_HARD    1      /* +0x29 */
#define CAO_ROOF_SOFT    2      /* +0x2a */
#define CAO_COLOURS_MAX  13     /* CARS.INI colour table +0x120, 12 bytes each, loop bound 0x9c (ai_roster.c) */
#define CAO_PLATE_MAX    8      /* the Numberplate entry (0x8c0c07a0 called with length 8 by 0x8c053be8) */
#define CAO_WINDOWS_MAX  4      /* 0 Fully light, 1 Light, 2 Medium, 3 Dark, 4 Fully dark */

typedef struct { const char *name; uint32_t c0, c1; } CaoColour;   /* table entry: name pointer, +4, +8 */

/* What the page reads of the car's CARS.INI definition (stride 0x1bc, base 0x8c191c48). */
typedef struct {
    uint8_t topless, hard, soft;            /* +0x28 +0x29 +0x2a */
    int colourCount;                        /* word +0x11c */
    CaoColour colours[CAO_COLOURS_MAX];     /* +0x120 */
    const char *regPlate;                   /* "RegPlate", +0x18: the default registration */
} CaoCar;

typedef enum { CAO_ROW_REGISTRATION, CAO_ROW_COLOUR, CAO_ROW_DAYTIME, CAO_ROW_NIGHTTIME, CAO_ROW_RAINING,
               CAO_ROW_WINDOWS, CAO_ROW_TRANSMISSION, CAO_ROW_ABS, CAO_ROW_CONTINUE } CaoRowKind;
typedef enum { CAO_PAGE_FULL, CAO_PAGE_CHALLENGE } CaoPage;

typedef struct { const char *label; int value; } CaoChoice;
typedef struct {
    CaoRowKind kind;
    const char *label;          /* the row's own text: "REGISTRATION", "COLOUR", "DAYTIME", ... */
    int y;                      /* x is 0x40; y = 0x78 + 0x1e * row index, as drawn by the original */
    int choiceCount;            /* 0 for REGISTRATION and CONTINUE */
    CaoChoice choices[CAO_COLOURS_MAX];
} CaoRow;
#define CAO_ROWS_MAX 9

/* 0x8c0352d0: day (wet 0, night 0), night (0, 1) or rain (1, 0) default roof. Topless then Softtop then Hardtop by
 * day; Softtop, Topless, Hardtop by night; Hardtop, Softtop, Topless in the rain. */
int caoRoofDefault(const CaoCar *car, bool wet, bool night);
/* True when the car offers this roof style (flag byte). */
bool caoRoofAvailable(const CaoCar *car, int style);
/* 0x8c035368: `style` if the car offers it, else Topless, Softtop, Hardtop in that order; a car with none returns
 * `style` unchanged (the original prints "Car '%s' has no roof setting" through 0x8c0110b4). */
int caoRoofResolve(const CaoCar *car, int style);
/* 0x8c053f94: the roof choices in list order Topless (0), Softtop (2), Hardtop (1); returns the count. */
int caoRoofChoices(const CaoCar *car, CaoChoice out[3]);
/* 0x8c035240 for a garage slot: the roof of the current conditions (rain wins over night), made valid. */
int caoRoofForConditions(const CaoCar *car, const SavesGarageSlot *rec, bool wet, bool night);

/* 0x8c0524f8: the record a new car starts with. used = 0 (0x8c052732 sets it to 1 on CONTINUE). */
void caoNewRecord(SavesGarageSlot *rec, const CaoCar *car, int carIdent, bool carCheat);

/* Rows of a page in drawing order. carCheat is 0x8c1ac1f8 ("CarCheat"); on the CHALLENGE page withDrivetrain is the
 * flag that adds TRANSMISSION and ABS (set by 0x8c052594 and 0x8c0c61d8, 0x8c0c62a8; clear for 0x8c0c6e3c).
 * Returns the row count. */
int caoRows(CaoRow rows[CAO_ROWS_MAX], const CaoCar *car, CaoPage page, bool carCheat, bool withDrivetrain);
/* The value a row's chooser starts on: the record word (a colour row holds the index). Not defined for REGISTRATION
 * (read rec->registration) and CONTINUE: returns -1. */
int caoRowValue(const SavesGarageSlot *rec, CaoRowKind kind);
/* Choose `value` on a row: a roof must be one the car offers, a colour index below colourCount, windows 0..4,
 * transmission and ABS 0 or 1. A colour also writes +0x1c/+0x20 (0x8c053e08). Returns false and changes nothing for
 * an invalid value. previewRoof (may be NULL) receives the roof to show on the preview car (0x8c053f0a writes
 * 0x8c18936c for a roof row). */
bool caoRowApply(SavesGarageSlot *rec, const CaoCar *car, CaoRowKind kind, int value, int *previewRoof);

/* REGISTRATION text: 1..CAO_PLATE_MAX characters (an empty plate is refused: the page keeps the old one). */
bool caoSetRegistration(SavesGarageSlot *rec, const char *text);

/* CONTINUE (0x8c052732, post-win page 0x8c053c16): marks the slot used and, when the registration differs from the
 * car's default plate, copies it to lastPlate (profile word +0x1bc, 0x8c1865b4; buffer of SAVES_NAME_BYTES + 1).
 * Returns true when lastPlate was written. */
bool caoContinue(SavesGarageSlot *rec, const CaoCar *car, char lastPlate[SAVES_NAME_BYTES + 1]);

#endif
