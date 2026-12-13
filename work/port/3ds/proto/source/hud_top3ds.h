/* hud_top3ds.h: retail-look race HUD on the 3DS top screen (400x240), drawn with citro2d from the retail HUD
 * fonts/dial art the owner's pack carries (hud_fonts.bin + hud_page<N>.texf, made by tools/prepare_hud_pack.py from the
 * owner's MAIN.PAK). 3DS only. Layout and text rules are host-tested in hud_layout/hud_text/hud_compose. */
#ifndef MSR_HUD_TOP3DS_H
#define MSR_HUD_TOP3DS_H
#ifdef __3DS__
#include <3ds.h>
#include <stdbool.h>
#include "hud_compose.h"

/* dir: pack directory holding hud_fonts.bin and the hud_page*.texf files. false = assets missing (caller keeps its
 * built-in top HUD, see hudTop3dsError). Needs citro2d initialised. */
bool hudTop3dsOpen(const char *dir);
void hudTop3dsClose(void);
bool hudTop3dsReady(void);
/* Why the last hudTop3dsOpen returned false. */
const char *hudTop3dsError(void);
/* Call between C2D_SceneBegin(top) and the end of the frame; draws every element of *st. */
void hudTop3dsDraw(const HudState *st);
/* Pre-race flyby captions (0x8c0740c4 + 0x8c07d7c0) in the same D14 4:3 centred top frame. */
void hudTop3dsDrawFlyby(const char *city, const char *area, int hour, int minute);
/* Attract Demo in-race overlay (0x8c078bd4) in the same D14 4:3 centred top frame. */
void hudTop3dsDrawAttract(int bannerIndex, float bannerAlpha, bool showRecIcon, bool showPressStart);
#endif
#endif
