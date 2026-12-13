/* r2-hud: compose the retail-look race HUD into an ARGB canvas.
   hud_compose_native: 640x480 logical canvas with retail coordinates (for comparing with captures).
   hud_compose_top:    3DS top screen 400x240 (policy in hud_layout.h). Bottom-screen touch dashboard untouched. */
#ifndef R2_HUD_COMPOSE_H
#define R2_HUD_COMPOSE_H
#include "hud_text.h"
#include "hud_layout.h"

#define HUD_NO_TIME 36000000L   /* retail sentinel: formatter prints "-:--.---" */
#define HUD_BLANK (-1L)         /* this_lap_ms: label with no value; fastest_ms: panel left out */

/* Panels the original's race HUD dispatcher 0x8c079054 draws besides "This Lap" (single player view). */
enum { HUD_MSG_NONE = 0, HUD_MSG_UNLUCKY, HUD_MSG_WATCH_OUT, HUD_MSG_WRONG_WAY,
       HUD_MSG_KUDOS_TEXT,   /* "WEY HEY!" and the Kudos mark */
       HUD_MSG_KUDOS_MARK }; /* the mark alone */

enum {
    HUD_SHOW_TARGET = 1,          /* "Target Time"   07b5aa, top right                               */
    HUD_SHOW_YOUR_FASTEST = 2,    /* "Your Fastest"  07c6de(1), second right row, once a lap exists  */
    HUD_SHOW_FASTEST = 4,         /* "Fastest Lap"   07c6de(0), top right, once a lap exists         */
    HUD_SHOW_RACE_FASTEST = 8,    /* "Fastest Lap"   07c880, top right, dashes before a lap          */
    HUD_SHOW_YOUR_BEST = 16,      /* "Your Best"     07b7a8(1), second right row                     */
    HUD_SHOW_AVERAGE = 32,        /* "Average Lap"   07ca60, second right row                        */
    HUD_SHOW_LAPS = 64,           /* "LAP %dof%d"    07b17e                                          */
    HUD_SHOW_POSITION = 128,      /* race position   07b30e / 07b4a0                                 */
    HUD_SHOW_TIME_LEFT = 256,     /* remaining time  07acd4                                          */
    HUD_SHOW_THIS_LAP = 512,      /* "This Lap"      07b93c (omitted in CHALLENGE subtypes 5..9)     */
    HUD_SHOW_CHALLENGE = 1024,    /* CHALLENGE panel 05346e (mode 6 subtypes 5, 6, 7, 9, 10)         */
    HUD_SHOW_TOP_LAPS = 2048,     /* "TOP N LAPS" + "TARGET" 07c554 + 07b6ac (hotlap subtypes 2..4)  */
    HUD_SHOW_YOUR_BEST_LEFT = 4096, /* "YOUR BEST"   07c46c (hotlap subtype 5)                         */
    HUD_SHOW_SPLIT = 8192         /* split delta 07c062/c1a2/bee8/974e + SPLIT TIME banner 07c30c    */
};
/* mode = the original's race mode 0..8 (_DAT_8c18611c, same numbers as EventMode); subtype = hotlap or challenge type.
   Returns the HUD_SHOW_* set, or -1 for an unused subtype/mode whose panels are not ported. */
int hud_mode_panels(int mode, int subtype);

