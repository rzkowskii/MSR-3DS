#ifndef MSR_MENUS_FLOW_H
#define MSR_MENUS_FLOW_H
/* Frontend flow skeleton reproducing the retail page order of MSR (qa/FRONTEND-SAVE.md 1.2,
 * qa/MENUS.md). Pure C99 state machine: input is an abstract button mask per frame, output
 * is an action for main.c. No 3DS dependency (host-tested by tools/menus_test.c).
 *
 * Retail page -> state (function addresses are MSR.BIN, load base 0x8c010000):
 *   BOOT      FUN_8c010202 main          SPLASH  0x8c059cee (4 screens: 0x8c05a01c..0x8c05a0ec, V15)
 *   TITLE     FUN_8c05a6fa               ATTRACT FUN_8c01b054 timer, DEMOS.INI list
 *   MODE      FUN_8c05a6fa Game Mode Select
 *   HOME      FUN_8c058920               GARAGE  0x8c0560d8 -> FUN_8c0559de
 *   WELCOME   FUN_8c0af918 (street racing entry)
 *   CHAPTERS  FUN_8c0afcac / FUN_8c0afc36  EVENTS FUN_8c0af71e -> FUN_8c06902c
 *   CITY      FUN_8c0716a6 (Where to race?)  CIRCUITS  quick race FUN_8c0c1bd0 / time attack FUN_8c0c2334
 *   PRERACE   FUN_8c066b98, FUN_8c0678a0  RACE  race module table 0x8c10a910 (main.c)
 *   PAUSE     FUN_8c08376a, FUN_8c080f48, confirm FUN_8c0819f4
 *   RESULTS   FUN_8c0c35dc, FUN_8c0b18b2, unlocks FUN_8c0194ac
 *   OPTIONS   FUN_8c0585b8               RECORDS FUN_8c06cb4c / FUN_8c06daea */
#include <stdbool.h>
#include <stdint.h>
#include "menus_pack.h"
#include "car_options.h"

enum {
	MENUS_BTN_A = 1u << 0, MENUS_BTN_B = 1u << 1, MENUS_BTN_X = 1u << 2, MENUS_BTN_Y = 1u << 3,
	MENUS_BTN_START = 1u << 4, MENUS_BTN_SELECT = 1u << 5, MENUS_BTN_UP = 1u << 6,
	MENUS_BTN_DOWN = 1u << 7, MENUS_BTN_LEFT = 1u << 8, MENUS_BTN_RIGHT = 1u << 9,
	MENUS_BTN_L = 1u << 10, MENUS_BTN_R = 1u << 11
};

typedef enum {
	MENUS_BOOT, MENUS_SPLASH, MENUS_TITLE, MENUS_ATTRACT, MENUS_MODE, MENUS_HOME, MENUS_GARAGE,
	MENUS_WELCOME, MENUS_CHAPTERS, MENUS_EVENTS, MENUS_CITY, MENUS_CIRCUITS, MENUS_PRERACE,
	MENUS_RACE, MENUS_PAUSE, MENUS_RESULTS, MENUS_OPTIONS, MENUS_RECORDS, MENUS_SETTINGS,
	MENUS_CONFIRM, MENUS_RECORD_DETAIL, MENUS_PRACTICE_STAGES, MENUS_CONTROLS, MENUS_CAR_CHALLENGE,
	MENUS_CHEATS, MENUS_SAVE_SELECT, MENUS_PLAYER_DETAILS, MENUS_NAME_ENTRY, MENUS_FILE_SAVE, MENUS_SAVING,
	MENUS_ENDGAME, MENUS_CREDITS, MENUS_CAR_OPTIONS,
	MENUS_INTERNET, MENUS_SPEED_CAR, MENUS_SPEED_CITY, MENUS_TRIAL_CREATE, MENUS_TRIAL_SELECT,
	MENUS_STATE_COUNT
} MenusState;

typedef enum {
	MENUS_ACT_NONE, MENUS_ACT_START_RACE, MENUS_ACT_START_DEMO, MENUS_ACT_RESUME, MENUS_ACT_RESTART_RACE,
	MENUS_ACT_QUIT_RACE, MENUS_ACT_EXIT_APP,
	MENUS_ACT_SAVE_GAME,     /* HOME "SAVE GAME": main.c saves, then resumes the flow */
	MENUS_ACT_SAVE_SETTINGS, MENUS_ACT_NEXT_STAGE, MENUS_ACT_TOGGLE_CAMERA, MENUS_ACT_END_TIME_ATTACK,
	MENUS_ACT_DISCARD_CAR,   /* GARAGE "DISCARD CAR": main.c discards flow->discardSlot and saves */
	MENUS_ACT_CHEAT_AUTO,    /* CHEATS "AUTO": main.c applies 0x8c05cad4 unlock pass on live profile */
	MENUS_ACT_CHALL_SKIP,    /* PRERACE Car Challenge with CHALL on: award car directly into slot */
	MENUS_ACT_ADJCAM,        /* PAUSE custom camera parameter changed: apply preset 5 & blendAlt */
	MENUS_ACT_RESET_GHOST,   /* PAUSE GHOST ATTACK "Reset ghost car" (0x8c0ad1d4, E24) */
	MENUS_ACT_STEREO         /* Open the native CD/Radio player over Options. */
} MenusAction;

