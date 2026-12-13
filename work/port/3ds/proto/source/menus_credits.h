/* menus_credits.h: retail MSR credits player (0x8c0e21d6, 0x8c0e18dc, 0x8c0e1e68).
 * Pure C99, host-tested. Loads owner-extracted fe/credits.bin (tools/credits_pack.py);
 * carries zero retail strings in source. Evidence: qa/evidence/V15-around-the-race.md. */
#ifndef MSR_MENUS_CREDITS_H
#define MSR_MENUS_CREDITS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MENUS_CREDITS_MUSIC_TRACK 23    /* "Club Paris" (TOKYO.AFS slot 5, 0x8c10a050, 0x8c06ab5e) */
#define MENUS_CREDITS_CARD_LIFE   270   /* frames @ 60 Hz (0x8c119b30 = 270.0f) */
#define MENUS_CREDITS_CARD_STEP   180   /* frames between card spawns (0x8c119b34 = 180.0f) */
#define MENUS_CREDITS_SCROLL_Y0   480.0f /* initial scroll Y (0x8c0e1e68) */
#define MENUS_CREDITS_SCROLL_DY   0.5f  /* 1 px every 2 frames = 30 px/s @ 60 Hz */
#define MENUS_CREDITS_LINE_STEP   24.0f /* vertical spacing per scroll line */

typedef struct {
	const char *first;
	const char *last;
	const char *role;
} MenusCreditCard;

typedef struct {
	const char *left;
	const char *right;
} MenusCreditLine;

typedef struct {
	uint8_t *buf;
	uint32_t cardCount;
	uint32_t scrollCount;
	MenusCreditCard *cards;
	MenusCreditLine *lines;
} MenusCreditsPack;

typedef enum {
	MENUS_CREDITS_PHASE_CARDS = 0,
	MENUS_CREDITS_PHASE_SCROLL = 1,
	MENUS_CREDITS_PHASE_DONE = 2
} MenusCreditsPhase;

typedef struct {
	const MenusCreditsPack *pack;
	MenusCreditsPhase phase;
	uint32_t frame;          /* frames elapsed in current phase */
	uint32_t totalFrames;
	float scrollY;           /* y of first scroll line in Phase 2 (480 -> negative) */
} MenusCreditsState;

/* Parse an in-memory "MSCR" credits.bin buffer (validates header, bounds, and CRC32). */
bool menusCreditsParse(MenusCreditsPack *out, const uint8_t *data, size_t size);
/* Load <root>fe/credits.bin from disk/SD. Returns false cleanly when absent or invalid. */
bool menusCreditsLoadFile(MenusCreditsPack *out, const char *path);
void menusCreditsFree(MenusCreditsPack *pack);

void menusCreditsStart(MenusCreditsState *st, const MenusCreditsPack *pack);
/* Advance one 60 Hz frame. Returns true when credits have finished (return to Chapter Select). */
bool menusCreditsStep(MenusCreditsState *st);

/* Retail 3-part card fade envelope (part 0=role 0x8c119af4, 1=first 0x8c119b08, 2=last 0x8c119b1c). */
float menusCreditsPartAlpha(int part, int ageFrames);

/* Active Phase-1 card index (most recently spawned card whose age < 270), or -1 if none. */
int menusCreditsActiveCard(const MenusCreditsState *st, int *outAge);

/* Format up to maxLines currently visible display lines (for host/3DS view rendering). */
int menusCreditsFormatView(const MenusCreditsState *st, char (*outLines)[65], int maxLines);

#endif
