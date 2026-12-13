#ifndef MSR_EVENT_CARCHALLENGE_H
#define MSR_EVENT_CARCHALLENGE_H
/* Entry to a CAR CHALLENGE from the Garage (qa/evidence/E10, E17). The original
 * offers it for a car of an opened group while an empty garage slot is selected
 * (0x8c0c74b8, 0x8c0c6ea2, 0x8c052594), fixes the car and lets the player pick
 * its options. This port lists those cars and offers the colour (one vehicle
 * row per paint); windows, transmission, ABS and the numberplate of the new car
 * are not chosen here. */
#include <stddef.h>
#include "menus_flow.h"

/* Car indexes with a challenge in an opened group, in car order. */
int evcCars(const MenusFlow *flow, int out[], int capacity);
/* Why the car cannot be challenged for, NULL when it can. */
const char *evcBlocker(const MenusFlow *flow, int car);
/* 1-based vehicle row of the car next to `from` in direction `step` (-1, 0, 1);
 * 0 when the pack has no vehicle of the car. */
int evcVehicle(const MenusFlow *flow, int car, int from, int step);
/* True when `race` is the challenge now selected. */
bool evcSelected(const MenusFlow *flow, int race);
/* Select the car's race with the challenge car; false leaves a message. */
bool evcBegin(MenusFlow *flow, int car);
/* Give the player's own car back (left without earning). */
void evcCancel(MenusFlow *flow);
void evcLine(const MenusFlow *flow, int car, char *out, size_t capacity);

#endif
