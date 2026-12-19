#ifndef MAIN_STATE_H
#define MAIN_STATE_H
/* State and helpers shared by main.c, race_restart.c, race_report.c, race_tick.c and race_load_session.c (queue C2). Definitions: main_state.c. */
#include <time.h>
#include "citytime.h"
#include "scenery_path.h"
#include "build_id.h"
#include "drive_aipath.h"
#include <3ds.h>
#include <citro3d.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "portmath.h"
#include "race.h"
#include "route.h"
#include "collision.h"
#include "collision_body.h"
#include "diag.h"
#include "lifecycle.h"
#include "soak.h"
#include "gpuprobe.h"
#include "scene_fog.h"
#include "fog_race.h"
#include "effects_world.h"
#include "vehicle_groundcolour.h"
#include "event.h"
#include "event_kind.h"
#include "event_bonus.h"
#include "cheats_rules.h"
#include "quick_race.h"
#include "ghost_replay.h"
#include "asset_hash.h"
#include "asset_packet_read.h"
#include "kudos_asset.h"
#include "kudos_inputs.h"
#include "event_kudos.h"
#include "kudos_position.h"
#include "hud_race.h"
#include "ai_race.h"
#include "ai_opponents.h"
#include "drive_replay.h"
#include "vehicle_sim.h"
#include "tick_capture.h"
#include "camera.h"   /* retail race chase camera 0x8c0780b4 (lanes/3.5) */
#include "camera_race.h"
#include "camera_3ds.h"
#include "audio_player.h"
#include "audio_reception.h"
#include "audio_cd_save.h"
#include "audio_stereo_ui.h"
#include "race_radio.h"
#include "race_cars.h"
#include "car_pack.h"
#include "menus_3ds.h"
#include "menus_profile.h"
#include "controls.h"
#include "dash_3ds.h"
#include "idle_shader.h"
#include "msr_lang.h"
#include "msr_lang_3ds.h"
#include "settings_msr.h"
#include "frontend_session.h"
#include "frontend_audio.h"
#include "audio_settings.h"
#include "session_record.h"
#include "residency.h"
#include "scene_clock.h"
#include "asset_config.h"
#include "render_load.h"
#include "render_car.h"
#include "render_city.h"
#include "render_course.h"
#include "render_frame.h"
#include "qa_campose.h"
#include "render_interp.h"
#include "packstamp.h"
#include "dash_objective.h"
#include "results_hold.h"
#include "event_session.h"
#include "event_distance.h"
#define ASSET_ROOT g_sceneRoot
/* P1 perf lab (docs/cards/P1-perf-lab.md): "lab" in render_exp.txt makes the next race the scripted perf-lab drive over
 * these configurations ("ticks=N" overrides 600). */
#define LAB_CONFIGS 11
/* QA camera sweep: sdmc:/3ds/msr3ds/camdebug.txt holds "fovDegrees view" lines; the race cycles through them every 40 frames and writes camdbg_N.ppm and prints the label. Absent file = off. */
#define CAMDBG_MAX 12
/* Item 2.3: route_guard wrong-way counter for the player (MSR.BIN LOOP B, after the lap gate).
 * Progress is the player's distance along the route, tracked with a sliding window
 * (the retail A+0x38 needs the AI tracker, not wired). Axis car+0x20 uses the same basis as the
 * Kudos call (-sin,-cos), which opposes the port's motion (sin,cos): so driving forward against
 * the route counts and reversing along it does not. INF per lanes/2.3 README, unverified. */
#include "route_guard.h"
#define WW_STATIONS_MAX 1024
#define WW_LOST_TICKS 60   /* 2 s at 30 Hz without a projection: forget the window and re-seed */
#define RESIDENCY_MARK(phase) do { \
	diagProgress(); \
	residencyMark(&residencyClock,(phase),svcGetSystemTick(),linearSpaceFree()); \
} while (0)
#define RACE_EVENT_REL_BYTES 48   /* a race file name relative to a pack, such as events/R000_C0.bin */

