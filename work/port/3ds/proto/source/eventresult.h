#ifndef MSR_EVENTRESULT_H
#define MSR_EVENTRESULT_H
#include <stdbool.h>
#include <stdint.h>

/* Event clock, race-start rules and race-end result writers of every event
 * kind (MSR.BIN USA Rev A). Lane 4.2; see lanes/4.2/README.md.
 *
 * The original keeps this state in the race block G = 0x8c186044 and a few
 * globals. Every field below names its original address; functions mirror
 * one original routine each and touch only the fields the original touches.
 * stage/record are the static race record (0x8c19c410 + 40*race) and the
 * profile record (0x8c1866d8 + 16*race) of the race being written. */

#define EVR_MAX_CIRCUITS 10   /* rows of the place table G+0x25c (28-byte rows end at G+0x374) */
#define EVR_SLOTS 6           /* points/order arrays 0x8c54fb3c / 0x8c54fb6c */

typedef struct {
    uint8_t mode, opponents, circuits, subtype;   /* stage +4..+7 */
    int32_t time14, time18;                        /* stage +0x14, +0x18 */
} EvrStage;

typedef struct {
    uint8_t flags;      /* +0: 1|2 started, 4 completed, 8 objective met, 0x10 Joker */
    int16_t field2;     /* +2 */
    int32_t value4;     /* +4 */
} EvrRecord;

typedef struct {
    EvrStage stage;
    EvrRecord record;
    int32_t carCount;        /* G+0xb4 */
    int32_t raceIndex;       /* G+0xc0 */
    int32_t circuitIndex;    /* G+0xc4 (0-based circuit of a multi-circuit event) */
    int32_t clockTotal;      /* G+0xc8 */
    int32_t clockLeft;       /* G+0xcc  ms left on the event clock */
    int32_t clockBonus;      /* G+0xd0  ms added once when clockLeft runs out */
    int32_t clockEnabled;    /* G+0xd4 */
    int32_t mode;            /* G+0xd8 live mode */
    int32_t subtype;         /* G+0xe0 live CHALLENGE Type */
    int32_t failFlag;        /* G+0x1d8 CHALLENGE failed */
    int32_t place[EVR_MAX_CIRCUITS][7]; /* G+0x25c + 28*circuit + 4*slot: finishing place, 1-based */
    float startOffset[EVR_SLOTS];       /* G+0x2d60 + 64*slot + 0x30: start release delay in seconds
                                         * (copied to D+0x2c; qa/evidence/E7-b-handicap.md) */
    int32_t raceFlag2ee0;    /* G+0x2ee0 (clock enable skipped when set) */
    int32_t mph;             /* G+0x3308 speed units flag */
    int32_t timeAttackSrc;   /* G+0x330c */
    int32_t timedOut;        /* G+0x1ccc0 */
    int32_t completed;       /* G+0x1ccc4 */
    int32_t singlePlace;     /* G+0x1ccc8 */
    int32_t lapBest;         /* G+0x1cce4 */
    int32_t lapAverage;      /* G+0x1ccf0 */
    int32_t paused;          /* G+0x1defc */
    int32_t timeAttackDst;   /* G+0x1df14 */
    int32_t splitCount;      /* G+0x1df30 */
    float timeoutStamp;      /* G+0x1df34 */
    float topSpeed;          /* G+0x1e078 */
    float speedSum;          /* G+0x1e084 */
    int32_t challengeCount;  /* G+0x1e0c4 overtakes (OVERTAKE) or lap ms (LAP) */
    int32_t reqMargin;       /* 0x8c113b6c ONE ON ONE handicap, -60..60 */
    int32_t reqTimeLimit;    /* 0x8c113b70 TIMED RUN limit ms */
    int32_t reqPlace;        /* 0x8c113b74 STREET RACE place (1 circuit) or points (more) */
    int32_t reqHotlap;       /* 0x8c113b78 HOTLAP target ms */
    int32_t reqChallenge;    /* 0x8c113b7c CHALLENGE target */
    int32_t points[EVR_SLOTS];     /* 0x8c54fb3c */
    int32_t order[EVR_SLOTS];      /* 0x8c54fb6c */
    int32_t pointsTable[EVR_SLOTS];/* 0x8c1176bc: 10,6,4,3,2,1 in the image */
    int16_t frameCount;      /* 0x8c4b1db2 vblanks this tick */
    float frameRate;         /* 0x8c1bb95c */
    int32_t globalMs;        /* 0x8c53bb00 */
    int32_t raceRunning;     /* 0x8c53b384 (returned by 0x8c073ea0) */
    int32_t startClear[4];   /* 0x8c53b73c */
    int32_t startClear2;     /* 0x8c18578c */
} EventResultState;

