#ifndef MSR_KUDOS_INPUTS_H
#define MSR_KUDOS_INPUTS_H
/* Score inputs from the frontend pack, for any car on any circuit: the car Scale
 * column of the J rows, the S rows (opponent cars) and the GENERAL CAR times.
 * The original reads the same values from its car table (0x8c05b7aa player,
 * 0x8c05b6ec opponents); qa/evidence/E15-kudos-all-kinds.md.
 * Both return false for a pack without those columns (the race's .kudos file is
 * then the only source) or a car the pack does not list. */
#include "kudos_asset.h"
#include "menus_pack.h"

/* HOTLAP, TIMED RUN and CHALLENGE of the chapter whose stored stage byte is `chapter` (0-based, kudos_setup.h). */
bool kudosInputsSolo(const MenusPack *pack, const char *carId, int32_t chapter, int32_t targetMs,
                     KudosContext *out);
/* ONE ON ONE and STREET RACE: race slot `race`. */
bool kudosInputsVersus(const MenusPack *pack, const char *carId, int race, KudosCars *out);
#endif
