#ifndef MSR_FRONTEND_SESSION_H
#define MSR_FRONTEND_SESSION_H
/* Glue between the frontend flow (menus_flow.h), the SD profile (saves_*.h) and the
 * race session in main.c (qa/integration/FRONTEND-SAVES-WIRE.md). Pure C99, no 3DS
 * dependency: host-tested by tools/frontend_session_test.c.
 *
 * Top level (main.c):  BOOT -> FRONTEND (60 Hz, list 0x8c10ad00) -> RACE (30 Hz sim,
 * list 0x8c10a910) -> RESULTS page -> autosave (0x8c0c35dc sets 0x8c1857a8 = 1) ->
 * FRONTEND (event list) ... -> EXIT.
 *
 * The saved profile (SavesProfile, original MSRSINGL.SAV data section) is the single
 * source of truth. MenusProfile inside the flow is a view rebuilt from it after every
 * load and every committed result (fsessSyncFlow). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "menus_flow.h"
#include "saves_store.h"
#include "saves_guard.h"
#include "saves_unlock.h"
#include "saves_bonus.h"

#define FSESS_SD_ROOT     "sdmc:/3ds/msr3ds/"
#define FSESS_SAVE_SUBDIR "save"            /* sdmc:/3ds/msr3ds/save/MSRSINGL.SAV (+.tmp/.bak/.rejected) */
#define FSESS_SAVE_NAME   "MSRSINGL.SAV"
#define FSESS_PACK_NAME   "frontend.msrfe"

typedef enum {
	FSESS_APP_BOOT, FSESS_APP_FRONTEND, FSESS_APP_RACE, FSESS_APP_EXIT
} FsessAppState;

/* Per-race score of a stored record (0x8c05c13c): the caller supplies it because only
 * the race module has the event's KudosContext. Return false when it cannot score. */
typedef bool (*FsessScoreFn)(void *user, int race, const SavesRaceRecord *record, float *score);

typedef struct {
	SavesFs fs;
	SavesPaths paths;
	SavesProfile profile;
	SavesSettings settings;
	SavesChapterTable chapters;
	bool chaptersReady;
	uint64_t timeAttackCatalogId;
	uint64_t routeCatalogId;
	int routeCount;             /* Appended availability slots admitted for this profile. */
	uint64_t catalogId;        /* installed catalog, compared before admitting the save */
	/* Kudos bookkeeping: the port cannot score every stored record (no static rules for
	 * events it has not loaded), so the stored total is carried and races are attributed
	 * one by one as they are scored (see the note, section 5). */
	float raceScore[SAVES_RACES];
	bool raceScoreKnown[SAVES_RACES];
	float carry;
	int firstCounted;          /* race index that carries `carry` in the sum, -1 none */
	int32_t jokerMax;
	float jokerEvery;
	/* Owner groups and Car Challenge slots admitted for this profile by fsessStoreLoad. */
	SavesCarGroup groups[CAR_GROUP_MAX];
	int groupCount;
	int32_t carChallengeRace[CAR_LIST_MAX];
	int carCount;
	/* Older frontend pack without car rows: the caller may point these at car_groups.txt data (item 4.7, car_pack.c)
	 * before fsessStoreLoad. They are copied into groups/carChallengeRace only when the pack has no car rows; the car
	 * catalog is not bound to the save in that case. NULL/0 = no fallback. */
	const SavesCarGroup *legacyGroups;
	int legacyGroupCount;
	const int32_t *legacyCarChallengeRace;
	int legacyCarCount;
	/* [BONUS], [OPEN CIRCUITS] and cheats from the pack (qa/evidence/E8). All of them stay off with
	 * a pack that lacks those rows, or when the car or route slots are not bound to this save. */
	SavesExtras extras;
	SavesPackTables packTables;
	SavesOpenContext openContext;
	SavesBonusRewardContext rewardContext;
	bool extrasReady;
	int8_t defaultHomeGmt;     /* pack V HomeTimeZone default (0 when absent) */
	SavesResult loadResult, saveResult;
	SavesGuardState guard;     /* An unread profile allows only first-save creation. */
	bool saveBlocked;
	bool dirty;                /* RAM profile newer than the card */
	bool writing;              /* synchronous in-flight guard, including the final step hook */
	bool saveAttempted;
	const char *notice;        /* one line for the frontend, NULL when nothing to say */
	/* F1: another catalog's save was renamed to <name>.old<asideSet>, and/or this catalog's
	 * set-aside save <name>.old<asideBack> was read back (0 = no). asideNotice stays on Home. */
	int asideSet, asideBack;
	char asideNotice[80];
	/* A new game the player has not saved (File Save page, T6): nothing is written to the card. */
	bool held;
	bool startingNew;          /* inside fsessNewGame */
} FsessStore;

