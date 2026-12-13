#ifndef MSR_QA_CAMPOSE_H
#define MSR_QA_CAMPOSE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "citytime.h"
#include "render_frame.h"
#include "vehicle_sim.h"

/* QA camera-pose request (queue Q3): render the port at exactly the original game's camera, without HUD, and save the top screen.
 * Inert unless <sdRoot>qa_campose.txt exists; always inert in the HW=1 console build. A run with a request never enables sound.
 *
 * Grammar (text, LF or CRLF; blank lines and lines starting with '#' are skipped after the header):
 *   MSRCAMPOSE1 <circuit> [rtc=YYYY-MM-DDTHH:MM[:SS]] sky=SkyCPV|any [car=NAME paint=N] [rain=0..5] [fog=0..2]
 *   <id> ex ey ez ax ay az ux uy uz tanx tany [r0 r1 r2 u0 u1 u2 b0 b1 b2 px py pz]
 *   ...                                                      up to QA_CAMPOSE_MAX poses
 * <circuit>  a pack name such as STJAMES_27: circuits/<circuit>/ when it exists, else the root pack if its circuit_id matches;
 *            "root" is the root pack. The owner pack keeps STJAMES_27 in its root (manifest circuit_id=STJAMES 27); the
 *            San Francisco and Tokyo circuits are folders under circuits/. 1..32 of A-Z a-z 0-9 _ -.
 * rtc=       the console clock used to pick the day/night scene (only packs that declare scene_home_gmt look at it);
 *            default 2001-06-15T12:00:00. Seconds are optional (absent = :00) and reach the fog and sky time lookups
 *            unrounded; the pose line of msr.log carries the clock to the second.
 * sky=       pins the sky variant (Sky<city><phase><variant>, e.g. Sky222); clear weather picks one of three at random in the
 *            original (0x8c076a20), so a comparison must name the one the reference frame shows. Needs the pack's sky_<name>.tex.
 *            REQUIRED: a header without sky= is refused (CAMPOSE ERROR, no pose written). sky=any is the explicit
 *            opt-out for a picture that is not compared with a reference (the variant is then random: boot second).
 * car=/paint= the vehicle (vehicle_id in vehicles/<folder>/<region>/vehicle_export.txt, e.g. BARCHETTA) and its paint slot index
 *            drawn instead of the circuit pack's own vehicle_source.msh. Both or neither. Absent: unchanged. A car or paint
 *            that the pack does not have is a CAMPOSE ERROR. When several folders carry the car (BARCHETTA NRM and SFT
 *            bodies) the first folder name in sorted order is used and the log names it and the others.
 * rain=/fog= event weather levels (Rain 0..5, Fog 0..2; default 0). Rain >= 1 wets the road, Rain >= 2 draws rain streaks,
 *            and Rain/Fog drive sky variant choice, fog_race.bin fog curves, shadow fog fade, and Fog 2 daytime car lamps.
 * tiles=2x2  each pose is drawn four times as the four quarters of an 800x480 picture and written as
 *            <sdRoot>campose_<id>_t0.ppm .. _t3.ppm (400x240 each; t0 top-left, t1 top-right, t2 bottom-left, t3 bottom-right;
 *            no campose_<id>.ppm). Each tile is the projection scaled x2 and offset in clip space after the game built it, so
 *            selection, culling, LOD and draw order are those of the normal frame. Same pose, sky, clock, HUD off. QA only
 *            (renderFrameQaTile; a no-op in the console build). Screen-space effects (flares, rain streaks) are not tiled.
 * <id>       1..48 of A-Z a-z 0-9 _ . - ; the picture is <sdRoot>campose_<id>.ppm (400x240 P6).
 * e/a        eye and look-at point; u  world direction that points to the TOP of the picture. All in original world
 *            coordinates, which are the port's world coordinates (tools/refcap_campose_check.py).
 * tanx/tany  tangents of the half angles of the whole picture, horizontal and vertical, independent of each other.
 *            A NEGATIVE tanx writes the picture mirrored left to right (the render itself is unchanged).
 * car        the original car record matrix rows right, up, back, position (+0x00, +0x10, +0x20, +0x30, three floats each).
 *            Without it the player car is not drawn. Wheel steer and spin are zero, ride height is the settled port car's.
 * brake=1    optional last token of a pose line that has a car: the posed car's brake pedal is held (car record +0x210 = 1.0,
 *            the sim's copy too) before the road effects are posed, as in every reference capture (tools/refcap_probe.lua.txt
 *            hold_brake). Without it the pedal is 0 and the brake lamps are off. brake=0 is the default.
 *            renderCarPrimeLamps then snaps the lamp fades to the record, so the first pose already shows the final lamp
 *            colour (a pose without a car clears them).
 * A posed frame has no HUD, dashboard, rear mirror, opponents, skid marks or tyre smoke; it draws the posed car's road
 * shadow, lit lamps (night / Fog 2) and night headlight beam, plus rain streaks when rain >= 2 (T5, X2, 12 Dec).
 * Each picture also logs "CAMPOSE written id=... city_corners=... transparent=... car=0|1" (what was submitted for it).
 * A request with render_test.txt beside it, or a race that read any render_exp.txt, is refused.
 * Success: msr.log has "CAMPOSE done poses=N written=N" (N = poses in the request) and "SUMMARY reason=clean". Any
 * "CAMPOSE ERROR" line is a failure; a refused request ends with poses=0 written=0. */

#define QA_CAMPOSE_MAX 128

/* At boot. True when a request file exists: the caller then skips the frontend. Sets assetRoot to the selected pack. */
bool qaCamposeBoot(const char *sdRoot,char *assetRoot,size_t assetRootSize);
/* True while a request is being served: lock audio as for any automated run. */
bool qaCamposeActive(void);
void qaCamposeSceneDate(CityDate *date);
/* A car=NAME paint=N request: the folder of vehicles/ that holds it (valid after boot), and the check that the vehicle
 * the game loaded from it is that car and paint (NULL = ok, else the load error text; logs CAMPOSE ERROR). */
bool qaCamposeCarRequested(void);
const char *qaCamposeCarSlug(void);
const char *qaCamposeCarVerify(const char *vehicleId,const char *paintSlot);
/* Resolves the folder once the circuit is known (its manifest circuit_id, e.g. "PACIFIC 04"). False: not in the pack. */
bool qaCamposeCarResolve(const char *circuitId);
/* The sky texture name the race chose (SkyCPV), replaced by the request's sky= when it has one. */
void qaCamposeSky(char name[8]);
/* Weather levels from the request header (0..5 rain, 0..2 fog; 0 when inactive or omitted). */
int qaCamposeRain(void);
int qaCamposeFog(void);

/* Once per frame, on the described frame and before it is prepared: sets the requested camera and lens and takes out
 * what a pose does not show. params is NULL when the pack gave no usable parameters, body or collision grid.
 * renderExperiment: the game read a render_exp.txt for this race, so the request is refused.
 * False: every pose is written, leave the race loop. */
bool qaCamposeFrame(RenderFrame *scene,const VehicleCarParams *params,const ContactBody *body,const CollisionGrid *grid,
                    bool renderExperiment);
/* Inside the frame, before it is drawn: writes the picture when the pose has settled, and logs what was submitted for it. */
void qaCamposeCapture(void);
#endif
