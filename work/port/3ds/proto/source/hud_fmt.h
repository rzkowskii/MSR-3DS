/* r2-hud: original HUD time-string formatter (MSR.BIN FUN_8c07d0da), lane-local port. */
#ifndef R2_HUD_FMT_H
#define R2_HUD_FMT_H
#include <stddef.h>
/* Writes the retail string for a time in milliseconds into out (>=16 bytes).
   Negative clamps to 0; >= 36000000 gives "-:--.---". Returns out. */
char *hud_fmt_time(char *out, size_t cap, long ms);
/* MSR.BIN FUN_8c07d33a: the remaining-time clock, one decimal place. out >= 16 bytes. */
char *hud_fmt_left(char *out, size_t cap, long ms);
/* MSR.BIN FUN_8c07d550: signed split delta ("+0.000", "-1'01.234", "+1:00'00.000"). out >= 16 bytes. */
char *hud_fmt_delta(char *out, size_t cap, long ms);
#endif