/* Paths under sdRoot ("sdmc:/3ds/msr3ds/"). False when a path would not fit. */
bool fsessStoreInit(FsessStore *s, const SavesFs *fs, const char *sdRoot);
/* Chapter/race table (thresholds, modes) from the frontend pack E/C rows; replaces the
 * CHAPTERnn.INI files the SAVES.md patch read from the SD card. */
bool fsessChaptersFromPack(SavesChapterTable *t, const MenusPack *pack);
/* Load with the failure policy of section 4 of the note. A save of another catalog is first
 * renamed aside (savesSetAsideForeign) and a new profile starts. Only if it cannot be renamed
 * does the load return a catalog mismatch, which clears previously loaded progress from RAM and
 * blocks writes. Other read failures can offer a RAM profile. */
SavesResult fsessStoreLoad(FsessStore *s, const MenusPack *pack);
/* D28: set the one home zone (profile word, else the pack's default) for the page and the race. */
void fsessSyncHomeZone(const FsessStore *s);
MenusSettings fsessMenuSettings(const FsessStore *s);
void fsessApplyMenuSettings(FsessStore *s, MenusSettings settings);
/* Rebuild the flow's MenusProfile view from the saved profile. */
void fsessSyncFlow(const FsessStore *s, MenusFlow *flow);
/* Copy the fields the flow pages edit (+0x3b0 current chapter, +0x3e0 garage slot) back. */
void fsessPullFlow(FsessStore *s, const MenusFlow *flow);
/* START_RACE of a chapter event: 0x8c01b68e attempt flags on the stored record. The
 * record's pre-attempt score (when `score` can compute it) is moved out of the carried
 * total first, because the attempt rewrites the record in place. */
void fsessBeginAttempt(FsessStore *s, int race, FsessScoreFn score, void *user);
/* Stored record of `race` (seed for the race module's KudosRecord). */
bool fsessRecord(const FsessStore *s, int race, SavesRaceRecord *out);

typedef enum {
	FSESS_SCORE_UNVERIFIED, FSESS_SCORE_VERIFIED, FSESS_SCORE_PASSED
} FsessScoreStatus;

typedef struct {
	int race;                  /* global race index, -1 for modes outside Chapter */
	bool abandoned;
	bool timedRunRecord;       /* Record contains the live Timed Run clock fields. */
	bool haveRecord;           /* record below is the record writer's output for this attempt */
	bool retail;               /* record is the output of the retail writers (event_session.c): a scored
	                            * one is stored as it is, also after a quit, as 0x8c0c35dc does */
	SavesRaceRecord record;
	const char *driverName;    /* NULL: nickname from the profile */
	const int32_t *timeAttackTimes;  /* Eligible solo course lap tuple, including a Quick Race ended after a valid lap. */
	int32_t bestLapMs;          /* time measured during this attempt */
	FsessScoreStatus scoreStatus; /* live result for this attempt */
	float scoreTotal;
	/* This race's three score parts (0x8c05bf30 / bfec / c066) for the unlock pass argument. */
	float scoreEvent, scoreStyle, scorePenalty;
} FsessResult;

/* The profile writes of a race start 0x8c01b68e / 0x8c06840a that the bonus rules read: current
 * kind (P+0xdc), chapter and race in chapter, and the arming of that race's bonus. Call at the start
 * and every restart of the first circuit. Nothing is saved by itself. */
void fsessRaceStart(FsessStore *s, const MenusFlow *flow);
/* Full race-start hook including Joker consumption (0x8c01b68e, E23): consumes flow->launch.jokerArmed
 * on round 0 when !isRestart, keeps bit 0x10 across restarts without double-spending. */
void fsessRaceStartEx(FsessStore *s, MenusFlow *flow, bool isRestart);
/* What the results routine does for the circuit of every attempt, before the mode's own writer:
 * 0x8c0c29e0 opens the raced circuits in Time Attack and 0x8c0c2d48 updates the current circuit's
 * Time Attack best lap and splits from `times` (NULL: no lap). Returns true when a time improved. */
bool fsessCircuitAttempt(FsessStore *s, const MenusFlow *flow, const int32_t *times);
/* Intermediate circuit of a multi-circuit event (0x8c0c29e0 + 0x8c0c2d48, E22 sec 4): records
 * that circuit's Time Attack lap and opens its Time Attack slot before advancing to circuit k+1. */