/* Menu sound cues for processed widget actions (qa/AUDIO.md, lanes/audio-assets-20261203/README.md "Menu samples and
 * action bindings"). Retail Chapter list: action 1/2 (cursor move) -> CURSORBANK program 0, action 5 (confirmed
 * selection) -> program 1. Raised only when the flow processed the action; never from raw buttons, never for a locked
 * or unavailable item. Only the Chapter list is evidenced, so only it raises cues. */
typedef enum { MENUS_CUE_NONE, MENUS_CUE_NAVIGATE, MENUS_CUE_SELECT } MenusCue;
#define MENUS_CUE_BANK_PROGRAM_NAVIGATE 0
#define MENUS_CUE_BANK_PROGRAM_SELECT 1

typedef enum { MENUS_CONFIRM_QUIT_GAME, MENUS_CONFIRM_ABANDON, MENUS_CONFIRM_QUIT_RACE,
               MENUS_CONFIRM_KNOWN_AS, MENUS_CONFIRM_NO_SAVE, MENUS_CONFIRM_OVERWRITE,
               MENUS_CONFIRM_JOKER, MENUS_CONFIRM_DISCARD_CAR } MenusConfirmKind;

/* The profile pages (retail screens 8 to 10), used only when profilePages is set. Items of the save
 * select page (0x8c0b674e): the six file cells (one SD save: only the first holds a file), the two
 * greyed page arrows and the three buttons. */
enum { MENUS_SAVE_CELL = 0, MENUS_SAVE_PREV = 6, MENUS_SAVE_NEXT, MENUS_SAVE_LOAD, MENUS_SAVE_CREATE,
       MENUS_SAVE_BACK, MENUS_SAVE_COUNT };
/* Player details (0x8c0c10b0); the name fields are numbered the same way. */
enum { MENUS_NAME_FIRST, MENUS_NAME_NICK, MENUS_NAME_LAST, MENUS_DETAILS_CONTINUE, MENUS_DETAILS_COUNT };
/* The name keyboard (0x8c0c07a0): 11 x 6, A-Z a-z 0-9 ! then SPC DEL END; END is focused first. */
enum { MENUS_KEY_COLS = 11, MENUS_KEY_ROWS = 6, MENUS_KEY_SPC = 63, MENUS_KEY_DEL, MENUS_KEY_END, MENUS_KEY_COUNT };
#define MENUS_NAME_MAX 11
/* File save (0x8c0703c0): PROCEED WITHOUT SAVE only after creating a game; FILE MANAGER is greyed. */
enum { MENUS_FILE_SAVE_GAME, MENUS_FILE_PROCEED, MENUS_FILE_MANAGER, MENUS_FILE_BACK, MENUS_FILE_COUNT };
/* What the caller has to do with the SD card (menus_profile.c); NONE once it is done. */
typedef enum { MENUS_PROF_NONE, MENUS_PROF_LOAD, MENUS_PROF_NEW, MENUS_PROF_SAVE, MENUS_PROF_PROCEED } MenusProfileRequest;
/* The file on the card, as the save select panel shows it. */
typedef struct {
	char first[13], nick[13], last[13];
	float kudos;
	uint32_t stamp[6];           /* hour, minute, second, day, month, year; all 0 = unknown */
} MenusFileSummary;
typedef enum { MENUS_SRC_CHAPTER, MENUS_SRC_QUICK, MENUS_SRC_TIMEATTACK } MenusSource;

