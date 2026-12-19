/* T5's world features in a race behind one call per hook: car shadows, night headlight road beams and skid
 * marks (effects_shadow_skid), animated scenery (prop_scenery_draw), scenery light sprites
 * (effects_lights_draw), tyre smoke and rain (effects_particles), car lamp glows (effects_flare).
 * A pack without effect files makes every call do nothing. */
#ifndef MSR_EFFECTS_WORLD_H
#define MSR_EFFECTS_WORLD_H

#include <3ds.h>
#include <citro3d.h>
#include <stdbool.h>
#include "citytime.h"
#include "gate.h"
#include "race_cars.h"
#include "vehicle_groundprobe.h"
#include "vehicle_sim.h"

/* Optional posed car description for QA camera-pose frames (player == NULL). */
typedef struct {
    const uint8_t *record; /* native 0x508 car record, NULL if no posed car */
    float halfX, halfZ;    /* car body half-extents (ContactBody.extent[0/2]) */
} EffectsPosedCar;

/* Race load. topRoot is the pack's top folder, circuitRoot the selected circuit's (both end in '/'),
 * fogPath the pack's fog_race.bin; night is the race's scene, cars the number of cars in it, sceneDate the
 * race's clock (NULL falls back to system / campose date). */
void effectsWorldLoad(const char *topRoot, const char *circuitRoot, const char *fogPath, const char *circuit,
                      bool night, int cars, const CityDate *sceneDate);
/* After effectsWorldLoad: the player's car model, for the lamp glows and headlight beams (effects_flare). */
void effectsWorldCar(const char *topRoot, const char *vehicleId);
/* After effectsWorldLoad: Gate 0 endpoints (or NULL to read from circuitRoot's event packet) and collision grid
 * for the start-line overhead gantry beam and chevron boards (FLAGS task 0x8c042da8/0x8c043082). */
void effectsWorldStartLine(const char *circuitRoot, const GatePoint *gate0, const CollisionGrid *grid);
/* Active main-view focal lengths in original 640x480 pixels (0 = default 480 / 432). */
void effectsWorldSetLens(float focalX, float focalY);
void effectsWorldReset(void); /* race restart */
void effectsWorldSetTyreSmoke(bool on); /* F4: game+0x3324 (0x8c04ebfe) */
/* Once per 30 Hz race tick, after the vehicle step. player is NULL without the vehicle simulation,
 * opponents NULL without opponents; cameraX is the camera's world x. */
void effectsWorldTick(const VehicleSim *player, const RaceCars *opponents, float cameraX);
/* QA camera-pose warm-up once per pose: sets steady-state rain streaks (rain >= 2) and ramps posed car
 * headlight/taillight flare fades (night or fog == 2) without running a live race tick. */
void effectsWorldPose(const float eye[3], const float at[3], const float up[3], const uint8_t *carRecord,
                      int rainLevel, int fogLevel);
/* Once per frame, before the sorted transparent city pass: everything that writes depth. */
void effectsWorldDrawOpaque(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float clipFar,
                            bool sceneFog);
/* Once per frame, after the transparent city pass and after effectsWorldDrawOpaque: road decals and the
 * night lights. player is NULL when no car is simulated (posed may then carry a posed car for its road shadow
 * and night beam); hideOwnCar hides the player's shadow and lamps in attached views; eyeLift is the height
 * the drawn world is shifted from the simulation's; fogLevel is the event's Fog 0..2. */
void effectsWorldDrawDecals(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float eyeLift,
                            const VehicleGroundGrid *ground, const VehicleSim *player, const RaceCars *opponents,
                            const EffectsPosedCar *posed, bool hideOwnCar, int fogLevel);
/* The rear mirror's share of both calls above, once, before them: after the mirror's city and cars, with the
 * mirror camera's unreversed view and its lens still bound. What the original's second view draws
 * (qa/evidence/V2-mirror-effects.md): everything but the player's own shadow and lamps, with the far distance
 * x 0.4 for the model draws and a car's shadow only when the mirror can see the car. */
void effectsWorldDrawMirror(const C3D_Mtx *view, int modelViewLoc, int uvScaleLoc, C3D_FVec eye, float eyeLift,
                            const VehicleGroundGrid *ground, const VehicleSim *player, const RaceCars *opponents,
                            int fogLevel, float clipFar, bool sceneFog);
void effectsWorldPlaceVram(void);
void effectsWorldUnload(void);

#endif
