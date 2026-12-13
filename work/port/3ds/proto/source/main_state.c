#include "main_state.h"

/* Definitions of the state declared in main_state.h. */
Lifecycle g_lc;   /* item 6.3: apt suspend/sleep state */
/* Asset root chosen by the frontend: SD_ROOT or SD_ROOT "circuits/<AREA_NN>/". */
char g_assetRoot[ASSET_ROOT_BYTES] = SD_ROOT;
char g_sceneRoot[sizeof g_assetRoot] = SD_ROOT;
/* render_exp.txt of this session; the perf lab overwrites its switches with each configuration. */
RenderExpFile g_exp;
char g_labLine[48];   /* bottom-screen line while the lab runs */
Route selectedRoute;
CollisionGrid collisionGrid;
ContactBody vehicleContactBody;
bool bodyRequested,bodyReady;
bool cityDriving;
bool eventRequested,eventReady;
EventConfig eventConfig;
RaceEvent cityEvent;
EventSetup eventSetup;
EventKind cityKind;
int32_t selectedEventTargetMs;
KudosContext cityKudosContext;
EventKudos cityKudos;
EventKudos timedRunStageStart;
EvDistance cityDistance;   /* D+0x30, D+0x230 for the CAR CHALLENGE writer (event_distance.c) */
EventSession cityEvs;   /* the Chapter event across its circuits (event_session.c) */
unsigned opponentReleaseTick;   /* countdown tick an opponent left before the player (ONE ON ONE) */
KudosContext timedRunSeriesContext;
bool timedRunSeriesScoringReady;
bool kudosRequested,kudosReady;
/* Kudos contact "progress" = player race position D+0x1f4 (0-based) from the race-order tracker
 * 0x8c07e900 (aiRaceOrderUpdate, AiRankWorld.drivers). NULL until opponents wire that tracker:
 * solo races then pass 0, which is the retail value (lanes/4.4/README.md). */
const uint8_t *kudosDriverRecords;
int32_t kudosDriverCount=1;
/* Race order, rubber band and finishing places come from the original AI's driver records (ai_race.h). */
float rankProgress[RACE_CARS_MAX];   /* for the OPPONENTS state line */
int rankPlayerLast=-1;
/* Frontend + SD profile (qa/MENUS.md, qa/SAVES.md, qa/integration/FRONTEND-SAVES-WIRE.md).
 * They live for the whole process; everything below them is per race session. */
MenusPack fePack;
MenusFlow feFlow;
FsessStore feStore;
bool frontendActive;
/* AZ (QA only): qa_autopilot.txt on the SD root keeps the frontend + dashboard but lets the scripted route
 * driver (driveReplayInput) steer the player at the native tick rate. Absent on real cards: no effect. */
bool g_qaAutopilot;
/* UX1: bottom-screen page (true = citro2d dashboard, false = debug console), control map and the player sound toggle. */
bool g_dashUi, g_dashPage;
ControlsConfig g_ctlCfg;
ControlsState g_ctlState;
bool g_soundOn;
DashMenuLayout g_raceMenuLayout;
/* Native handling (vehicle_sim.c, qa/VEHICLE-SIM.md), the only physics of the game: a drive it cannot run is refused with
 * the reason (queue C4). simAvailable: car parameters, body, route, collision and a start from the event or, without an
 * event, from the route are loaded. simActive: the last vehicleSimInit succeeded. */
VehicleCarParams vehicleParams;
VehicleSim vehicleSim;
/* Retail chase camera state (lanes/3.5/README.md). One player, car slot 0. */
CamChase retailCam;
CamObj retailCamObjs[CAM_PLAYERS];
bool retailCamReady;
int retailCamWantView=2;      /* retail view preset 0..4, chosen in camera_race.c */
bool retailCamLookBack;       /* look-back held: retail negates the eye z offset */
bool simAvailable,simActive;
float simDrawOffset;   /* settled car record height above the ground: the mesh origin is at tyre contact level (mesh min y = 0) */
/* Both indexes borrow collisionGrid and are shared across cars and attempts in one race session. */
VehicleGroundGrid raceGround;
WallQueryGrid raceWallQuery;
/* Opponents come from a named race stage's roster (ai_opponents.c); a standalone run may have the developer roster.
 * Car 0 of raceCars is vehicleSim; opponents are AI-type records (+0x418 = 0) driven by the original AI (ai_race.c).
 * One raceCarsTick replaces vehicleSimTick and runs the 0x8c03bad4 order for every car. */
RaceCars raceCars;
bool opponentsActive,opponentPairs=true;
int opponentSpecCount;
int opponentInitialCars=-1; /* Admitted cars including player, or -1 before roster initialization. */
RaceOpponentSpec opponentSpecs[RACE_CARS_MAX-1];
AiField aiField;   /* what opponentSpecs points into */
AiPath aiPath;
uint8_t *aiPathBuffer;
bool aiPathReady;
Route driveAiRoute;   /* MSRDRIVE1 only: the AI race line as a Route (drive_aipath.h) */
float opponentTravel[RACE_CARS_MAX];
int32_t opponentStateNextMs;        /* race clock of the next "OPPONENTS state" log line */
OpponentGateProgress opponentProgress[RACE_CARS_MAX];
int opponentGateDirection[3];
float opponentGateStation[3];
bool opponentGatesMapped;
uint8_t wwCar[RG_CAR_SIZE];
float wwStation,wwProgress;
bool wwHave;
float wwStations[WW_STATIONS_MAX+1];
unsigned wwStationsCount, wwLost;
/* Load/teardown timing per race session (parity 2.5, lanes/2.5/README.md): msr.log RESIDENCY lines. */
unsigned residencySessions;
ResidencyClock residencyClock;
uint32_t selectionResumeCount;
FILE *audioCsv;
const char *sessionError;
/* The frontend keeps this message after raceSession returns. */
char stageLoadError[80];
ResultsHold g_resultsHold;

/* X1 / X2 state moved here by the C2 split */
CheatsState raceCheats = {
	.baseYScale = CHEATS_PROJ_YSCALE_NTSC, .projYScale = CHEATS_PROJ_YSCALE_NTSC,
	.adjDist = CHEATS_ADJCAM_DIST_DEFAULT, .adjHeight = CHEATS_ADJCAM_HEIGHT_DEFAULT,
	.adjRigidity = CHEATS_ADJCAM_RIGID_DEFAULT
};
QrFieldPlan qrPlan;
QrDemoPlan demoPlan;
bool demoActive;
float demoElapsedSec;
bool ghostActive;
GhostReplay ghostLoaded;
GhostReplay ghostRec;
bool ghostPlayActive;
int32_t ghostBestLapMs;
char ghostSavePath[256];
unsigned ghostLastLaps;
bool ghostLapStarted;