/* Home page items in FUN_8c058920 order (SAVE GAME only when _DAT_8c1857ac == -1). */
typedef enum {
	MENUS_HOME_GARAGE, MENUS_HOME_STREET, MENUS_HOME_TIMEATTACK, MENUS_HOME_QUICK,
	MENUS_HOME_INTERNET, MENUS_HOME_SAVE, MENUS_HOME_OPTIONS, MENUS_HOME_QUIT, MENUS_HOME_COUNT
} MenusHomeItem;
typedef enum {
	MENUS_PAUSE_RESUME, MENUS_PAUSE_RESTART, MENUS_PAUSE_QUIT, MENUS_PAUSE_CAMERA, MENUS_PAUSE_COUNT,
	MENUS_PAUSE_CAM_DIST = MENUS_PAUSE_COUNT, MENUS_PAUSE_CAM_HEIGHT, MENUS_PAUSE_CAM_RIGIDITY,
	MENUS_PAUSE_ADJCAM_COUNT
} MenusPauseItem;
typedef enum { MENUS_WELCOME_CONTINUE, MENUS_WELCOME_BACK, MENUS_WELCOME_COUNT } MenusWelcomeItem;
typedef enum {
	MENUS_PRERACE_START, MENUS_PRERACE_BACK, MENUS_PRERACE_FREE_DRIVE,
	MENUS_PRERACE_COUNT,
	MENUS_PRERACE_QUICK_LAPS = MENUS_PRERACE_COUNT,
	MENUS_PRERACE_QUICK_TIME, MENUS_PRERACE_QUICK_WEATHER,
	MENUS_PRERACE_QUICK_OPP1, MENUS_PRERACE_QUICK_OPP2, MENUS_PRERACE_QUICK_OPP3,
	MENUS_PRERACE_QUICK_OPP4, MENUS_PRERACE_QUICK_OPP5,
	MENUS_PRERACE_QUICK_HANDICAP, MENUS_PRERACE_QUICK_DEMO,
	MENUS_PRERACE_QUICK_COUNT,
	MENUS_PRERACE_TA_GHOST = MENUS_PRERACE_FREE_DRIVE,
	MENUS_PRERACE_TA_STYLE, MENUS_PRERACE_TA_COUNT,
	MENUS_PRERACE_LIMIT_DOWN = MENUS_PRERACE_FREE_DRIVE,
	MENUS_PRERACE_LIMIT_UP, MENUS_PRERACE_TIMED_COUNT
} MenusPreraceItem;
typedef enum { MENUS_RESULT_CONTINUE, MENUS_RESULT_RETRY, MENUS_RESULT_COUNT } MenusResultItem;
typedef enum { MENUS_RESULT_SAVE_HIDDEN, MENUS_RESULT_SAVE_OK, MENUS_RESULT_SAVE_FAILED,
               MENUS_RESULT_SAVE_UNCHANGED } MenusResultSave;
typedef enum { MENUS_OPT_SETTINGS, MENUS_OPT_RECORDS, MENUS_OPT_DEMOS, MENUS_OPT_RADIO, MENUS_OPT_CHEATS, MENUS_OPT_BACK, MENUS_OPT_COUNT } MenusOptItem;
/* Options in the original's order (0x8c0585b8). CD/RADIO PLAYER needs a radio pack. The port's Controls
 * page is not an item of the original's list: X opens it (the original keeps controller settings inside SETTINGS). */
typedef enum {
	MENUS_SETTING_UNITS, MENUS_SETTING_TRANSMISSION, MENUS_SETTING_ABS,
	MENUS_SETTING_SOUND, MENUS_SETTING_SOUND_MODE, MENUS_SETTING_MENU_MUSIC,
	MENUS_SETTING_MAP, MENUS_SETTING_SCALE_MAP,
	MENUS_SETTING_CAMERA, MENUS_SETTING_MIRROR, MENUS_SETTING_MIRROR_DETAIL,
	MENUS_SETTING_FLYTHROUGH, MENUS_SETTING_TYRE_SMOKE,
	MENUS_SETTING_MUSIC_VOLUME, MENUS_SETTING_SFX_VOLUME, MENUS_SETTING_ENGINE_VOLUME,
	MENUS_SETTING_LAYOUT, MENUS_SETTING_TIMEZONE, MENUS_SETTING_SAVE, MENUS_SETTING_BACK, MENUS_SETTING_COUNT
} MenusSettingItem;
typedef struct {
	bool metric, manual, sound, absDisabled, mapHidden, highCamera;
	/* Retail MsrSettings fields (zero = retail new-profile default so partial initializers keep defaults). */
	bool mirror, mirrorLowDetail, flythroughOff, tyreSmokeOff, menuMusicOff, soundMono, scaleMap;
	uint8_t musicVolume, sfxVolume, engineVolume, controlLayout;
	uint8_t defaultCameraCode; /* 0 = legacy (highCamera ? 4 : 2); 1..6 = retail defaultCamera (-1..4) + 2 */
	int8_t homeTimeZone;   /* 0x8c1a4110: -11..+12, session RAM only (E22) */
} MenusSettings;
static inline int menusSettingsDefaultCamera(const MenusSettings *s)
{
	if (s && s->defaultCameraCode >= 1u && s->defaultCameraCode <= 6u)
		return (int)s->defaultCameraCode - 2;
	return (s && s->highCamera) ? 4 : 2;
}
static inline uint8_t menusSettingsCameraCode(int retailCamera)
{
	if (retailCamera < -1) retailCamera = -1;
	if (retailCamera > 4) retailCamera = 4;
	return (uint8_t)(retailCamera + 2);
}
enum { MENUS_RECORD_BACK, MENUS_RECORD_PREV, MENUS_RECORD_NEXT, MENUS_RECORD_SWITCH, MENUS_RECORD_FIRST_EVENT };
#define MENUS_RECORDS_PER_PAGE 4

