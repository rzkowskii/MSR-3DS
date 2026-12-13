/* Retail screens 8 to 10: save select (0x8c0b674e), player details (0x8c0c10b0) with the name
 * keyboard (0x8c0c07a0), the three message boxes, file save (0x8c0703c0) and the saving page
 * (0x8c06fa92). menus_flow.c decides; menus_profile.c does the card work.
 *
 * Left out, because they are the Dreamcast memory card's: the device pictures and socket name, the
 * file's refresh rate and size in blocks, the file manager (greyed) and the progress bar's fill. Also
 * left out: the garage cars' wordmarks on the file panel (not wired). */
#include <stdio.h>
#include "menus_fe.h"
#include "menus_fe_pack.h"

static bool saveSelect(const MenusFlow *f) { return f->state == MENUS_SAVE_SELECT; }
static bool saveEnabled(const MenusFlow *f, int i)
{
	return i != MENUS_SAVE_PREV && i != MENUS_SAVE_NEXT && (i != MENUS_SAVE_LOAD || f->profileFile);
}
static uint32_t saveConds(const MenusFlow *f)
{
	return f->profileFile ? 1u << FE_COND_FILE : 1u << FE_COND_NO_FILE;
}
/* The file panel's values; the original takes the date from the memory card's directory. */
static void saveValues(const MenusFlow *f, const char *value[128])
{
	static char kudos[24], date[3][8], hour[4], minute[4];
	value['F'] = f->file.first;
	value['N'] = f->file.nick;
	value['L'] = f->file.last;
	snprintf(kudos, sizeof kudos, "%.1f", (double)f->file.kudos);
	value['K'] = kudos;
	const uint32_t *t = f->file.stamp;   /* hour, minute, second, day, month, year */
	if (!t[5] || t[0] > 23 || t[1] > 59 || t[3] > 31 || t[4] > 12 || t[5] > 9999) return;
	snprintf(date[0], sizeof date[0], "%u", (unsigned)t[4]);
	snprintf(date[1], sizeof date[1], "%u", (unsigned)t[3]);
	snprintf(date[2], sizeof date[2], "%u", (unsigned)t[5]);
	snprintf(hour, sizeof hour, "%u", (unsigned)(t[0] % 12 ? t[0] % 12 : 12));
	snprintf(minute, sizeof minute, "%02u", (unsigned)t[1]);
	value['m'] = date[0];
	value['d'] = date[1];
	value['y'] = date[2];
	value['h'] = hour;
	value['n'] = minute;
	value['p'] = t[0] >= 12 ? "pm" : "am";
}

static bool details(const MenusFlow *f) { return f->state == MENUS_PLAYER_DETAILS; }
static bool detailsEnabled(const MenusFlow *f, int i) { return i != MENUS_DETAILS_CONTINUE || menusDetailsComplete(f); }
static void nameValues(const MenusFlow *f, const char *value[128])
{
	value['F'] = f->names[MENUS_NAME_FIRST];
	value['N'] = f->names[MENUS_NAME_NICK];
	value['L'] = f->names[MENUS_NAME_LAST];
}

static bool entry(const MenusFlow *f, int field) { return f->state == MENUS_NAME_ENTRY && f->nameField == field; }
static bool entryFirst(const MenusFlow *f) { return entry(f, MENUS_NAME_FIRST); }
static bool entryNick(const MenusFlow *f) { return entry(f, MENUS_NAME_NICK); }
static bool entryLast(const MenusFlow *f) { return entry(f, MENUS_NAME_LAST); }
static void entryValues(const MenusFlow *f, const char *value[128]) { value['E'] = f->nameEdit; }

static bool box(const MenusFlow *f, MenusConfirmKind kind) { return f->state == MENUS_CONFIRM && f->confirm == kind; }
static bool knownAs(const MenusFlow *f) { return box(f, MENUS_CONFIRM_KNOWN_AS); }
static bool noSave(const MenusFlow *f) { return box(f, MENUS_CONFIRM_NO_SAVE); }
static bool overwrite(const MenusFlow *f) { return box(f, MENUS_CONFIRM_OVERWRITE); }
static const char *underDetails(const MenusFlow *f) { (void)f; return "player_details"; }
static const char *underFileSave(const MenusFlow *f) { return f->fileSaveNew ? "file_save_new" : "file_save_home"; }

/* File save from Home has no PROCEED WITHOUT SAVE: three buttons for the flow's items 0, 2 and 3. */
static bool fileHome(const MenusFlow *f) { return f->state == MENUS_FILE_SAVE && !f->fileSaveNew; }
static bool fileNew(const MenusFlow *f) { return f->state == MENUS_FILE_SAVE && f->fileSaveNew; }
static bool fileEnabled(const MenusFlow *f, int item) { (void)f; return item != MENUS_FILE_MANAGER; }
static int fileHomeItem(const MenusFlow *f, int button) { (void)f; return button ? button + 1 : 0; }
static int fileHomeFocus(const MenusFlow *f) { return f->cursor > 0 ? f->cursor - 1 : 0; }

static bool saving(const MenusFlow *f) { return f->state == MENUS_SAVING; }

const MenusFeScreen menusScrSaveSelect = {.page = "save_select", .matches = saveSelect, .enabled = saveEnabled,
	.conds = saveConds, .values = saveValues, .hints = FE_HINT_A | FE_HINT_B | FE_HINT_MOVE};
const MenusFeScreen menusScrDetails = {.page = "player_details", .matches = details, .enabled = detailsEnabled,
	.values = nameValues, .hints = FE_HINT_A | FE_HINT_B | FE_HINT_MOVE};
const MenusFeScreen menusScrNameFirst = {.page = "name_first", .matches = entryFirst, .values = entryValues,
	.tapPresses = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrNameNick = {.page = "name_nick", .matches = entryNick, .values = entryValues,
	.tapPresses = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrNameLast = {.page = "name_last", .matches = entryLast, .values = entryValues,
	.tapPresses = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrKnownAs = {.page = "known_as", .matches = knownAs, .values = nameValues,
	.under = underDetails, .sideways = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrNoSave = {.page = "no_save", .matches = noSave, .under = underFileSave,
	.sideways = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrOverwrite = {.page = "overwrite", .matches = overwrite, .under = underFileSave,
	.sideways = true, .hints = FE_HINT_A | FE_HINT_MOVE};
const MenusFeScreen menusScrFileSaveHome = {.page = "file_save_home", .matches = fileHome, .enabled = fileEnabled,
	.item = fileHomeItem, .focus = fileHomeFocus, .hints = FE_HINT_A | FE_HINT_B | FE_HINT_MOVE};
const MenusFeScreen menusScrFileSaveNew = {.page = "file_save_new", .matches = fileNew, .enabled = fileEnabled,
	.hints = FE_HINT_A | FE_HINT_B | FE_HINT_MOVE};
const MenusFeScreen menusScrSaving = {.page = "saving", .matches = saving};
