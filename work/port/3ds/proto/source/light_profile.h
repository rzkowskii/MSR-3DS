/* Scene world-light vector, global 0x8c1147b4 (3 floats), lane r2-lighting.
 * Retail: reset to (1,1,1) at 0x8c03b3fc (inside the init 0x8c03b3e2 that also resets the camera view presets).
 * Written (per frame) only by eight menu and results car displays (functions 0x8c0554dc, 0x8c0afffc, 0x8c0b018c,
 * 0x8c0b7e48, 0x8c0bc3a4, 0x8c0c5234, 0x8c0e536c, 0x8c0e7372) as
 *     light = ( sinf(spin), 1.0, cosf(spin) ),  spin = car record +0x7c = wheel 0 spin angle (rad, wrapped at 20 pi)
 * using the bit-exact retail sinf/cosf (msr_trig). In a race, after the reset, only 0x8c08fddc writes it: it normalises
 * the vector in place, which keeps the direction; day and night are the same (qa/evidence/V2-time-of-day.md). */
#ifndef MSR_LIGHT_PROFILE_H
#define MSR_LIGHT_PROFILE_H
void lightProfileDefault(float out[3]);                 /* 0x8c03b3fc: (1,1,1) */
void lightProfileFromSpin(float spin,float out[3]);     /* 0x8c0b0122..0x8c0b013c shape */

/* Menu and results car displays (T5, V10; qa/evidence/V10-car-display-light.md). Every one of the eight writers first adds the
 * literal 0.02f (0x3ca3d70a) to all four wheel spins of the shown car (0x8c0c51e2) and only then stores the light from wheel
 * 0, so the light uses the spin AFTER the step. One call per display frame. */
#define LIGHT_PROFILE_DISPLAY_STEP 0.02f
float lightProfileDisplayStep(float spin);

/* The scene world light itself, global 0x8c1147b4. Read by the car drawing (render_car.c prepareVehicleLighting).
 * Reset to (1,1,1) by renderCarReset (the original's car module init 0x8c03b3e2 does it at 0x8c03b3fc). */
void lightWorldReset(void);
void lightWorldSetFromSpin(float spin);
const float *lightWorld(void);                          /* 3 floats */
#endif
