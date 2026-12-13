/* The original's localised text records, read from the owner's pack file msr_text.bin
 * (tools/lang_pack.py). Strings are the original bytes: Latin-1 with the colour escapes
 * 0x80..0x9f, Shift-JIS for Japanese. A record is named by its address in MSR.BIN, which
 * is what the page data (fe_layout_extract.py, "help.record") carries.
 *
 * Pack: "MSRTEXT1", u32 count, u32 blobBytes, count x {u32 record, u32 off[6]} sorted by
 * record (off order en, de, fr, es, us, ja; 0xffffffff = the record has no such entry),
 * then the NUL-terminated strings. */
#ifndef MSR_TEXT_H
#define MSR_TEXT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MSR_TEXT_FILE "msr_text.bin"
#define MSR_TEXT_MAX_BYTES (512u * 1024u)

typedef struct {
	const uint8_t *rows, *blob;
	uint32_t count, blobBytes;
} MsrText;

/* Checks the whole pack. `data` must stay alive as long as `t` is used. */
bool msrTextOpen(MsrText *t, const void *data, size_t len);
/* The original's lookup (0x8c0b3300): English asks for the record's first string; another
 * language takes its own entry, and English when there is none. Japanese is returned only
 * when the caller can draw it (the original's flag byte), otherwise English.
 * NULL: the pack has no such record. */
const char *msrTextGet(const MsrText *t, uint32_t record, int lang, bool japaneseGlyphs);
/* The record whose English (or American) string equals `english`, or 0. For the few labels that exist as
 * a record (the American spellings); every other button label is one English literal. */
uint32_t msrTextRecordOf(const MsrText *t, const char *english);

/* Context read by FUN_8c063aec when expanding a '*'-prefixed record. Any NULL string expands
 * to ""; a zeroed struct is valid for records that only use colour and [CR] tokens. */
typedef struct {
	int32_t raceTimeMs;          /* eventDef+0x14 -> [RACE_TIME] (0x8c07d22e) */
	int32_t raceRecordMs;        /* record ms -> [RACE_RECORD] (0x8c07d0da) */
	const char *playerCar;       /* [PLAYER_CAR] */
	const char *challengeCar;    /* [CHALLENGE_CAR] */
	const char *opponentCar;     /* [OPPONENT_CAR] */
	float playerCarScale;        /* [PLAYER_CAR_SCALE] "(CPF %.1f)" */
	float garageCarScale;        /* [GARAGE_CAR_SCALE] "%.1f" */
	float challengeCarScale;     /* [CHALLENGE_CAR_SCALE] "(CPF %.1f)" */
	float opponentCarScale;      /* [OPPONENT_CAR_SCALE] "(CPF %.1f)" */
	float averageScale;          /* [AVERAGE_SCALE] "%.1f" (empty when numOpponents == 0) */
	int32_t numOpponents;        /* [NUM_OPPONENTS] */
	int32_t laps;                /* [LAPS], [LAP_TEXT] ("lap" / "laps") */
	int32_t rounds;              /* [ROUNDS] */
	int32_t currentRound;        /* 0-based -> [CURRENT_ROUND] prints +1 */
	const char *currentCircuit;  /* [CURRENT_CIRCUIT] */
	const char *currentCity;     /* [CURRENT_CITY] */
	bool hotlapAverage;          /* [HOTLAP_MODE] "AVERAGE" vs "FASTEST" */
	float targetValue;           /* [OVERTAKE] (int) and [SPEED] (int, / 1.6093f if miles) */
	bool miles;                  /* [SPEED] unit scale and [SPEED_UNITS] "MPH" / "KPH" */
	int32_t blocks;              /* [BLOCKS] */
} MsrTextVars;

/* Expands a '*'-prefixed record identically to FUN_8c063aec (30 tokens at 0x8c113af0). Colour
 * escapes (0x81..0x86, 0x92) are suppressed when `japanese` is true; '[CR]' always emits '\r';
 * unmatched '[' tokens pass through verbatim. Non-'*' strings are copied verbatim. Always
 * NUL-terminates `out` when `outSize > 0` and returns the number of bytes written (excluding NUL). */
size_t msrTextExpand(const char *src, const MsrTextVars *vars, bool japanese, char *out, size_t outSize);
#endif