typedef struct {
    int  mode, subtype;
    int  lap, laps_total;          /* lap = 0-based current lap (-1 before start line hides, 0x8c07b17e); laps_total 0 hides */
    long this_lap_ms, target_ms;   /* HUD_NO_TIME prints "-:--.---"; target_ms <= 0 hides the panel */
    long best_ms;                  /* "Your Best": 0 or HUD_NO_TIME hides */
    long fastest_ms, average_ms;   /* 0 or HUD_NO_TIME = no lap yet. fastest_ms: modes 3 and 5 the fastest lap of
                                      any car (0x8c1a3fb8), else the standing record (0x8c1a3fa4) */
    long left_ms, bonus_ms;        /* remaining time + optional bonus line (07acd4: G+0xcc, G+0xd0) */
    float rpm, max_revs;           /* car+0x304, car+0x220: the needle */
    int  gear;                     /* -1 R, 0 N, 1..6 */
    int  speed;                    /* integer speed in units */
    const char *units;             /* "MPH" / "KPH" */
    int  message;                  /* HUD_MSG_*: the one-player message area 0x8c07cc88 */
    int  countdown_on, countdown;  /* the start countdown 0x8c07afb6: digit, 0 = GO */
    float countdown_fraction;      /* of the digit's second: the fade */
    int  finish_state;             /* 0 none, 1 FINISH!, 2 FAILED! */
    int  position;                 /* 1-based, 0 hides */
    /* CHALLENGE panel 0x8c05346e (mode 6 subtypes 5, 6, 7, 9, 10) */
    int  challenge_fail;           /* G+0x1d8: suppresses challenge panel */
    int  challenge_target;         /* 0x8c113b7c: target in display units or overtakes */
    int  challenge_count;          /* G+0x1e0c4: overtakes or non-zero when lapped */
    float challenge_top_kmh;       /* G+0x1e078: best speed in km/h */
    float challenge_speed_sum_kmh; /* G+0x1e084: sum of split speeds in km/h */
    int  challenge_lap;            /* D+0x1ee (-1 before start line) */
    int  challenge_split;          /* D+0x1ec (-1 before start line) */
    /* Hotlap subtypes 2..4: sorted best laps (< 0 omits line, 0 or HUD_NO_TIME prints dashes) */
    long top_laps[5];
    /* Split delta (07c062/07c1a2/07bee8/07974e) and SPLIT TIME banner (07c30c) */
    int  split_on;                 /* non-zero once lap * sectors + split > 0 */
    long split_age_ms;             /* ms since the split delta crossing (also banner age when split_banner_age_ms == 0) */
    long split_banner_age_ms;      /* > 0 overrides banner age (One-on-One: player crossing vs trailing-car gap stamp) */
    int  split_delta_valid;        /* non-zero when a valid reference split exists */
    long split_delta_ms;           /* signed delta: <= 0 blue (ahead/faster), > 0 red (behind/slower) */
    int  split_blink_ms;           /* 500 normally, 666 in One-on-One (07974e) */
    /* Odometer (0x8c0ad564): D+0x30 in metres */
    int  odometer_on;
    float odometer_m;
} HudState;

/* ox/oy shift every element (the Flycast captures show a constant +13 px, 0 shift). */
void hud_compose_native(HudGfx *g, const HudState *st, int ox, int oy);
void hud_compose_top(HudGfx *g, const HudState *st);
/* Pre-race flyby captions (0x8c0740c4): BIG font, 0xC0C0C0, shadow alpha 0.75f (191/255),
 * left-aligned at (32, 383) "%s," (city) and (32, 410) "%s, %s" (area, 12-hour clock). */
void hud_compose_flyby_native(HudGfx *g, const char *city, const char *area, const char *clock, int ox, int oy);
void hud_compose_flyby_top(HudGfx *g, const char *city, const char *area, const char *clock);
/* Attract Demo in-race overlay (0x8c078bd4): optional faded banner at (24, 70), blinking MAIN.PAK sprite 3
 * REC dot at (24, 408), always-lit "REC" at (48, 410), blinking right-aligned "PRESS START BUTTON" at (592, 410). */
void hud_compose_attract_native(HudGfx *g, const char *banner, float banner_alpha,
                                int show_rec_icon, int show_press_start, int ox, int oy);
void hud_compose_attract_top(HudGfx *g, const char *banner, float banner_alpha,
                             int show_rec_icon, int show_press_start);

/* retail dial art: MAIN.PAK sprite 10 = page 3 (0,0); layout size of the cluster */
#define HUD_DIAL_W 138
#define HUD_DIAL_H 111

/* The needle of 0x8c0ad564 (vertices checked on the SH-4 oracle): four points of a triangle strip, centre (cx,cy),
 * angle rpm / max_revs * 235 - 135 degrees clockwise from straight up, 70 pixels long. */
void hud_needle(float rpm, float max_revs, float cx, float cy, float xy[8], uint32_t rgb[4]);
/* The countdown art's opacity 0..1 (0x8c07ae28), negative when nothing is drawn. */
float hud_countdown_alpha(int digit, float fraction);
/* The SPLIT TIME banner's opacity 0..1 (0x8c07c30c), negative when nothing is drawn. */
float hud_split_banner_alpha(long age_ms);
#endif
