#ifndef MSR_MODES_RULES_H
#define MSR_MODES_RULES_H
/* Single/multiplayer mode rules, round 2 (lane r2-modes). Clean-room C99, no 3DS dependency.
 * Addresses: MSR.BIN, base 0x8c010000. Evidence and status in lanes/r2-modes/README.md.
 * Extends lanes/4.6 game_modes.h (not replaced). */
#include <stdbool.h>
#include <stdint.h>

/* ---- Quick race START RACE handler (LAB_8c0c1520), oracle-verified ----------------------
 * Fills the "TEST CHAMPIONSHIP" event record (record base 0x8c19c414, stride 0x28) with one
 * circuit entry (circuit id, laps), up to 5 opponents (car, colour) and the weather pair.
 * Mode byte = 3 (one on one) when exactly one opponent was added, else 5 (street race). */
#define MR_QR_SLOTS 5
typedef struct {
	int32_t circuitSel;          /* _DAT_8c188f34, index into the circuit table (>= 0) */
	int32_t laps;                /* option value 0x8c188f5c */
	int32_t weatherSel;          /* _DAT_8c188f84; -1 = random */
	int32_t slotDriver[MR_QR_SLOTS]; /* 0x8c188fb0.. : -1 = empty slot, else driver table index */
	int32_t slotColour[MR_QR_SLOTS]; /* 0x8c188fc4.. : colour index per slot */
	int32_t randomDraw;          /* value returned by FUN_8c02fb40 after FUN_8c02fc08 (used only when weatherSel == -1) */
} MrQuickIn;
typedef struct {
	const int32_t *circuitIdByIndex;   /* table 0x8c198ef0, stride 0x14: [sel] */
	int32_t (*carOf)(void *ctx, int32_t drv);                      /* 0x8c191c50 + drv*0x1bc */
	int32_t (*skinOf)(void *ctx, int32_t drv, int32_t colour);     /* 0x8c191d68 + drv*0x1bc + colour*0xc */
	void *ctx;
} MrQuickTables;
typedef struct {
	uint8_t mode;          /* record +0: DAT_8c18611c (3 or 5) */
	uint8_t oppCount;      /* record +1 */
	uint8_t flag2;         /* record +2: always 1 */
	int32_t circuitId;     /* circuit entry +0 */
	int32_t laps;          /* circuit entry +4 */
	int32_t weatherA;      /* circuit entry +8 */
	int32_t weatherB;      /* circuit entry +0xc */
	int32_t oppCar[MR_QR_SLOTS];     /* opponent struct +4, first oppCount valid */
	int32_t oppSkin[MR_QR_SLOTS];    /* opponent struct +0xc */
} MrQuickOut;
void mrQuickRaceBuild(const MrQuickIn *in, const MrQuickTables *t, MrQuickOut *out);

/* Weather/option value split used by START RACE and WATCH DEMO (decoded identically). */
void mrWeatherSplit(int32_t weatherSel, int32_t randomDraw, int32_t *a, int32_t *b);

/* ---- Quick race options of the setup page FUN_8c0c1bd0 (qa/evidence/E18) ---------------
 * Time of day (table 0x8c1171c4, word P+0x3310): 0 "Real", 1..24 = that hour at :30 (24 = midnight);
 * 0x8c01bbc4 copies it to 0x8c1a3f44 only for a quick race (kind 0xb).
 * Weather (table 0x8c117434, word P+0x2f40): -1 Random, then 0..7. */
#define MR_TOD_MAX 24
#define MR_WEATHER_RANDOM (-1)
#define MR_WEATHER_MAX 7
const char *mrWeatherName(int32_t weatherSel);
void mrTimeOfDayName(int32_t hour, char *out, int capacity);
/* The weather pair of one START RACE: a random choice draws rand() % 10 from the original generator
 * (0x8c02fc08, state advanced here) before mrWeatherSplit. */
void mrQuickWeather(int32_t weatherSel, uint32_t *randState, int32_t *rain, int32_t *fog);

/* ---- Time attack mode context (FUN_8c0c1476 / FUN_8c0c1434) --------------------------- */
typedef struct { int32_t mode18611c; int32_t kind186120; bool needsGhostFile; } MrTimeAttackLaunch;
/* item: 0 TIME ATTACK -> mode 2 kind 5; 1 GHOST ATTACK -> mode 2 kind 6 (loads "MSRGHOST");
 * 2 RECORD ATTACK -> FUN_8c06ca38 (internet record screen, no race). Quick race uses kind 0xb. */
bool mrTimeAttackLaunch(int item, MrTimeAttackLaunch *out);
#define MR_KIND_QUICK_RACE 0xb

