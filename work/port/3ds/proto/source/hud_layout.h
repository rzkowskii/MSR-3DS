/* r2-hud: retail HUD panel anchors in the original 640x480 logical canvas (MSR.BIN 0x8c079xxx-0x8c07dxxx),
   plus the 640x480 -> 3DS top-screen (400x240) placement policy. */
#ifndef R2_HUD_LAYOUT_H
#define R2_HUD_LAYOUT_H

typedef enum { HUD_VIEW_SINGLE = 0, HUD_VIEW_STACKED, HUD_VIEW_SIDE } HudView;
/* HUD_VIEW_SINGLE: _DAT_8c188f24 == 0.  STACKED: _DAT_8c1a410c == 1 (players stacked, y step 0xF0).
   SIDE: otherwise (players side by side, x step 0x140). */

typedef enum { HUD_A_LEFT = 0, HUD_A_RIGHT, HUD_A_CENTER } HudAnchor;

typedef enum {
    HUD_P_LAP_COUNTER,   /* 07b17e  "LAP %dof%d"                  */
    HUD_P_THIS_LAP,      /* 07b93c  "This Lap" + value            */
    HUD_P_TARGET_TIME,   /* 07b5aa  "Target Time" + value         */
    HUD_P_YOUR_BEST,     /* 07b7a8  "Your Best" + value (row 0/1) */
    HUD_P_FASTEST_LAP,   /* 07c880  "Fastest Lap" + value         */
    HUD_P_AVERAGE_LAP,   /* 07ca60  "Average Lap" + value         */
    HUD_P_TARGET_ROW,    /* 07b6ac  "TARGET" + value (y+0xA0)     */
    HUD_P_RACE_TIME,     /* 079a8e  "RACE TIME" + value           */
    HUD_P_DISTANCE,      /* 07994c  "Distance" + "%dm"            */
    HUD_P_WRONG_WAY,     /* 07cc88 / 079884  wrong way (centre)   */
    HUD_P_FINISH,        /* 07cff2  "FINISH!"/"FAILED!"           */
    HUD_P_VERDICT,       /* 079b80  "YOU WIN"/"YOU LOSE"/"OUT OF TIME" */
    HUD_P_POSITION,      /* 07b30e/07b4a0  race position, scale 1.5 */
    HUD_P_COUNT
} HudPanel;

typedef struct { int x, y; HudAnchor anchor; } HudPos;

/* Label/first-line position of a panel in 640x480 logical px. `row` only matters for YOUR_BEST
   (row 1 adds 0x3C). Player is 0 or 1. */
HudPos hud_panel_pos(HudPanel p, HudView view, int player, int row);
const char *hud_panel_name(HudPanel p);

/* Retail line step: the value line sits one large-font height (font +0x300) below the label. */

/* --- 3DS top screen policy (docs/DECISIONS.md D14) --- */
#define HUD_TOP_W 400
#define HUD_TOP_H 240
#define HUD_TOP_OX 40    /* 320x240 4:3 frame centred inside 400x240 (uniform 0.5x scale of 640x480) */
/* Uniform 4:3 centred mapping: x' = 40 + x * 0.5, y' = y * 0.5 (same frame as menus_fe_draw.c). */
int hud_top_x_left(int x640);
int hud_top_x_right(int x640);
int hud_top_y(int y480);
#endif
