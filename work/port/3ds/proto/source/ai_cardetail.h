#ifndef MSR_AI_CARDETAIL_H
#define MSR_AI_CARDETAIL_H
/* The detail levels of a car (qa/evidence/E13c-opponent-car-draw.md): which level each car of a view is drawn with
 * (0x8c038824), and the pack's description of the levels, detail/levels.txt of tools/add_car_detail.py. Portable. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    CAR_DETAIL_CARS = 8,                    /* more than a race holds */
    CAR_DETAIL_FIRST = 2, CAR_DETAIL_LAST = 5,   /* the levels a pack holds; level 1 is the camera's own car */
    CAR_DETAIL_LEVELS = CAR_DETAIL_LAST - CAR_DETAIL_FIRST + 1,
    CAR_DETAIL_SLOTS = 13,                  /* car_parts.txt: body, wheels, discs, calipers */
    CAR_DETAIL_NOT_DRAWN = -1,
};

/* 0x8c038824 for a one-player race. xz: every car's ground position; followed: the car the view's camera follows,
 * which takes its level first (1, or 0 when it is the only car); camera: the view camera's x and z; zoom: camera+0x58,
 * 320 in the chase views; mirror: the rear mirror's pass, whose levels 1 to 3 start full.
 * level[i] gets 0..6, or CAR_DETAIL_NOT_DRAWN beyond 500 m. */
void carDetailChoose(const float (*xz)[2], unsigned count, unsigned followed, const float camera[2], float zoom,
                     bool mirror, int level[]);

typedef struct { uint32_t first, count; } CarDetailSpan;
typedef struct {
    CarDetailSpan corners;                  /* count 0: the level has no such part */
    float x, y, z, radius;
} CarDetailPart;
typedef struct {
    CarDetailPart part[CAR_DETAIL_SLOTS];
    CarDetailSpan night, plate[2];          /* corners of levels.msh; plate: front, rear */
    CarDetailSpan shade, ws2;               /* corners of glass.msh */
    CarDetailSpan hlc;                      /* corners of hlc.msh */
    CarDetailSpan driver;                   /* corners of driver.msh (optional; 0x8c0a76a8) */
} CarDetailLevel;
typedef struct {
    char ident[32], model[48];
    int paint;
    uint32_t corners, glassCorners, hlcCorners;
    uint32_t driverCorners, driverWheelCorners;   /* optional seated driver + wheel meshes (qa/evidence/G2-open-car-driver.md) */
    float driverWheel[3];                         /* wheel pivot (wx, wy, wz) in car-mesh space */
    CarDetailSpan playerDriver;                   /* optional level-1 driver corners in driver.msh */
    CarDetailLevel level[CAR_DETAIL_LEVELS];   /* level CAR_DETAIL_FIRST + index */
} CarDetail;

/* NULL, or what is wrong with the text of a levels.txt. */
const char *carDetailParse(CarDetail *out, const void *data, size_t size);
/* NULL, or what is wrong with <pack>/player_driver/driver.txt (MSRPDRV1). Populates driverCorners, driverWheelCorners,
 * driverWheel, playerDriver, and looks up CARS.INI LHD/RHD flags for ident (default true/true if absent). */
const char *carDetailPlayerDriverParse(CarDetail *out, const char *ident, bool *lhd, bool *rhd,
                                       const void *data, size_t size);
/* D41. The human occupies race slot zero. A ghost never shows a driver. */
char carDetailDriverLetter(unsigned raceSlot, bool ghost);
/* The name of a registration's textures, plates/<this>_f.tex and _r.tex: FNV-1a of the roster's plate string. */
uint32_t carDetailPlateKey(const char *plate);
#endif