/* Session profile: the subset of the retail RAM image (FRONTEND-SAVE.md 6.3) the flow needs. */
typedef struct {
	float kudos;                 /* +0xa4 (here: sum of per-race scores of counted modes) */
	int highestChapter;          /* +0xa0 */
	int currentChapter;          /* +0x3b0 */
	int garageSlot;              /* +0x3e0, -1 = no car (home disables racing pages) */
	uint8_t raceFlags[MENUS_MAX_EVENTS];   /* +0x694 stride 0x10, byte 0: 1 avail 2 attempted 4 completed 8 target */
	bool routeAvailable[MENUS_MAX_CIRCUITS];  /* Indexed by the admitted appended route table. */
	int32_t bestMs[MENUS_MAX_EVENTS];      /* measured best lap, 36 000 000 = none */
	int16_t savedTimedRunTarget100[MENUS_MAX_EVENTS];
	int16_t savedHotlapTarget100[MENUS_MAX_EVENTS];
	int16_t savedHandicap[MENUS_MAX_EVENTS]; /* ONE ON ONE record +2 of a won race. */
	int32_t savedHotlapMs[MENUS_MAX_EVENTS]; /* Hotlap record +0x698, 0 = unavailable */
	float raceKudos[MENUS_MAX_EVENTS];     /* per-race score feeding FUN_8c05c2ba (best kept: INFERRED) (queue G4) */
	bool recordScoreKnown[MENUS_MAX_EVENTS];  /* a verified per-race score was retained */
	int16_t savedRequest[MENUS_MAX_EVENTS];   /* record +2 of a won STREET RACE / CHALLENGE (event_prerace.h) */
	bool carGroupOpen[CAR_GROUP_MAX];         /* opened car groups (event_carchallenge.h) */
	int carChallengeSlot;                     /* empty garage slot a CAR CHALLENGE would fill, -1 none */
	bool bonusLive;                           /* this pack and save can award bonuses */
	bool bonusEarned[MENUS_MAX_BONUSES];      /* P+0x2bec bit 3 */
	uint8_t bonusState[MENUS_MAX_BONUSES];    /* P+0x2bec raw flags (bit 0 armed, bit 3 earned) */
	bool cheatUnlocked[MENUS_MAX_CHEATS];     /* P+0x32a8 */
	int32_t jokers, jokersPlayed;             /* P+0xe4, P+0x598 (E23) */
	int32_t garageUsable;                     /* P+0x3e4: 3..6 usable slots (E22) */
	int32_t garageCar[6];                     /* garage[slot].used ? carIdent : -1 */
	float garageDiscardLoss[6];               /* 0x8c05c3d2 Kudos loss preview per slot */
	int ownedCount;                           /* occupied slots in garage[0..garageUsable-1] */
	int32_t carsEarned;                       /* P+0x57c: enforces ownership once a car is earned */
	float overallKudosRecord;                 /* P+0x5ce4 (0x8c06c428) */
	char overallKudosDriver[13];              /* P+0x5ce8 */
	float chapterRecordKudos[MENUS_MAX_CHAPTERS];       /* P+0x5b54 (0x8c06c428) */
	char chapterRecordDriver[MENUS_MAX_CHAPTERS][13];   /* P+0x5b58 */
	int32_t recordBestMs[MENUS_MAX_EVENTS];             /* P+0x5f74 value4 (0x8c06c4e0) */
	uint8_t recordBestFlags[MENUS_MAX_EVENTS];          /* P+0x5f74 flags */
	char recordDriver[MENUS_MAX_EVENTS][13];            /* P+0x3fe8 driver name */
} MenusProfile;

/* Offline items of 0x8c0b252c. Files are named MSRCHALL.xyz. The staging
 * record belongs to one race and never replaces the player's current garage slot. */
enum { MENUS_TRIAL_SPEED = 9, MENUS_TRIAL_FILE = 10, MENUS_TRIAL_MAX = 64 };
typedef enum { TRIAL_LIST, TRIAL_WRITE, TRIAL_READ, TRIAL_BORROW } MenusTrialRequest;
typedef struct {
	SavesGarageSlot car;
	const MenusVehicle *vehicle;
	int circuit, weather;
} MenusTrialEntry;
typedef struct {
	int32_t best, record, splits[2];
	char driver[SAVES_NAME_BYTES + 1];
} MenusSpeedRecord;
typedef struct {
	int circuit, weather, slot, letter, speedCar, count;
	bool picking, truncated;
	char name[4], files[MENUS_TRIAL_MAX][4];
	MenusSpeedRecord speed[MENUS_SPEED_EVENTS];
	MenusTrialEntry preview;
} MenusTrials;
enum { TRIAL_CIRCUIT, TRIAL_WEATHER, TRIAL_CAR, TRIAL_NAME, TRIAL_SAVE, TRIAL_BACK, TRIAL_ROWS };
enum { INTERNET_TRIALS, INTERNET_SPEED, INTERNET_CREATE, INTERNET_BROWSER, INTERNET_BACK, INTERNET_ROWS };