typedef struct {
    void (*timeoutHook)(void *user);           /* 0x8c0a5752(0) */
    float (*timestamp)(void *user);            /* 0x8c0982a0 */
    void (*challengeTick)(void *user);         /* 0x8c052bac (not ported) */
    void (*hotlapChallengeSync)(void *user, int32_t race); /* 0x8c0c2d48 (not ported) */
    void (*error)(void *user, const char *what);/* 0x8c0110b4 debug prints */
    void *user;
} EventResultHooks;

/* 0x8c01be14: event clock at race start. */
void evrClockSetup(EventResultState *s);
/* 0x8c01bd70..0x8c01bdca (inside the race init): whether the clock runs. */
void evrClockEnable(EventResultState *s);
/* 0x8c07e0a8: per-tick clock (frame ms, countdown, bonus, time-out). */
void evrClockTick(EventResultState *s, const EventResultHooks *h);
/* 0x8c01b68e..0x8c01b7ea: race-start part (grid offsets, ONE ON ONE handicap,
 * clock setup on the first circuit, record flags). */
void evrRaceStart(EventResultState *s, const EventResultHooks *h);
/* 0x8c0c2efa: result value of the race. Returns false for HOTLAP Type > 5
 * (the original returns an uninitialised register there). */
bool evrValue(EventResultState *s, const EventResultHooks *h, int32_t *out);
/* 0x8c0c27ae: requested/limit value shown for the race. */
int32_t evrRequested(const EventResultState *s);
/* 0x8c0c2518: points for 0-based place. */
int32_t evrPlacePoints(const EventResultState *s, int32_t place0);
/* 0x8c0c2532: per-slot points over circuits 0..circuitIndex, sorted standings. */
void evrStandings(EventResultState *s);
/* Result writers, race end. Each returns false only for the HOTLAP Type > 5 case. */
bool evrWriteHotlap(EventResultState *s, const EventResultHooks *h);      /* 0x8c0c2fb8 */
bool evrWriteTimedRun(EventResultState *s, const EventResultHooks *h);    /* 0x8c0c3006 */
void evrClockObjective(EventResultState *s);                              /* 0x8c0c308c */
void evrWriteOneOnOne(EventResultState *s);                               /* 0x8c0c30cc */
void evrWriteStreetRace(EventResultState *s, const EventResultHooks *h);  /* 0x8c0c314c */
void evrWriteChallenge(EventResultState *s);                              /* 0x8c0c3328 */

/* ---- E7 additions (qa/evidence/E7-*.md; tools/check_e7_results.py) ----
 * Driver records D = G+0x1caa0 + 0x28c*car (0x8c1a2ae4), car 0 = the player.
 * D0+0x220/+0x224/+0x228/+0x244/+0x250 are the same words as EventResultState
 * timedOut/completed/singlePlace/lapBest/lapAverage; the caller keeps them in
 * step (rules_session.c does). */
#define EVR_NO_TIME 36000000