typedef struct {
	unsigned nextGate, laps;
	int32_t finishMs;
	EventGateTouch touch;
	bool started, finished;
} OpponentGateProgress;
enum {
	SESSION_ERROR = -1, SESSION_FRONTEND, SESSION_EXIT,
	SESSION_TICKS, SESSION_CHAPTER_COMPLETE, SESSION_APPLET_EXIT, SESSION_CLEANUP_ERROR,
	SESSION_LOAD_CANCELLED, SESSION_NEXT_STAGE, SESSION_RELOAD_STAGE
};
typedef enum { QA_REPLAY_DISABLED, QA_REPLAY_DEFAULT, QA_REPLAY_PREVIEW_150MS, QA_REPLAY_STEER_LIMIT_30 } QaReplayProfile;
typedef struct { bool firstFrame, consoleHud, vehicleView; } QaDisplay;
typedef struct {
	unsigned ticks, fullThrottle, fullThrottleBelowTarget, brake, coast;
	unsigned preview, previewPedal, steerClipped, dynamicSteerClipped, speedCap;
	float entrySpeed, peakSpeed, profileSum, targetSum, maxPreviewDrop;
} QaReplaySector;
/* Session counters that raceSession collects for its end-of-session reports. Filled once, after the frame loop. */
typedef struct {
	bool vehicleView;
	unsigned reducedSceneFrames;
	FrameStats frame;
	CityStats city;
	CarStats cars;
	/* render_test.csv footer only */
	const Race *race;
	bool eventTest;
	unsigned renderTestFrame, framebufferCaptures, groundQueries, groundMisses, driveSteps, driveContacts, driveMisses;
	unsigned bodyQueries, bodyQueryFailures, bodyOverlapSteps, bodyPeakOverlapReferences;
	float wheelTravel, replayLane;
} RaceTotals;
/* The window in which a chapter race is being timed. */
typedef enum { TIMING_ARMED, TIMING_ACTIVE, TIMING_CLOSED } RaceTimingWindow;
/* What the per-tick and per-frame hooks of raceSession share. Filled once, just before the frame loop. Pointers lead to
 * locals of raceSession that change inside the loop (or are read after it); plain members are fixed for the whole loop,
 * except those marked "hook state", which only the hooks use. A feature adds its state here and one call in the loop:
 *   frame:  raceReadInput, raceDashboardInput, [menus, restart],
 *   tick:   raceTickBegin, raceTickVehicle, raceTickCounters, raceTickRules, raceTickCaptureAppend,
 *   frame:  raceAudioFrame, raceCommitFinish, raceCameraPose, [fill a RenderFrame; render_frame draws it], raceHudRefresh.
 * raceTickVehicle calls raceTickCaptureInput, raceTickOpponentOrder, raceTickSounds, raceTickCamera and
 * raceTickEngineSound. */