typedef struct {
	MenusSource source;
	int raceIndex;           /* global race index, -1 for quick race / time attack */
	int chapter;             /* catalog chapter, -1 for an unnamed race */
	int mode;                /* retail mode id (0 HOTLAP ... 8 CAR CHALLENGE) */
	int laps;                /* Laps in the selected circuit slot. */
	unsigned circuitIndex, circuitCount;
	int32_t targetMs;        /* -1 none */
	int32_t hotlapTargetMs;  /* 0 uses the nominal packet target. */
	int32_t timedRunLimitMs; /* 0 uses the nominal packet limit. */
	int32_t timedRunCompletedLapsMs; /* Sum of completed laps on earlier circuits. */
	int32_t timedRunCarriedMs; /* Countdown ticks consumed on earlier circuits. */
	int handicapSec;         /* ONE ON ONE: seconds, positive = the player starts later. */
	int requestValue;        /* STREET RACE place/points or CHALLENGE speed chosen, 0 = default */
	int quickHour;           /* Quick Race time of day, 0 = real time */
	int rain, fog;           /* Quick Race or loaded trial (modes_rules.h) */
	int trialKind, speedCity;
	SavesGarageSlot trialCar; /* +0x24 is the staged start mileage for kind 10 */
	int quickOppCount;       /* SP Quick Race opponents 0..5 (E24 sec 1) */
	int32_t quickOppCar[5];  /* packed CARS.INI indices */
	int32_t quickOppColour[5];
	bool exhibition;         /* true with watchDemo: the garage EXHIBITION (E27); the plan is the platform's (menus3dsExhibitionPlan) */
	bool watchDemo;          /* true: live AI-only WATCH DEMO, Options, attract or exhibition (E24 sec 2) */
	int demoIndex;           /* pack->demos[] index for Options or attract, -1 for Quick Race and exhibition */
	float demoTimeoutSec;    /* seconds until auto-exit (90.0f for TESTING) */
	bool ghostAttack;        /* Time Attack with MSRGHOST recording/playback (E24 sec 3) */
	bool ghostSolid;         /* false = Ghostly (0x60), true = Solid distance ramp (0x8c0369e8) */
	const char *circuit;     /* "STJAMES 27" */
	const char *packDir;     /* "" = SD root pack, else "circuits/STJAMES_27/" */
	bool freeDrive;
	bool jokerArmed;         /* Chapter event requested a Joker on round 0 */
	bool jokerActive;        /* Joker spent on round 0; bit 0x10 held across circuits/restarts */
	bool demoMode;           /* V15: live AI/attract demo through raceSession (0x8c01c9c0, _DAT_8c1a3f40) */
} MenusLaunch;

typedef struct {
	bool finished;           /* all laps completed */
	bool stageComplete;     /* Intermediate Timed Run result, no profile write. */
	bool abandoned;          /* quit from pause */
	int32_t totalMs, bestLapMs;
	float kudos;             /* Kudos used by provisional progression, 0 when failed */
	bool timedOut, scoreKnown;
	bool objectiveKnown, objectiveMet, objectiveAverage;
	int32_t objectiveMs;
	float attemptKudos;
	unsigned rivalsEntered, rivalsFinished;
	bool rivalFinishesKnown;
	MenusResultSave save;
	bool recordSaved, bestLapSaved;
	/* ONE ON ONE / STREET RACE (event_session.c): 0 when not that kind. */
	int place, cars;          /* the player's place on this circuit */
	int points, pointsNeeded; /* series points so far; needed in a STREET RACE series */
	int placeNeeded;          /* single-circuit STREET RACE */
	bool placesUnknown;       /* no result: an opponent's place could not be established */
	/* CHALLENGE (event_session.c): achieved and requested value, 0 requested = not that kind. */
	int challengeValue, challengeTarget, challengeType;
} MenusRaceResult;

#define MENUS_MAX_AREAS 12

/* Availability of the manifest for a circuit pack. */
typedef enum {
	MENUS_PACK_MISSING, MENUS_PACK_FOUND, MENUS_PACK_CHECKING, MENUS_PACK_UNREADABLE, MENUS_PACK_INCOMPLETE,
	MENUS_PACK_VEHICLE_MISSING, MENUS_PACK_VEHICLE_UNREADABLE
} MenusPackStatus;
/* An empty directory is the root pack. A cached display probe may return CHECKING. */
typedef MenusPackStatus (*MenusPackProbe)(const char *dir, void *user);