typedef struct {
    int32_t human;       /* D+4 == 1 */
    int32_t firstCrossMs;/* D+0x4c first start-line crossing */
    int32_t lapStartMs;  /* D+0x50 */
    int32_t lastCrossMs; /* D+0x54 */
    int32_t splitMs;     /* D+0x58 time since lap start at the last split (= lap time on the line) */
    int16_t sector;      /* D+0x1ec, -1 before the first crossing */
    int16_t lap;         /* D+0x1ee, -1 before the first crossing */
    int32_t position;    /* D+0x1f4 0-based race order (0x8c07e900 / sort 0x8c0a336e) */
    int32_t ended;       /* D+0x220 this car's race is over (finish or time-out) */
    int32_t finished;    /* D+0x224 */
    int32_t place;       /* D+0x228 1-based */
    int32_t finishMs;    /* D+0x22c */
    int32_t lapsDone;    /* D+0x238 */
    int32_t bestLapMs;   /* D+0x244 */
    int32_t averageMs;   /* D+0x250 */
} EvrDriver;

enum {
    EVR_CROSS_IGNORED=1,   /* car already did its lap count */
    EVR_CROSS_FIRST=2,     /* first crossing: timing starts */
    EVR_CROSS_LAP=4,       /* a lap was completed */
    EVR_CROSS_FINISH=8,    /* D+0x224 raised on this crossing */
    EVR_CROSS_HANDOVER=16  /* human's race is over: original calls 0x8c0a5752(car) */
};

/* Race load: driver record state before the first crossing (clear 0x8c03b5d6). */
void evrDriverReset(EvrDriver *d, int32_t human);
/* 0x8c07e38c: one checkpoint crossing of `car`. `fraction` is the part of the
 * tick before the crossing (fr4), `sectors` G+0x1df54, `humans` G+0xb8,
 * `now` the float clock 0x8c545718 (stored as the end stamp G+0x1df34).
 * Uses s->globalMs, frameRate, frameCount, mode, subtype, splitCount (= lap
 * limit, 0 = none), stage/record/req* for the CAR CHALLENGE target. Writes
 * s->clockEnabled and s->timeoutStamp. Split tables and HUD data not modelled. */
unsigned evrLineCross(EventResultState *s, EvrDriver *cars, int32_t car, float fraction,
                      int32_t sectors, int32_t humans, float now);
/* 0x8c0c2640: places of the current circuit, run when the results are entered.
 * Writes place[circuit][slot], place[circuit][6] = clock left, cars[].place and
 * `byPlace` (0x8c54fb54: slot in each finishing position). */
void evrCircuitPlaces(EventResultState *s, EvrDriver *cars, int32_t byPlace[EVR_SLOTS]);
/* INI section parser 0x8c016568 / 0x8c016bac, stage +0x14 and +0x18. */
enum { EVR_KEY_TIME=0, EVR_KEY_POINTS=1, EVR_KEY_MAXOVERTAKE=2 };
void evrStageBegin(EvrStage *stage, uint8_t mode);   /* on a zeroed record */
void evrStageKey(EvrStage *stage, int key, int32_t value);
/* 0x8c019cb4 after parsing: new stage +0x14. helperMs is the result of
 * 0x8c019c30(chapter, +0x18) (kudos_setup.c). Only HOTLAP and TIMED RUN change. */
int32_t evrStageSetupSlow(uint8_t mode, int32_t helperMs, int32_t time14);

/* ---- E10 additions: CAR CHALLENGE (mode 8) results (qa/evidence/E10-car-challenge.md;
 * tools/check_car_challenge.py). The end of the event itself is evrLineCross. */