typedef struct {
	/* the session */
	Race *race;
	const AssetConfig *assets;
	const RaceLoadControl *load;
	bool assetsReady, cityReady;
	int benchmarkRace;
	bool renderTest, eventTest, glassTest;
	const char **runError;        /* why the race stopped; set by a hook that returns false */
	bool labRun;                  /* P1 perf lab drive: the pad does not reach the car */
	float replayLane;
	FILE *renderLog;
	/* race identity and timing window */
	const unsigned *frameNo, *attempt;
	int raceIndex;
	bool ordinaryChapter, timeAttack;
	const bool *raceTimingEnabled;
	bool *selectionTimingPending;
	RaceTimingWindow *timingWindow;
	bool *timingFinished;
	/* rules and the finished-race record */
	const MenusEvent *timedEvent;
	unsigned expectedOpponents;
	uint32_t eventPacketHash, carMeshHash;
	/* camera */
	const bool *highCamera;
	unsigned *groundQueries, *groundMisses;
	/* drive counters, read by the drawing and the end-of-session reports */
	float *wheelTravel, *wheelSteer;
	unsigned *driveSteps, *driveContacts, *driveMisses;
	unsigned *bodyQueries, *bodyQueryFailures, *bodyOverlapSteps, *bodyPeakOverlapReferences;
	/* tick capture and QA replay (null or empty in play); the restart path clears the replay counters */
	TickCapture *capture;
	DriveReplaySim *qaReplay;
	bool *qaReplayFailed;
	unsigned *qaReplayTicks, *qaReplayContactTicks, *qaReplayGroundLostTicks;
	QaReplaySector *qaSector;
	GatePoint qaDriveStart;       /* hook state */
	bool qaFirstMotionLogged;     /* hook state */
	/* sound */
	RaceRadio *radio;
	int countdownBank, rainBank, cityAudioNight;
	int32_t cityAudioGmt;
	CityDate *cityAudioDate;
	float cityAudioWarmup;        /* hook state */
	const AudioReverbTable *reverb;
	AudioReceptionState *reception;
	/* bottom-screen HUD (hook state; raceSession resets the clocks after a suspend): frame-rate count, redraw clock,
	 * D-pad up diagnostics overlay */
	unsigned frames;
	float fpsTime, hudTime;
	bool livePanel;
	u64 markUntil;
	DashTrace frameTrace;
	bool overlay;
	unsigned *nightLift;   /* session preference, NULL outside interactive night races */
} RaceCtx;
/* One frame's pad and touch input. */
typedef struct {
	u32 held, pressed;
	ControlsFrame ctl;
	int touchX, touchY;   /* -1: no new touch on the bottom screen */
} RaceInput;
/* One simulation update: what its stages hand to each other. Not zeroed; each member is set by the stage that owns it. */
typedef struct {
	float oldX, oldZ, oldYaw;
	GatePoint previous;   /* car position before the update */
	bool trackOpponentGates;
	GatePoint opponentPrevious[RACE_CARS_MAX];
	unsigned long long dispatchBefore;   /* tick capture */
	VehicleSimState st;
	uint16_t simFlags;
	int16_t simClass;
} RaceStep;
/* Sound banks and city sound settings that the frame loop needs. Filled by raceLoadAudio. */
typedef struct {
	int rainBank, countdownBank, cityAudioNight;
	int32_t cityAudioGmt;
	CityDate cityAudioDate;
	AudioReverbTable reverb;
	AudioReceptionState reception;
} RaceSounds;
/* What raceSession keeps from the scoring input: the event row of a timed run, and for benchmark runs the packet. */
typedef struct {
	const MenusEvent *timedEvent;
	const char *rel;   /* the file the input came from */
	char namedRel[RACE_EVENT_REL_BYTES+2];
	u8 packet[KUDOS_ASSET_PACKET_BYTES];
} RaceKudosInput;

extern Lifecycle g_lc;
extern char g_assetRoot[ASSET_ROOT_BYTES];
extern char g_sceneRoot[sizeof g_assetRoot];
extern RenderExpFile g_exp;
extern char g_labLine[48];
extern Route selectedRoute;
extern CollisionGrid collisionGrid;
extern ContactBody vehicleContactBody;
extern bool bodyRequested;
extern bool bodyReady;
extern bool cityDriving;
extern bool eventRequested;
extern bool eventReady;
extern EventConfig eventConfig;
extern RaceEvent cityEvent;
extern EventSetup eventSetup;
extern EventKind cityKind;
extern int32_t selectedEventTargetMs;
extern KudosContext cityKudosContext;
extern EventKudos cityKudos;
extern EventKudos timedRunStageStart;
extern EvDistance cityDistance;
extern EventSession cityEvs;
extern unsigned opponentReleaseTick;
extern KudosContext timedRunSeriesContext;
extern bool timedRunSeriesScoringReady;
extern bool kudosRequested;
extern bool kudosReady;
extern const uint8_t *kudosDriverRecords;
extern int32_t kudosDriverCount;
extern float rankProgress[RACE_CARS_MAX];
extern int rankPlayerLast;
extern MenusPack fePack;
extern MenusFlow feFlow;
extern FsessStore feStore;
extern bool frontendActive;
extern bool g_qaAutopilot;
extern bool g_dashUi;
extern bool g_dashPage;
extern ControlsConfig g_ctlCfg;
extern ControlsState g_ctlState;
extern bool g_soundOn;
extern DashMenuLayout g_raceMenuLayout;
extern VehicleCarParams vehicleParams;
extern VehicleSim vehicleSim;
extern CamChase retailCam;
extern CamObj retailCamObjs[CAM_PLAYERS];
extern bool retailCamReady;
extern int retailCamWantView;
extern bool retailCamLookBack;
extern bool simAvailable;
extern bool simActive;
extern float simDrawOffset;
extern VehicleGroundGrid raceGround;
extern WallQueryGrid raceWallQuery;
extern RaceCars raceCars;
extern bool opponentsActive;
extern bool opponentPairs;
extern int opponentSpecCount;
extern int opponentInitialCars;
extern RaceOpponentSpec opponentSpecs[RACE_CARS_MAX-1];
extern AiField aiField;
extern AiPath aiPath;
extern uint8_t *aiPathBuffer;
extern bool aiPathReady;
extern Route driveAiRoute;
extern float opponentTravel[RACE_CARS_MAX];
extern int32_t opponentStateNextMs;
extern OpponentGateProgress opponentProgress[RACE_CARS_MAX];
extern int opponentGateDirection[3];
extern float opponentGateStation[3];
extern bool opponentGatesMapped;
extern uint8_t wwCar[RG_CAR_SIZE];
extern float wwStation;
extern float wwProgress;
extern bool wwHave;
extern float wwStations[WW_STATIONS_MAX+1];
extern unsigned wwStationsCount;
extern unsigned wwLost;
extern unsigned residencySessions;
extern ResidencyClock residencyClock;
extern uint32_t selectionResumeCount;
extern FILE *audioCsv;
extern const char *sessionError;
extern char stageLoadError[80];
extern ResultsHold g_resultsHold;

