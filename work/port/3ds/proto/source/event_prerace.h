#ifndef MSR_EVENT_PRERACE_H
#define MSR_EVENT_PRERACE_H
/* What the player may ask for before a STREET RACE or a CHALLENGE
 * (pre-race page 0x8c06581c; qa/evidence/E16, E17 and E19). Needs the pack's R row;
 * older packs have none, so STREET RACE keeps the original default and a
 * CHALLENGE stays closed. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "menus_pack.h"

typedef struct { int value, low, high, step; } EvpChoice;

/* The proposed value and its range. saved* are the race's profile record. False
 * when the event has no such choice. */
bool evpChoice(const MenusEvent *event, bool mph, uint8_t savedFlags, int16_t savedField2, EvpChoice *out);
/* One line naming the requested value. */
void evpText(const MenusEvent *event, bool mph, int value, char *out, size_t capacity);
/* NULL when the CHALLENGE can run in this port; else the reason it is closed. */
const char *evpChallengeBlocker(const MenusEvent *event);

#endif
