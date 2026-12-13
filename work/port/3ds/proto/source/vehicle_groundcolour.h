#ifndef MSR_VEHICLE_GROUNDCOLOUR_H
#define MSR_VEHICLE_GROUNDCOLOUR_H
#include "vehicle_groundprobe.h"
/* Optional ground colour sidecar of a collision grid, "selected_ground_colour.bin" beside selected_collision.bin
 * (tools/area_collision.py; qa/evidence/E9b-ground-colour.md). It is the original's per triangle vertex colour table, which the wheel
 * probe 0x8c09a2c4 interpolates; day and night areas carry different tables over identical vertices, so the file belongs to its scene
 * folder. Little endian: "MSGC", u32 version 1, u32 grid vertex count, u32 colour count, u32 FNV-1a of the grid's vertex bytes,
 * u32 FNV-1a of the payload, then colour count * 4 bytes (B, G, R, x). */
typedef enum {
    GROUND_COLOUR_OK, GROUND_COLOUR_MISSING, GROUND_COLOUR_IO, GROUND_COLOUR_INVALID, GROUND_COLOUR_MISMATCH, GROUND_COLOUR_MEMORY
} GroundColourResult;
/* Loads the sidecar into an initialised ground grid (replacing a previous table). On any result but OK the grid is left unchanged and
 * the probes keep returning the constant colour. Call before the grid is copied into a VehicleSim (config.sharedGround). */
GroundColourResult vehicleGroundGridLoadColours(VehicleGroundGrid *g,const char *path);
#endif