static inline const char *AP(const char *relative) { return rootAsset(ASSET_ROOT,relative); }
static inline const char *baseAsset(const char *relative) { return rootAsset(g_assetRoot,relative); }
static inline void assetPath(char *out,size_t size,const char *relative)
{
	assetPathFrom(ASSET_ROOT,out,size,relative);
}

bool dashboardSoundAvailable(void);
void retailCamRestart(void);
void retailCamTick(bool finished);
bool readCityAudioDate(CityDate *date);
void wrongWayTick(float x0,float z0,float x1,float z1,float yaw);
bool eventVersus(void);
int32_t eventRequestValue(int handicapSec);
EvsGrid eventGrid(unsigned expected);
void sessionEventScore(void);
void sessionCommit(bool abandoned);
const char *prepareRaceCollisionLookups(VehicleSimConfig *config);
void stepOpponentGates(const GatePoint previous[RACE_CARS_MAX], unsigned attempt);
void logOpponentProgress(unsigned attempt,int raceIndex,bool playerFinished);
void updateRaceObjective(const MenusLaunch *launch,bool timeAttack,char *text,size_t capacity);
void logOpponentState(void);
bool hostSimFail(const char *what);
const char *restartCityDrive(Race *race,float routeStartY,bool enteringStage,bool isRestart);
void drawHud(const Race *race, float fps, const AssetConfig *assets, bool assetsReady, bool cityReady, bool inspectCity, bool nativeControls);
const char *loadVehicleParamsFile(const char *path,VehicleCarParams *params,uint32_t *hash);
void loadOpponentPath(void);
void audioDiagLine(const char *text);
void audioCsvLine(const char *text);
TickCaptureState captureRaceState(const VehicleSimState *state);
const char *collisionGridError(CollisionLoadResult result);
void observeQaReplayTick(QaReplaySector *s,const DriveReplaySimObservation *observation, VehicleSimPad pad,float before,float after);
void logQaReplaySector(const QaReplaySector *s,unsigned attempt,unsigned crossing,float exitSpeed);
const char *loadRaceAssets(AssetConfig *assets,const char *baseRoot,bool frontend,const char *circuit, const CityDate *rtc,char *sceneRoot,char *vehicleRoot,size_t rootSize);
const char *loadRaceRoof(AssetConfig *assets,const char *circuit,bool wet,char *vehicleRoot,size_t rootSize);
bool chapterPacketIdentity(const EventSetup *setup,const MenusLaunch *launch);
bool chapterPacketRules(const EventConfig *config,const MenusLaunch *launch);
void raceLogRenderTotals(const RaceTotals *t);
void raceWriteRenderFooter(FILE *renderLog,const RaceTotals *t);
void raceHudRefresh(RaceCtx *c,float *fps,bool inspectCity,bool drawScene);
bool raceReadInput(RaceInput *input,int benchmarkRace,unsigned frameNo,bool labRun,bool *labAbort);
void raceDashboardInput(RaceCtx *c,RaceInput *input,bool *doRestart,bool *inspectCity,bool *inspectRoute, const char **reportReason);
void raceAudioFrame(RaceCtx *c,const VehicleSimState *player,bool raceMenuFrame,unsigned frameNo);
void raceTickRules(RaceCtx *c,RaceStep *s);
bool raceTickCaptureAppend(RaceCtx *c,RaceStep *s);
void raceTickCamera(void);
bool raceTickVehicle(RaceCtx *c,RaceStep *s,const RaceInput *input,bool doRestart,float *steer,float *pedal, float tickStep);
void raceTickBegin(RaceCtx *c,RaceStep *s,float *steer,float *pedal);
void raceTickCounters(RaceCtx *c,const RaceStep *s,float steer);
bool raceCommitFinish(const RaceCtx *c);
RenderTickState raceTickState(const RaceCtx *c);
void raceCameraPose(const RaceCtx *c,const RenderDrawState *seen,const RaceInput *input,bool inspectCity, bool inspectRoute,float inspectAngle,float routeDistance,float *carY,C3D_FVec *eye,C3D_FVec *at);
bool raceLoadAudio(RaceSounds *out,RaceLoadControl *load,bool audioTestRun,const char *circuitId,const char *vehicleRoot,RaceRadio *radio);
RaceLoadStatus raceCheckLaterStages(const MenusLaunch *launch,const CityDate *sceneDate,RaceLoadControl *load, const char **error);
RaceLoadStatus raceLoadSky(const AssetConfig *assets,const char *skyMeshPath,RaceLoadControl *load, bool *cacheRangesReady,const char **error);
void raceLoadKudos(RaceKudosInput *out,bool namedRace,const char *eventRel,uint32_t eventPacketHash,uint32_t carMeshHash, bool meshOk,int benchmarkRace,const char *carId);
RaceLoadStatus raceLoadVehicleAndOpponents(const AssetConfig *assets,const char *vehicleRoot, bool meshOk,unsigned expectedOpponents,const char *eventRel,uint32_t *eventPacketHash, uint32_t *paramsHash,bool *paramsLoaded,RaceLoadView *view,RaceLoadControl *load,const char **error);
void raceOpenDashboard(RaceLoadView *loadView,bool audioTestRun,bool consoleHud,bool labRun);
void raceWriteRenderHeader(FILE *renderLog,bool eventTest,bool glassTest);