typedef struct MenusFlow {
	const MenusPack *pack;
	const char *packRoot;   /* SD app directory used by the circuit probe, when available. */
	MenusProfile profile;
	MenusState state, prev;
	unsigned frames, idleFrames;
	int cursor, scroll;
	int splashIndex, demoIndex;
	/* selection context */
	MenusSource source;
	int area, chapter, eventList[MENUS_MAX_EVENTS], eventCount, circuitList[MENUS_MAX_CIRCUITS], circuitCount;
	int selectedEvent, selectedCircuit;
	bool vehicleSelectionMissing;
	bool vehicleChoiceConfirmed; /* Chosen in the current menu session. */
	int vehicleChoice;           /* 0 = root pack, positive = installed vehicle row + 1 */
	int quickLaps;
	int quickTimeOfDay, quickWeather;  /* Quick Race setup choices (modes_rules.h). */
	int32_t quickOppCar[5];            /* P+0x2f6c: -1 empty, else CARS.INI index 0..55 (E24) */
	int32_t quickOppColour[5];         /* P+0x2f80: paint slot per opponent */
	int quickHandicapSec;              /* ONE ON ONE Quick Race handicap -60..+60 */
	bool ghostEnabled, ghostSolid;     /* Time Attack Ghost Attack toggle & style (E24) */
	bool ghostAvailable;               /* saved MSRGHOST.%03d present for selected circuit */
	int32_t ghostBestMs;               /* saved ghost lap time, 0 if none */
	uint32_t randState;          /* the original's generator, for a Random weather choice */
	int cheatHour;               /* TOD cheat, 0 = off. Not saved. */
	bool cheatOn[MENUS_MAX_CHEATS]; /* Session-only cheat toggles (E21, never persisted). */
	float adjCamDist, adjCamHeight, adjCamRigidity; /* ADJCAM session params [3..8], [1.2..4], [0.5..0.9] */
	int32_t timedRunLimitMs;  /* Pre-race selection, retained on Retry. */
	int32_t timedRunDefaultMs;
	int32_t hotlapTargetMs;    /* Pre-race selection, retained on Retry. */
	int32_t hotlapDefaultMs;
	int handicapSec;           /* ONE ON ONE pre-race choice, -60..60. */
	int requestValue;          /* STREET RACE / CHALLENGE pre-race choice, 0 = none offered. */
	/* CAR CHALLENGE chosen in the Garage (event_carchallenge.h). */
	bool carChallengeActive, carChallengePreviousMissing;
	int carChallengeCar, carChallengeSlot, carChallengePrevious;
	/* The car options page of that challenge (car_options.h, E27): the record staged for the car the player may win,
	 * its rows and the car's definition. carRecStaged is set by CONTINUE and cleared when the challenge ends. */
	SavesGarageSlot carRec;
	CaoCar carDef;
	CaoRow carRows[CAO_ROWS_MAX];
	int carRowCount, carPreviewRoof;
	int tintRow;                 /* one-based parent row while the WINDOWS list is open, zero otherwise */
	bool carRecStaged;
	bool jokerArmed;           /* 0x8c1a3f94 transient RAM: armed for next Chapter race */
	int discardSlot;           /* garage slot pending DISCARD CAR confirm, -1 none */
	float discardLoss;         /* Kudos penalty preview for MENUS_CONFIRM_DISCARD_CAR */
	bool recordTimeAttack;
	bool recordBonusPage;
	int savedRecordPage[2];
	int savedBonusRecordPage;
	int recordList[MENUS_MAX_EVENTS], recordCount, recordPage, selectedRecord;
	MenusConfirmKind confirm;
	MenusState confirmYes, confirmNo;
	MenusLaunch launch;
	MenusTrials trials;
	const MenusVehicle *trialVehicle;
	const char *(*trialRequest)(struct MenusFlow *, MenusTrialRequest, MenusTrialEntry *);
	MenusRaceResult result;
	int32_t timeAttackBestMs[MENUS_MAX_CIRCUITS];  /* Best available, indexed by circuit. */
	int32_t timeAttackSavedMs[MENUS_MAX_CIRCUITS];
	int32_t timeAttackSavedSplits[MENUS_MAX_CIRCUITS][2];
	char timeAttackSavedDriver[MENUS_MAX_CIRCUITS][13];  /* 12-byte profile nickname plus NUL. */
	bool timeAttackSaveMismatch;
	int32_t timeAttackRecordMs[MENUS_MAX_CIRCUITS];      /* the "Record" table, 0 = none */
	char timeAttackRecordDriver[MENUS_MAX_CIRCUITS][13];
	const char *resultBonus, *resultBonusReward;         /* a bonus earned by this result */
	bool resultTargetMet, resultNewRace, resultChapterDone, resultFinalChapter;
	char creditsLines[4][65]; /* V15: active credits lines rendered by menus_3ds.c from fe/credits.bin */
	int creditsLineCount;
	int resultUnlocked;
	const char *resultUnlockedCar; /* Owner car identity for this result's Chapter award. */
	const char *message;     /* one-line status ("pack not installed", ...) */
	MenusPackProbe probe;
	void *probeUser;
	/* Platform preflight of one stage of a race whose result needs opponents (ai_opponents.h); NULL: no check. */
	const char *(*opponentsCheck)(const MenusEvent *event, int race, int stage, const char *circuitDir);
	/* Platform answer for F6: can this launch (`carId`) be scored? Score inputs from the pack's car rows or a score file for every
	 * stage of the race. NULL: the platform cannot tell, and no score refusal is made. */
	/* The car's CARS.INI facts for the options page (roof flags, colours, plate); false: nothing known of this car. */
	/* EXHIBITION on the garage page (event_exhibition.c): builds the plan for the browsed car; false when the pack has no
	 * TESTING demo or the drawn demo has no circuit. circuit points into the pack. */
	bool (*exhibition)(const struct MenusFlow *flow, int browsedCar, const char **circuit, float *timeoutSec, int *forcedHour);
	bool (*carInfo)(const struct MenusFlow *flow, const char *carId, CaoCar *out);
	bool (*scoreCheck)(const struct MenusFlow *flow, int race, const char *carId);
	/* areas = circuit-name prefixes in catalog order (City Select) */
	int areaCount;
	int areaOpen[MENUS_MAX_AREAS];  /* Current mode's circuit count, refreshed on entry. */
	int areaPreview[MENUS_MAX_AREAS]; /* Catalog index the circuit list opens on, or -1. */
	char areaNames[MENUS_MAX_AREAS][16];
	/* remembered cursors: retail keeps them in 0x8c189018 (home), 0x8c189020 (chapters), chapter flags +4 (events) */
	int savedCursor[MENUS_STATE_COUNT];
	int savedEventCursor[MENUS_MAX_CHAPTERS];
	int savedCityCursor[2]; /* Quick Race and Time Attack. */
	int savedCircuitCursor[2][MENUS_MAX_AREAS];
	MenusState attractReturn;
	MenusSettings settings, settingsDraft;
	bool settingsSoundAvailable;
	const char *soundNotice;  /* why sound cannot play (e.g. missing DSP firmware), or NULL; shown on Home and Settings */
	const char *raceCameraName; /* The active session owns this view selection. */
	bool settingsSaveFailed; /* Latest Apply on this Settings page updated RAM only. */
	bool saveEnabled;        /* set by main.c (frontend_session): SD profile store usable */
	bool saveCatalogMismatch; /* this session cannot write to a profile from another catalog */
	const char *saveNotice;   /* persistent storage status for the Home menu */
	const char *packNotice;   /* pack data_rev differs (packstamp.h), or NULL; shown on Home */
	MenusCue cue;             /* latest processed-action cue; the caller drains it with menusFlowTakeCue */
	/* profile pages */
	bool stereoAvailable;     /* Options has the music player and the native touch screen */
	bool profilePages;        /* set by the caller: Single Player opens the save select page */
	bool profileFile;         /* the card holds a save the game can load */
	bool profileHeld;         /* the profile is bound to no save file (0x8c1857ac == -1): Home then has SAVE GAME */
	MenusFileSummary file;
	MenusProfileRequest request;
	char names[3][13];        /* the new player's names, by MENUS_NAME_* */
	char nameDefault[3][13];  /* put back by END on an empty field; from the frontend pack */
	char nameEdit[13];
	int nameField;
	bool fileSaveNew;         /* File Save reached from a new game, not from Home */
} MenusFlow;

