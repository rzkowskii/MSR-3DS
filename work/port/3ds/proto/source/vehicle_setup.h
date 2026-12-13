#ifndef MSR_VEHICLE_SETUP_H
#define MSR_VEHICLE_SETUP_H
#include <stdint.h>
/* Port of the original per-car setup that fills the native 0x508-byte car record from the owner's car data. It reproduces,
 * byte for byte, what one iteration of the car loop in the race init 0x8c03b3e2 (loop body 0x8c03b508..0x8c03b726) writes
 * through the verified parts, in the original's order:
 *   the record clears (memset of the record, +0x214..+0x31f, the wheel records +0x5c..+0x20b, +0x320..+0x333 and the
 *   explicit zero words), 0x8c03b218 (CAR definition -> engine, gearbox, brake, grip, steering fields), 0x8c033a40 (car body
 *   spec + physics block -> wheel records, +0x3ac..+0x3c0), 0x8c03b198 (definition grip -> wheel records).
 * and the numbering loop at 0x8c03b776 (+0x410 human index, +0x414 driver index).
 * NOT reproduced (stubbed in the oracle): 0x8c0a74b8, 0x8c03ad94 (initial placement), 0x8c03c048 (debug fill, inactive: the
 * word 0x8c112198 is 0), 0x8c03ac00 (settling run of the handling step), 0x8c038c42 and 0x8c0a3d30 (global tables), and the
 * driver table entry writes (D[idx]+0x214..+0x25c, +0x244), which are not car record bytes.
 * See qa/VEHICLE-SETUP.md for the field map. Compile with -ffp-contract=off. */

/* Everything the setup reads from the owner data. Built by tools/prepare_car_params.py from CARS.INI and the car's ASYNC
 * physics block; the 3DS runtime loads it from selected_carparams.bin with vehicleParamsLoad. */
typedef struct {
    uint32_t def[0x100 / 4];      /* the CAR definition struct (stride 0x1bc, base 0x8c191c48) bytes 0x00..0xff as the INI loader
                                     0x8c016bac leaves them; word offsets are the original byte offsets / 4 */
    uint32_t block[0x178 / 4];    /* the car physics block: *(spec+0x27c), 0x178 bytes read from ASYNC/<model>.NRM_* after its size word */
    uint32_t specHeader[4];       /* spec +0x30..+0x3c (copied to car +0x488..+0x494, not read by the physics) */
    float hullBody[3];            /* MSRC part half extents (x,y,z). Runtime body collision uses the mesh-bound body packet. */
    float wheelFront[3];          /* spec +0x294: front wheel part half extents */
    float wheelRear[3];           /* spec +0x2a0: rear wheel part half extents */
    uint32_t flags;               /* packet flags, bit0: the spec extents are inferred from the model, not verified (queue: none yet, see T7.md) */
} VehicleCarParams;

/* Run time slot data the original takes from the driver table entry D (base 0x8c1a2ae4, stride 0x28c) and from host
 * addresses. Reference values are stored verbatim as 32-bit words (they are Dreamcast addresses in the original). */
typedef struct {
    int32_t mode;          /* argument of the race init: 1 keeps the record, anything else clears it first */
    uint32_t specRef;      /* car+0x408: the body spec for this slot (0x8c51f544 base + slot*0x2b0) */
    uint32_t perCarRef;    /* car+0x478: per car 0x518-byte state (0x8c548b1c + slot*0x518) */
    uint32_t handleRef;    /* car+0x470: per slot table record (0x8c5215dc + slot*0x440, computed by the original as slot*17*64) */
    int32_t control;       /* D+0x04 -> car+0x418: 0 AI, 1 human, 2 ghost */
    int32_t autoFlag;      /* D+0x18 -> car+0x2e0 */
    int32_t driveWord;     /* D+0x1c -> car+0x2d4 */
    int32_t defIndex;      /* D+0x00 -> car+0x41c (the index of the CAR definition) */
} VehicleSetupSlot;

void vehicleSetupCar(uint8_t *car, const VehicleCarParams *params, const VehicleSetupSlot *slot);
/* The numbering loop after the car loop: +0x414 = position in the car list, +0x410 = next human index (or -1). */
void vehicleSetupTuning(uint8_t *car);   /* 0x8c03c048 fixed table (springs 30, dampers 70, inertia 0.4/8/0.4); then call vehicleDeriveChassis */
void vehicleSetupNumber(uint8_t *car, int32_t listIndex, int32_t *nextHuman);

/* selected_carparams.bin: 'MSRC', u32 version 1, then the VehicleCarParams words in order (def, block, specHeader, hullBody,
 * wheelFront, wheelRear, flags), little endian. Returns 0 on success. */
#define VEHICLE_PARAMS_BYTES (8 + sizeof(VehicleCarParams))
int vehicleParamsLoad(VehicleCarParams *out, const uint8_t *bytes, uint32_t size);
#endif