SavesResult fsessCommitStage(FsessStore *s, const MenusFlow *flow, const int32_t *times);
/* E30: Scale of the car the original scorer reads for `race` (staged copy byte 1: the record's driver byte before this
 * attempt's write). false when the race, slot or car is unknown. Not yet used by the race start: see T4-staged-copy.md. */
bool fsessStagedScale(const FsessStore *s, const MenusPack *pack, int race, float *scale);
/* 0x8c05c3d2: Kudos penalty for discarding garage slot `slot` (E22 sec 2). */
float fsessDiscardCarLoss(const FsessStore *s, const MenusPack *pack, int slot);
/* 0x8c06c5cc + 0x8c0558a8: discard an owned car from `slot`, apply Kudos loss, rewrite driver
 * tags in both record tables, push past_cars[0], save and resync `flow`. */
SavesResult fsessDiscardCar(FsessStore *s, MenusFlow *flow, int slot, float *lossOut);
/* 0x8c05cad4 (E21): apply or clear the AUTO (Unlock All) cheat on the live RAM profile. */
SavesResult fsessApplyAutoCheat(FsessStore *s, MenusFlow *flow, bool on);
/* 0x8c052594 (E21): CHALL cheat skips the Car Challenge race and grants the car directly. */
SavesResult fsessGrantCarChallengeSkip(FsessStore *s, MenusFlow *flow);
/* One log line with the progression state of the circuit and race just committed. */
void fsessProgressLine(const FsessStore *s, const MenusFlow *flow, char *out, size_t size);
/* Store a live verified result and apply unlocks from a verified pass. Timing
 * bests are retained independently. recordStored reports whether this attempt
 * wrote the original-layout race record in RAM, when supplied. */
SavesResult fsessCommitResult(FsessStore *s, const FsessResult *r, MenusFlow *flow, bool *recordStored);
/* D35: -1 keeps the explicit pack row when there is no matching garage record. */
int fsessRaceRoof(const FsessStore *s, const MenusFlow *f, const char *carId, bool wet, bool night);
/* E74: window tint for the vehicle actually being loaded. */
int fsessRaceWindows(const FsessStore *s, const MenusFlow *f, const char *carId);
/* CAR CHALLENGE has its own results path and commit (0x8c0c35dc mode 8, qa/evidence/E10). */
/* Entry 0x8c052594: the empty garage slot reserved for the car (the current one
 * when empty, else the next empty one), -1 when the garage is full. */
int fsessCarChallengeSlot(const FsessStore *s);
typedef struct {
	int race;                  /* the car's CAR CHALLENGE race */
	int car;                   /* car table index of the race's Car= */
	int slot;                  /* from fsessCarChallengeSlot */
	int32_t targetMs;          /* the race's Time */
	bool completed;            /* at least one lap finished (G+0x1ccc4) */
	float distance;            /* D+0x230, the distance at the last completed lap (event_distance.h) */
	int32_t bestLapMs;         /* EVENT_NO_TIME when none */
	const char *registration;  /* NULL: empty */
	const SavesGarageSlot *staged;   /* the car options page's record (car_options.h), NULL: defaults of the old path */
} FsessCarChallenge;
/* Records the attempt (a quit too), and on a pass puts the car in the reserved
 * slot, makes it current and applies unlocks. earned may be NULL. */
SavesResult fsessCommitCarChallenge(FsessStore *s, const FsessCarChallenge *c, bool *earned);
/* The end of a CAR CHALLENGE started from the Garage, a quit included: commits it,
 * gives the player the new car or their own back, and sets the result page line. */
SavesResult fsessFinishCarChallenge(FsessStore *s, MenusFlow *flow, bool completed, int32_t bestLapMs,
                                    float distance, bool *earned);
/* Single-player autosave. A clean session is a no-op. Held profiles stay in RAM. */
SavesResult fsessSaveIfDirty(FsessStore *s);
/* Write now (HOME "SAVE GAME" or a retry), even if the profile is clean. */
SavesResult fsessSaveNow(FsessStore *s);
/* CREATE A NEW GAME: a new profile in RAM, as a first start makes one, without reading the card.
 * The console language is kept. The profile is held (not written) until `held` is cleared. */
void fsessNewGame(FsessStore *s, const MenusPack *pack);
/* One line for the frontend after a save (NULL when the save succeeded silently). */
const char *fsessSaveNotice(SavesResult r);
const char *fsessSaveNoticeFor(const FsessStore *s);   /* 6.2: includes the guard refusal */

#endif