/* Validate the original Quick Race lap option or use the fresh-profile default. */
int menusQuickLapCount(int count);
/* Returns the pending cue and clears it (SELECT outranks NAVIGATE when both happen in one step). */
MenusCue menusFlowTakeCue(MenusFlow *flow);
const MenusVehicle *menusSelectedVehicle(const MenusFlow *flow);
const MenusVehicle *menusRaceVehicle(const MenusFlow *flow);
/* Region-specific car files for a shared-circuit Garage entry. */
bool menusVehicleRegionPath(const MenusVehicle *vehicle, const char *root, const char *circuit,
                           const char *file, char *out, size_t size);
/* D38: the PLAYER's car folder, by the pack's HomeCity (default sf), whatever the circuit; opponents and ghosts keep the
 * circuit-based menusVehicleRegionPath. fromPack tells whether HomeCity came from the pack. */
const char *menusHomeRegion(const MenusPack *pack, bool *fromPack);
bool menusPlayerVehicleRegionPath(const MenusVehicle *vehicle, const char *root, const MenusPack *pack,
                                  const char *file, char *out, size_t size);
bool menusVehiclePath(const MenusFlow *flow, const char *root, const char *dir,
                     const char *file, char *out, size_t size);

/* Retail 4-screen boot splash chain (0x8c059cee, 0x8c05a01c..0x8c05a0ec, qa/evidence/V15-around-the-race.md):
 * 50 f fade-in + 200 f hold + 50 f fade-out + 10 f black = 310 frames @ 60 Hz per screen. */
#define MENUS_SPLASH_PAGES 4
#define MENUS_SPLASH_FRAMES 310
#define MENUS_NO_TIME 36000000

typedef struct {
	const char *backdrop;   /* ASYNC/PIC_*.IMG stem */
	const char *caption;    /* overlay text (font 4) or "" */
	int captionY;           /* 640x480 canvas Y */
	int minSkipFrames;      /* unskippable frames @ 60 Hz (btn+0x4c) */
} MenusSplashInfo;
const MenusSplashInfo *menusSplashInfo(int index);

void menusFlowInit(MenusFlow *flow, const MenusPack *pack, MenusPackProbe probe, void *user);
/* One frame. `pressed` = buttons newly pressed this frame (hidKeysDown mapped to MENUS_BTN_*). */
MenusAction menusFlowStep(MenusFlow *flow, unsigned pressed);
/* Move focus directly to a selectable item in the current list. */
void menusFlowFocusItem(MenusFlow *flow, int item);
const char *menusFlowSelectedCircuit(const MenusFlow *flow);
int menusPracticeItem(const MenusFlow *flow);
int menusPauseGhostItem(const MenusFlow *flow);
int menusQuickOppCount(const MenusFlow *flow);
/* The row list and the touch panel share the same race settings and slot rules. */
void menusQuickAdjust(MenusFlow *flow, int row, unsigned pressed);
int menusQuickFill(MenusFlow *flow);
const char *menusPracticeBlocker(const MenusFlow *flow, int stage, MenusPackProbe probe, void *user);
bool menusTimeAttackCircuitAvailable(const MenusFlow *f, const MenusCircuit *circuit);
/* Drive one existing menu step toward a Chapter event from BOOT. On refusal, return
 * EXIT_APP with the reason in flow->message. The caller owns the one-shot input budget. */