/* ---- Multiplayer menus ----------------------------------------------------------------- */
#define MR_MP_SINGLE_COUNT 7
#define MR_MP_SERIES_COUNT 4
const char *mrMpSingleName(int i);          /* Head To Head ... Pursuit (FUN_8c0b8878) */
const char *mrMpSeriesName(int i);          /* Best Of... World Tour, Knock Out, Winner Stays On (FUN_8c0b8c04) */
bool mrMpSingleEnabled(int driverCount);                 /* all 7 need >= 2 drivers */
bool mrMpSeriesEnabled(int i, int driverCount);          /* min drivers 2,2,4,3 */
int  mrMpChampionshipRounds(int32_t requested);          /* clamp(requested, 3, 32), FUN_8c0bae00 */
int  mrMpChampionshipTotalRaces(int teamA, int teamB);   /* teamA * teamB (_DAT_8c18e724) */


/* ---- Multiplayer game-type setup (handlers LAB_8c0ba226..8c0babac) --------------------- */
typedef enum {
	MR_GT_NONE = 0, MR_GT_CHAMPIONSHIP = 1, MR_GT_TIME_ATTACK = 2, MR_GT_GHOST_ATTACK = 3, MR_GT_HEAD_TO_HEAD = 4,
	MR_GT_FIRST_TO_SPLIT = 5, MR_GT_MATCH_PLAY = 6, MR_GT_PURSUIT = 7, MR_GT_BEST_OF = 8, MR_GT_WORLD_TOUR = 9,
	MR_GT_KNOCK_OUT = 10, MR_GT_SPLIT_MATCH_PLAY = 11, MR_GT_WINNER_STAYS_ON = 12
} MrGameType;   /* _DAT_8c18e714 */
/* Option values from the MP option pages (page-owned words 0x8c1919a0..0x8c1919fc). */
typedef struct {
	int32_t championship;  /* 0x8c1919a0 */   int32_t timeAttack; /* a8 */  int32_t ghostAttack; /* b0 */
	int32_t headToHead;    /* b8 */           int32_t firstToSplit; /* c0 */ int32_t matchPlay; /* c8 */
	int32_t bestOfRounds;  /* d8 */           int32_t bestOfPlayers; /* dc */
	int32_t worldTourRounds; /* e0 */         int32_t worldTourClass; /* e4 */
	int32_t knockOut;      /* e8 (stored, use not decoded) */
	int32_t splitMatchPlay; /* f0 */          int32_t winnerStaysRounds; /* f8 */ int32_t winnerStaysPlayers; /* fc */
	int32_t quickRace;     /* 0x8c191998 */
} MrMpCfg;
typedef struct {
	int32_t gameType;      /* _DAT_8c18e714 */
	int32_t target;        /* _DAT_8c191908 (rounds / target score, per type) */
	int32_t aux;           /* _DAT_8c18e724 (players per round / total races), -1 if not written */
	int32_t flag3f58;      /* _DAT_8c1a3f58 after the call: 0, 1, or -1 = not written */
	bool timersSet;        /* _DAT_8c18e488/_DAT_8c18e48c = -10000 (Match Play types) */
} MrMpSetup;
/* Returns false for a type with no decoded pure setup. OBS for 2-7 (oracle), 8 9 10 12 and quick race transcribed. */
bool mrMpSetup(int gameType, const MrMpCfg *cfg, int driverCount, MrMpSetup *out);

/* ---- Split screen --------------------------------------------------------------------- */
typedef enum { MR_SPLIT_NONE = 0, MR_SPLIT_HORIZONTAL = 1, MR_SPLIT_VERTICAL = 2 } MrSplitType;
/* _DAT_8c1a410c. DC HUD anchor of the per-player lap-time text (FUN_8c07974e):
 * none (0x140,0x80), horizontal (0x140, p*0xf0+0x40), vertical (p*0x140+0xa0, 0x80) in 640x480 px. */
void mrSplitHudAnchor(int splitType, int player, int *x, int *y);
/* 3DS PROPOSAL (not decoded): rectangle of player p's view on a W x H screen. */
void mrSplitRect3ds(int splitType, int player, int w, int h, int *x, int *y, int *rw, int *rh);

/* ---- Rumble (FUN_8c0de200) ------------------------------------------------------------- */
typedef struct { int32_t flag3f40, flag3f3c, flag53b380; int16_t car344; int32_t car418; } MrRumbleIn;
/* The three flags are _DAT_8c1a3f40, _DAT_8c1a3f3c, _DAT_8c53b380 and must all be 0; car344/car418 are the
 * short at car+0x344 and int at car+0x418 of the player car (meaning UNKNOWN). */
/* Returns 1 = start vibration now, 0 = nothing, and updates *active (0x8c1191cc[player]).
 * enabled = profile VIB. PACK (single) or per-player flag (multiplayer). Maple call not modelled. */
int mrRumbleStep(bool enabled, const MrRumbleIn *in, int32_t *active);

#endif
