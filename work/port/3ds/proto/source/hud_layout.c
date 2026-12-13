#include "hud_layout.h"

/* Every branch below transcribes the decompiled panel function named in hud_layout.h; the ones marked (O)
   in README were also run on the SH-4 oracle with hooks on the text primitives. */
HudPos hud_panel_pos(HudPanel p, HudView v, int pl, int row)
{
    HudPos r = { 0, 0, HUD_A_LEFT };
    int st = v == HUD_VIEW_STACKED, sd = v == HUD_VIEW_SIDE;
    switch (p) {
    case HUD_P_LAP_COUNTER:                                   /* 07b17e (O single) */
        r.anchor = HUD_A_LEFT; r.x = 16; r.y = 432;
        if (st) r.y = pl * 240 + 200; else if (sd) r.x = pl * 320 + 16;
        break;
    case HUD_P_THIS_LAP:                                      /* 07b93c (O single) */
        r.anchor = HUD_A_LEFT; r.x = 16; r.y = 32;
        if (st) r.y = pl * 240 + 32; else if (sd) r.x = pl * 320 + 16;
        break;
    case HUD_P_TARGET_TIME:                                   /* 07b5aa (O single) */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32;
        if (st) r.y = pl * 240 + 32; else if (sd) r.x = pl * 320 + 304;
        break;
    case HUD_P_YOUR_BEST:                                     /* 07b7a8 (O single, row 0) */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32;
        if (st) r.y = pl * 240 + 32; else if (sd) r.x = pl * 320 + 304;
        if (row) r.y += 60;
        break;
    case HUD_P_FASTEST_LAP:                                   /* 07c880 (O): fixed */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32;
        break;
    case HUD_P_AVERAGE_LAP:                                   /* 07ca60 (O single): label at y+0x3C */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32 + 60;
        if (st) r.y = pl * 240 + 32 + 60; else if (sd) r.x = pl * 320 + 304;
        break;
    case HUD_P_TARGET_ROW:                                    /* 07b6ac (O single): y+0xA0 */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32 + 160;
        if (st) r.y = pl * 240 + 32 + 160; else if (sd) r.x = pl * 320 + 304;
        break;
    case HUD_P_RACE_TIME:                                     /* 079a8e (decompile only) */
        r.anchor = HUD_A_LEFT; r.x = 16; r.y = 32;
        if (st) r.y = pl * 240 + 32; else r.x = pl * 320 + 16;
        break;
    case HUD_P_DISTANCE:                                      /* 07994c (decompile only) */
        r.anchor = HUD_A_RIGHT; r.x = 624; r.y = 32;
        if (st) r.y = pl * 240 + 32; else r.x = pl * 320 + 304;
        break;
    case HUD_P_WRONG_WAY:                    /* one player: 07cc88 (O); two: 079884 (O side view: 160,200) */
        r.anchor = HUD_A_CENTER;
        if (v == HUD_VIEW_SINGLE) { r.x = 320; r.y = 127; }
        else if (st) { r.x = 320; r.y = pl * 240 + 100; } else { r.x = pl * 320 + 160; r.y = 200; }
        break;
    case HUD_P_FINISH:                                        /* 07cff2 (decompile only) */
        r.anchor = HUD_A_CENTER;
        if (v == HUD_VIEW_SINGLE) { r.x = 320; r.y = 160; }
        else if (st) { r.x = 320; r.y = pl * 240 + 64; }
        else { r.x = pl * 320 + 160; r.y = 160; }
        break;
    case HUD_P_VERDICT:                                       /* 079b80 (decompile only) */
        r.anchor = HUD_A_CENTER;
        if (st) { r.x = 320; r.y = pl * 240 + 120; } else { r.x = pl * 320 + 160; r.y = 240; }
        break;
    case HUD_P_POSITION:                                      /* 07b30e -> 07b4a0(x,y,n) (decompile only) */
        r.anchor = HUD_A_LEFT; r.x = 20; r.y = 384;
        if (st) { r.x = 20; r.y = pl * 240 + 144; } else if (sd) r.x = pl * 320 + 20;
        break;
    default: break;
    }
    return r;
}

const char *hud_panel_name(HudPanel p)
{
    static const char *n[HUD_P_COUNT] = { "LAP_COUNTER", "THIS_LAP", "TARGET_TIME", "YOUR_BEST", "FASTEST_LAP",
        "AVERAGE_LAP", "TARGET_ROW", "RACE_TIME", "DISTANCE", "WRONG_WAY", "FINISH", "VERDICT", "POSITION" };
    return (unsigned)p < HUD_P_COUNT ? n[p] : "?";
}

int hud_top_x_left(int x640)  { return HUD_TOP_OX + x640 / 2; }
int hud_top_x_right(int x640) { return HUD_TOP_OX + x640 / 2; }
int hud_top_y(int y480)       { return y480 / 2; }