MenusAction menusFlowChapterBenchmarkStep(MenusFlow *flow, int raceIndex);
MenusState menusDemoReturn(const MenusLaunch *launch);
/* Return to the same selection after a launch fails before the race starts. */
void menusFlowLoadFailed(MenusFlow *flow, const char *message);
/* Bind the next Timed Run circuit. Returns a displayable error without changing launch on failure. */
const char *menusFlowAdvanceTimedRun(MenusFlow *flow);
/* main.c calls these while the race runs. */
void menusFlowPause(MenusFlow *flow);
void menusFlowRaceFinished(MenusFlow *flow, const MenusRaceResult *result);

/* Rules mirrored from FUN_8c0194ac (FRONTEND-SAVE.md 3.3 steps 1 and 3). */
void menusApplyUnlocks(MenusProfile *profile, const MenusPack *pack);
bool menusEventAvailable(const MenusFlow *flow, int raceIndex);
typedef struct {
	int32_t timedRunDefaultMs, timedRunLimitMs, hotlapDefaultMs, hotlapTargetMs;
} MenusEventTimes;
MenusEventTimes menusEventTimes(const MenusFlow *flow, int raceIndex);
const char *menusRecordOutcome(const MenusFlow *flow, int raceIndex);
bool menusChapterEnabled(const MenusFlow *flow, int chapter);
/* Home draws SAVE GAME only while the profile is bound to no file (0x8c058920; V9 4a). Without the profile pages
 * (no bound file exists) it stays. */
bool menusHomeSaveShown(const MenusFlow *f);
bool menusHomeEnabled(const MenusFlow *flow, MenusHomeItem item);
/* 0x8c06581c / 0x8c01b8ee: true when PLAY JOKER is eligible on the current Chapter pre-race page. */
bool menusCanPlayJoker(const MenusFlow *flow);
/* Owned garage slot matching Garage list row `row` (0 = root car, 1.. = vehicles[row-1]), or -1. */
int menusGarageOwnedSlot(const MenusFlow *flow, int row);
/* Pack directory for a circuit, or NULL when no pack is installed for it. */
const char *menusCircuitPackDir(const MenusFlow *flow, const char *circuit);
MenusPackStatus menusCircuitPackStatus(const MenusCircuit *circuit, MenusPackProbe probe, void *user,
                                       const char **packDir);
const char *menusPackStatusBlocker(MenusPackStatus status);
/* A race that must not run without its opponents (aiSetupNeedsOpponents) is offered only when the pack has them for
 * every circuit (T3). */
const char *menusOpponentsBlocker(const MenusFlow *flow, int raceIndex);
/* Chapter rules preflight for a catalog entry, before checking SD availability. */
const char *menusChapterRulesBlocker(const MenusEvent *event);
/* Why an event can or cannot start; NULL when it can. */
const char *menusEventBlocker(const MenusFlow *flow, int raceIndex);
/* Display variants with an explicitly supplied probe and the same catalog rules. */
const char *menusCircuitPackDirWithProbe(const MenusFlow *flow, const char *circuit,
                                         MenusPackProbe probe, void *user);
const char *menusEventBlockerWithProbe(const MenusFlow *flow, int raceIndex, MenusPackProbe probe, void *user);
const char *menusEventBlockerDetail(const MenusFlow *f, int race, MenusPackProbe probe, void *user,
                                   const char **blockedCircuit);

/* Unlocked cheats in table order (the Cheat Modes page lists only those, 0x8c05f960). */
int menusCheatList(const MenusFlow *flow, int out[MENUS_MAX_CHEATS]);
/* True for all 8 retail cheat codes (E21: CHALL, AUTO, TOD, SILLY, GRASS, BUBBLE, ADJCAM, WIDE). */
bool menusCheatSupported(const MenusFlow *flow, int cheat);
bool menusCheatActive(const MenusFlow *flow, const char *code);
const char *menusCheatLabel(const char *code);
/* 0x8c05f868: clear transient cheats (SILLY, GRASS, BUBBLE) on return to frontend. */
void menusCheatsResetAfterRace(MenusFlow *flow);
const char *menusAreaName(const MenusFlow *flow, int area);
int menusNextOpenArea(const MenusFlow *flow);
/* The character of a keyboard cell; 0 for SPC, DEL and END. */
char menusKeyChar(int cell);
/* Whether the file save page of this state offers item i (MENUS_FILE_*). */
bool menusFileSaveHas(const MenusFlow *flow, int item);
/* CONTINUE needs all three names. */
bool menusDetailsComplete(const MenusFlow *flow);
/* The card request has been carried out; ok = false leaves the player where they were. */
void menusFlowProfileDone(MenusFlow *flow, bool ok);
const char *menusStateName(MenusState state);

#endif
