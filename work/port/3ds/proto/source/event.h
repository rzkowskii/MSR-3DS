#ifndef MSR_EVENT_H
#define MSR_EVENT_H

#include <stdbool.h>
#include <stdint.h>
#include "asset_packet.h"
#include "gate.h"
#include "race_start.h"
#include "route.h"

#define EVENT_MAX_LAPS 32
#define EVENT_NO_TIME 36000000

typedef struct {
    uint32_t laps, targetMs, countdownMs, blanks, routeHash;
    float refresh;
    GatePoint spawn, headingPoint;
    GatePoint gates[3][2];
} EventConfig;

typedef enum { EVENT_COUNTDOWN, EVENT_APPROACH, EVENT_RACING, EVENT_RESULTS } EventPhase;
typedef struct {
    EventConfig config;
    EventPhase phase;
    unsigned phaseTicks, nextGate, completed, split;
    int32_t clock, startMs, lastMs, bestMs, crossingMs;
    /* Cumulative times indexed total, split 2, split 1. Unrestricted races
     * retain the latest 31 completed laps and the current lap. */
    int32_t times[EVENT_MAX_LAPS][3];
    unsigned crossings;
    /* Native start timing (race_start.c): TIMER clock, go flag, HUD state. */
    RaceStart start;
} RaceEvent;

bool eventLoad(EventConfig *config, const char *path, const char *routePath);
void eventRestart(RaceEvent *event, const EventConfig *config);
bool eventCanDrive(const RaceEvent *event);
/* Number of retained completed rows. In a live lap this also indexes the scratch row. */
unsigned eventCompletedLapRows(const RaceEvent *event);
/* Return the direction and forward distance along the route of a unique
 * finite gate crossing. Zero leaves station unchanged. */
int eventGateRouteDirection(const GatePoint gate[2], const Route *route, float *station);
/* Compute a gate timestamp using the common race clock, without changing
 * the caller's per-car gate cursor. A miss leaves crossing unchanged. */
GateHit eventGateCrossing(const EventConfig *config, unsigned nextGate, int32_t clock,
                       const GatePoint *previous, const GatePoint *current, int32_t *crossing);
typedef struct {
    int32_t crossingMs;
    bool pending;
} EventGateTouch;
/* Pass one touch per car and clear it if the expected gate or position is reset.
 * A finite rear-side touch is credited at its original timestamp only after
 * forward departure. Stopping on the line preserves it. Retreat or drift clears it. */
bool eventGateForwardStep(const EventConfig *config, unsigned gate, int direction, int32_t clock,
                          const GatePoint *previous, const GatePoint *current,
                          EventGateTouch *touch, int32_t *crossing);
/* One simulation tick, after final collision-resolved movement. Returns true
 * for an admitted gate crossing. At most one ordered gate per tick. */
bool eventStep(RaceEvent *event, const GatePoint *previous, const GatePoint *current);
/* The two parts of eventStep, for rules that run after GO and before gates. */
void eventAdvanceStart(RaceEvent *event);
bool eventStepGates(RaceEvent *event, const GatePoint *previous, const GatePoint *current);
/* Countdown digit the original HUD 0x8c07afb6 draws now: 3, 2, 1, or 0 (nothing or GO). */
unsigned eventCountdown(const RaceEvent *event);
/* Full HUD for player 0 (digit -1 none, 0 GO, sound id on the frame a digit appears); advances HUD state. */
RaceStartHud eventStartHud(RaceEvent *event);

/* Packet v2 (192 bytes, version word 2): bytes 0..127 exactly as v1 (bytes
 * 32..55 hold StartPos a/b), then the selected static race record and the
 * RaceStartPos block. Layout: qa/integration/ROUTES-EVENTS-WIRE.md. */
#define EVENT_PACKET_V1 128
#define EVENT_PACKET_V2 192
#define EVENT_SETUP_HAS_RACESTART 1u
#define EVENT_SETUP_SPAWN_OVERRIDE 2u /* base+0x2ee0 != 0 (meaning UNKNOWN); builders write 0 */
#define EVENT_SETUP_FLAGS (EVENT_SETUP_HAS_RACESTART|EVENT_SETUP_SPAWN_OVERRIDE)
#define EVENT_MAX_CIRCUITS 16
#define EVENT_MAX_OPPONENTS 32

typedef enum { EVENT_SPAWN_STARTPOS=0, EVENT_SPAWN_RACESTARTPOS=1 } EventSpawnBlock;

typedef struct {
    uint8_t version, mode, subtype, circuitIndex, circuitCount, rain, fog, failDamage;
    int32_t chapter, raceIndex, slowMs, maxOvertake, requested;
    float param;              /* static race +0x1c: CHALLENGE Speed/Distance/Overtake */
    uint32_t opponentCount, flags;
    EventSpawnBlock spawnBlock;
    GatePoint startPos[2], raceStartPos[2];
} EventSetup;

/* Spawn block chooser, original 0x8c0c86c4 (sole caller: car placement
 * 0x8c03ad94). mode is the live mode (base+0xd8). */
EventSpawnBlock eventSpawnBlock(unsigned mode, bool hasRaceStart, bool spawnOverride);
/* Loads a v1 or v2 packet; setup may be NULL. A v1 packet yields a HOTLAP
 * FASTEST single-circuit setup with StartPos only. Transactional: nothing is
 * written on failure. config->spawn/headingPoint are the chosen block. */
bool eventLoadSetup(EventConfig *config, EventSetup *setup, const char *path, const char *routePath);
/* Use the available fingerprint from the already parsed route. If supplied,
 * packetHash receives the FNV-1a of the accepted event bytes on success. */
bool eventLoadSetupForRoute(EventConfig *config, EventSetup *setup, const char *path,
                           const RouteFingerprint *fingerprint, uint32_t *packetHash);
/* Inspect the optional packet even when the scene has no usable fingerprint.
 * In that case a packet can be absent or unusable, but cannot be admitted. */
AssetPacketStatus eventReadForRoute(EventConfig *config, EventSetup *setup, const char *path,
                                   const RouteFingerprint *fingerprint, uint32_t *packetHash);
/* Construct a solo Time Attack (zero laps) or Quick Race (positive laps)
 * from route-bound timing geometry. Only a missing dedicated packet allows
 * the legacy timing packet. Hashes describe the admitted bytes. */
AssetPacketStatus eventReadCourseForRoute(EventConfig *config, EventSetup *setup,
                                         const char *path, const char *legacyPath,
                                         const RouteFingerprint *fingerprint, unsigned mode, unsigned laps,
                                         uint32_t *packetHash, bool *usedLegacy);

#endif
