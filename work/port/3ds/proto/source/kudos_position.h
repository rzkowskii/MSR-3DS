#ifndef MSR_KUDOS_POSITION_H
#define MSR_KUDOS_POSITION_H
#include <stdint.h>

/* Kudos "progress" input of 0x8c052fde/0x8c053106 (lane 4.4 decode).
 * The contact helpers read driver record D = 0x8c1a2ae4 + car[+0x414]*0x28c:
 *   D+0x1f4 (0x8c1a2cd8 for driver 0): 0-based race position (0 = leader),
 *            written only by the race-order tracker 0x8c07e900 (at 0x8c07e992
 *            from the A-block rank byte A+0x129 - 1) and reset to the driver
 *            index by 0x8c07e890 at race start;
 *   D+0x1f8: worst position since the last contact (Hit raises it, the 3 s
 *            cooldown expiry in Tick zeroes it); written only by the Kudos
 *            helpers (0x8c053024..0x8c05303a, 0x8c0531d0..).
 * With no opponents (solo HOTLAP) the tracker keeps the player at 0, so 0 is
 * the retail value there. drivers==NULL means "no race-order tracker", i.e. 0. */
int32_t kudosRacePosition(const uint8_t *drivers,int32_t driverIndex,int32_t carCount);
#endif