typedef struct {
    int32_t hiredCar;       /* G+0xbc, -1 = no hired car (always -1 on the garage path) */
    int32_t garageSlot;     /* G+0x3e0 empty slot reserved for the car; -1 after a failure */
    int32_t carsEarned;     /* G+0x57c */
    float distanceTotal;    /* G+0x594 */
    float distance;         /* G+0x1ccd0 = D0+0x230, read only */
    int32_t carEarned;      /* G+0x1d0: show "car earned" and the car options page */
    int32_t stagedOccupied; /* 0x8c5368f4: word 0 of the 64-byte garage record being built */
    uint8_t recordCar;      /* profile record +1 */
    int32_t passFlag;       /* G+0x1c8 */
    int32_t abortFlag;      /* G+0x1cc */
    int32_t resultsDone;    /* 0x8c1857a8 */
} EvrCarChallenge;

/* 0x8c0c2ad8, single player: pass if s->lapBest <= evrRequested(s). challengeCar is the car
 * index of the race's Car= name (0x8c013d70). */
void evrWriteCarChallenge(EventResultState *s, EvrCarChallenge *c, int32_t challengeCar);
/* The mode-8 path of the results routine 0x8c0c35dc: driver byte (0x8c0c281a), completed flag,
 * writer or slot release, end flags. Uses s->completed, lapBest, record, stage, circuitIndex.
 * Not included: Time Attack circuit/best-lap updates (0x8c0c29e0, 0x8c0c2d48), best-record and
 * chapter tables (0x8c06c4e0 skips mode 8, 0x8c06c428), the unlock pass (0x8c0194ac). */
void evrCarChallengeResults(EventResultState *s, EvrCarChallenge *c, int32_t challengeCar);

/* ---- E27: TIME ATTACK (mode 2) side effects of the results routine 0x8c0c35dc (qa/evidence/E27-time-attack-side-effects.md;
 * tools/check_ta_results.py). The best lap itself is savesTimeAttackImprove (0x8c0c2d48). */
typedef struct {
    int32_t hiredCar;       /* G+0xbc: >= 0 is a hired car (Time Attack kinds 9 and 10), reset to -1 by the results */
    int32_t garageSlot;     /* G+0x3e0 */
    float driven;           /* D+0x30: the car's mileage, started from the garage record +0x24 */
    float lastLap;          /* D+0x230: D+0x30 at the last completed lap, 0 before one */
    float odometer;         /* garage slot +0x24, in and out */
    float distanceTotal;    /* G+0x594, in and out */
    bool bestLapStored;     /* out: 0x8c0c2d48 runs (hired car: only for a completed run) */
    bool distanceStored;    /* out: 0x8c0557a0 ran (never in a hired car) */
    bool unlockPass;        /* out: 0x8c0194ac ran (record flag 8) */
    int32_t newBestShown;   /* out: G+0x1c8 side word 0x8c18620c */
    int32_t abortFlag;      /* out: 0x8c186210; a Time Attack never sets it (flag 4 is set first) */
} EvrTimeAttack;
/* 0x8c0c35dc for mode 2: record flag 4 at once, the hired-car or garage branch, 0x8c0557a0 (value D+0x230, or D+0x30
 * while D+0x230 is 0) for a garage car whether the run was completed or not, then the flag tests. The caller applies
 * the best lap (0x8c0c2d48) first when bestLapStored says so and passes the resulting record flags in s->record. */
void evrTimeAttackResults(EventResultState *s, EvrTimeAttack *t);

/* E30: D+0x30, the mileage word that 0x8c0557a0 stores. Start (race setup 0x8c01c272, copied by 0x8c012290): the
 * garage record's +0x24 when eventCar (0x8c186100) < 0 and the stage mode is not 8, else the staged record float
 * 0x8c536918 (0.0 from the hired launch 0x8c0b2128; for a loaded trial 0x8c0b2a38 the saved snapshot 0x8c1a4180, which the
 * trial saver 0x8c0b2c60 fills with the garage odometer: E30 section 2). The growth per car update (0x8c0c8b80) is evdTick in
 * event_distance.c; start it with evdStartAt(&d, evrMileageStart(...)). */
float evrMileageStart(int32_t eventCar, int32_t stageMode, float garageOdometer, float stagedMileage);

#endif
