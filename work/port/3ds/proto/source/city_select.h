#ifndef MSR_CITY_SELECT_H
#define MSR_CITY_SELECT_H
/* Which part of the city the original draws (queue P6): its visibility sets and draw distance, applied to the cell
 * tree (city_cells.h). Portable C. The rules are qa/evidence/E13-city-draw-rules.md sections 2 to 4 and E13b; the
 * same selection on the sidecars is tools/check_city_select.py, proven against the original code.
 *
 * Once a view: the visibility id of the road under the camera (0x8c099c2c), or under the player's car for a trackside
 * TV camera high above it (0x8c08d170); the id's bit stream marks hidden nodes of the city tree (0x8c08d064); a node
 * is then drawn when it is not hidden and lies within far x its class factor of the eye on every axis. The first
 * level of the city tree has the visibility bit only (0x8c08e5ac). The screen test stays the port's own, which is
 * the same lens and never drops anything that could light a pixel. */
#include "city_cells.h"
#include "collision.h"

/* The class factors, 0x8c11477c. */
enum { CITY_CLASSES = 6 };
/* The original recomputes the boxes at load: up to 0.000122 off the file (E13). */
#define CITY_SELECT_SLACK 0.001f
/* The height 0x8c099c2c returns off the road (literal 0x8c099cf8). */
#define CITY_NO_ROAD (-10000.0f)

/* The visibility id of the road at x, z, or -1; *height is the road there, or CITY_NO_ROAD. The last triangle of the
 * cell that covers the point wins; the point's height is not used. */
int cityVisId(const CollisionGrid *grid, float x, float z, float *height);
/* The id of a view: eye, or car (the player's position) when tv and the car is more than 3 above the road under the
 * eye. */
int cityViewId(const CollisionGrid *grid, const float eye[3], const float car[3], bool tv);

typedef struct {
	const uint8_t *block;      /* city_pvs.bin without its header: the unit size, then the streams */
	size_t bytes;
	uint8_t *hidden;           /* one per city node, for the last id */
	uint32_t nodes;
	int id;
} CityPvs;

/* Takes over file (the whole city_pvs.bin, from malloc), also when it refuses it. cityNodes: of the cell tree.
 * NULL on success, else the reason. */
const char *cityPvsParse(CityPvs *pvs, void *file, size_t size, uint32_t cityNodes);
void cityPvsFree(CityPvs *pvs);
/* Marks the nodes hidden from id; -1 or an id past the streams hides nothing. Kept while the id is the same. */
const uint8_t *cityPvsHidden(CityPvs *pvs, const CityCells *cells, int id);
/* Thread-safe form using caller-owned cache (*cachedId, hidden[pvs->nodes]) so the rear mirror never mutates *pvs
 * while core 2 prepares the main view. */
const uint8_t *cityPvsDecode(const CityPvs *pvs, const CityCells *cells, int id, int *cachedId, uint8_t *hidden);

#endif