/* X1 / X2 state moved here by the C2 split */
extern QrFieldPlan qrPlan;
extern QrDemoPlan demoPlan;
extern bool demoActive;
extern float demoElapsedSec;
extern bool ghostActive;
extern GhostReplay ghostLoaded;
extern GhostReplay ghostRec;
extern bool ghostPlayActive;
extern int32_t ghostBestLapMs;
extern char ghostSavePath[256];
extern unsigned ghostLastLaps;
extern bool ghostLapStarted;
extern CheatsState raceCheats;
void syncCheatsFromFlow(void);
bool readGhostFromDisk(GhostReplay *g, const char *path);
size_t writeGhostToDisk(const GhostReplay *g, const char *path);
void startGhostPlayback(VehicleSim *sim);

/* F3 (console log of 12 Dec): per-tick sub-stage times of the sim stage; one SIMHITCH line when a frame's sim stage is slow. */
enum {SIMSUB_BEGIN,SIMSUB_VEHICLE,SIMSUB_SOUNDS,SIMSUB_CAMERA,SIMSUB_ENGINE,SIMSUB_OPPSOUND,SIMSUB_EFFECTS,SIMSUB_RULES,SIMSUB_COUNT};
extern double simSub[SIMSUB_COUNT];
#define SIMSUB(i,stmt) do{const u64 t_=svcGetSystemTick();stmt;simSub[i]+=(double)(svcGetSystemTick()-t_)*1000.0/SYSCLOCK_ARM11;}while(0)
void raceSimHitchReport(unsigned frame,long clock);

#endif
