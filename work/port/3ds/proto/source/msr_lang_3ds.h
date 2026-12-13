/* The game's language and text, for the frontend and the HUD. Call msrLangBoot once. */
#ifndef MSR_LANG_3DS_H
#define MSR_LANG_3DS_H
#include <stddef.h>
#include <stdint.h>
#include "msr_lang.h"
#include "msr_text.h"

/* Asks the console for its language (CFGU) and reads <root>msr_text.bin. Logs one TEXT line. */
void msrLangBoot(const char *root);
/* The language in use (msrLangPort of the console setting). */
int msrLangCurrent(void);
/* The text of an original record in that language; NULL without the pack or the record. */
const char *msrTr(uint32_t record);
/* The translation of an original English label, or `english` itself when the original has none. */
const char *msrTrLabel(const char *english);
/* Expands a '*'-prefixed record using the active Japanese-glyph capability flag (0x8c063aec). */
size_t msrTrExpand(const char *src, const MsrTextVars *vars, char *out, size_t outSize);
#endif
