#include "hud_compose.h"
#include "hud_fmt.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

/* MAIN.PAK font slots loaded by race init 0x8c071320 ("frontend/main") -> FUN_8c054d98(2):
   _DAT_8c536a94 = 1 (19 px), _DAT_8c536ab4 = 2 (17 px), _DAT_8c536ab6 = 3 (12 px odometer). */
#define BIG 1
#define SMALL 2
#define ODO_FONT 3
#define SH_BIG_X 3
#define SH_BIG_Y 2
#define SH_SMALL_X 1
#define SH_SMALL_Y 1
#define COL_LABEL 0xC0C0C0u        /* FUN_8c079652 */
#define COL_THISLAP 0xC0C0A0u      /* FUN_8c07967c */
#define COL_ART 0xC0C0C0u          /* 0x8c0ad5a6 dial, 0x8c07cf00 Kudos mark */
#define COL_COUNTDOWN 0xC0C080u    /* 0x8c07ae28 */
#define COL_HIT 0xC03030u          /* 0x8c079692 */
#define COL_SPLIT_BLUE 0x3030C0u   /* 0x8c0796a6 */
#define COL_SPLIT_BANNER 0xC0C050u /* 0x8c079666 (0x8c07c30c) */
#define COL_AVERAGE 0xC0C0B0u      /* 07ca60 */
#define COL_LEFT 0xC0B050u         /* 07acd4 */
#define COL_LEFT_LOW 0xC06040u     /* 07acd4, below 5000 ms */
#define COL_BONUS 0x808080u        /* 07acd4, bonus line */
#define COL_ATTRACT_GREEN 0x80CF80u /* 0x8c078bd4 banner & "REC" */
#define COL_ATTRACT_PROMPT 0xA0A0A0u /* 0x8c060d8e "PRESS START BUTTON" */
#define REC_PAGE 0                 /* MAIN.PAK sprite 3 (_DAT_8c536aa2 = 3): page 0, (48, 36), 23x23 */
#define SPLIT_PAGE 1               /* MAIN.PAK sprite 2 ("SPLIT TIME", RGB565 page 1, 0,0, 223x31) */
#define ART_PAGE 2                 /* MAIN.PAK sprites 4..7 (3, 2, 1, GO) and 11 (the Kudos mark) */
#define MPH_DIVISOR 1.6093f        /* 0x3fcdfd8b at 0x8c0ad8f4, 0x8c053634, 0x8c05375c, 0x8c0538b4 */

void hud_needle(float rpm, float max_revs, float cx, float cy, float xy[8], uint32_t rgb[4])
{
    const float a = (rpm * 235.0f / max_revs - 135.0f) * 0.017453292f;
    const float ux = sinf(a), uy = -cosf(a), k = 70.0f * 0.046875f;
    /* tip, left of the tail, right of the tail, tail (the original's vertex order) */
    xy[0] = cx + 70.0f * ux;                 xy[1] = cy + 70.0f * uy;
    xy[2] = cx + k * (-3.0f * ux + uy);      xy[3] = cy + k * (-3.0f * uy - ux);
    xy[4] = cx + k * (-3.0f * ux - uy);      xy[5] = cy + k * (-3.0f * uy + ux);
    xy[6] = cx - k * 4.0f * ux;              xy[7] = cy - k * 4.0f * uy;
    rgb[0] = 0xFF0000; rgb[1] = 0x7F0000; rgb[2] = rgb[3] = 0xFF3030;
}

float hud_countdown_alpha(int digit, float fraction)
{
    if (digit != 0 && 0.2f > fraction) return -1.0f;
    if (fraction > 1.0f) fraction = 1.0f;
    if (fraction > 0.4f) return 1.0f;
    if (0.2f > fraction) return 0.0f;
    return (fraction - 0.2f) / 0.2f;
}

float hud_split_banner_alpha(long age_ms)
{
    if (age_ms <= 500 || age_ms >= 3000) return -1.0f;
    if (age_ms < 1000) return (float)(age_ms - 500) / 500.0f;
    if (age_ms <= 2500) return 1.0f;
    return (float)(3000 - age_ms) / 500.0f;
}

/* Every HUD string goes through here: tell the trace hook, then draw with the retail alignment rules. */
static void put(HudGfx *g, HudAnchor an, int font, int x, int y, const char *s, uint32_t col, int sx, int sy, int sn, int sd)
{
    if (g->text) g->text(g->ctx, (int)an, x, y, s);
    if (an == HUD_A_RIGHT) hud_text_draw_right(g, font, x, y, s, col, sx, sy);
    else if (an == HUD_A_CENTER) hud_text_draw_center(g, font, x, y, s, col, sx, sy, sn, sd);
    else hud_text_draw(g, font, x, y, s, col, sx, sy, sn, sd);
}

/* 0x8c0ad564 odometer: 5 whole digits + inverted tenth in font 3, rolling with 1 px mechanical carry lag. */
static void draw_odometer(HudGfx *g, const HudState *st, int dx, int dy)
{
    if (!st->odometer_on || g->fs->nfonts <= ODO_FONT) return;
    float dist = st->odometer_m / 1000.0f;
    if (st->units && !strcmp(st->units, "MPH")) dist /= MPH_DIVISOR;
    if (dist < 0.0f) dist = 0.0f;
    int whole = (int)dist;
    int tenths = (int)((dist - (float)whole) * 10.0f);
    if (tenths < 0) tenths = 0; else if (tenths > 9) tenths = 9;
    int sub = (int)(dist * 1000.0f) % 100;
    if (sub < 0) sub = 0;
    float roll = (float)(sub * 12) / 100.0f;
    int digits[5], wtmp = whole < 0 ? 0 : whole;
    for (int i = 4; i >= 0; i--) { digits[i] = wtmp % 10; wtmp /= 10; }

    const int ox0 = dx + 90, oy0 = dy + 79;   /* native (470+90, 316+79) = (560, 395) */
    if (g->clip) g->clip(g->ctx, 1, (float)(ox0 - 100), (float)oy0, (float)(ox0 + 50), (float)(oy0 + 12));
    char ch[2] = { 0, 0 };
    ch[0] = (char)('a' + tenths);
    hud_text_draw_ex(g, ODO_FONT, ox0, (int)((float)oy0 - roll), ch, COL_LABEL, 0, 0, 230, 1, 1, 1, 1);
    ch[0] = (char)('a' + (tenths + 1) % 10);
    hud_text_draw_ex(g, ODO_FONT, ox0, (int)((float)oy0 - roll + 12.0f), ch, COL_LABEL, 0, 0, 230, 1, 1, 1, 1);

    int prev = tenths, stopped = 0;
    for (int k = 0; k < 5; k++) {
        if (prev == 9 && !stopped) {
            roll -= 1.0f;
            if (roll < 0.0f) roll = 0.0f;
        } else {
            roll = 0.0f;
            stopped = 1;
        }
        const int x = ox0 - 11 * (k + 1), d = digits[4 - k];
        ch[0] = (char)('0' + d);
        hud_text_draw_ex(g, ODO_FONT, x, (int)((float)oy0 - roll), ch, COL_LABEL, 0, 0, 230, 1, 1, 1, 1);
        if (roll != 0.0f) {
            ch[0] = (char)('0' + (d + 1) % 10);
            hud_text_draw_ex(g, ODO_FONT, x, (int)((float)oy0 - roll + 12.0f), ch, COL_LABEL, 0, 0, 230, 1, 1, 1, 1);
        }
        prev = d;
    }
    if (g->clip) g->clip(g->ctx, 0, 0.0f, 0.0f, 0.0f, 0.0f);
}

/* dial cluster at dial top-left (dx,dy). 0x8c0ad564, one player: art at (470,316), needle centre (538,382), gear at
   x 516 (556 for R and N) y 410, speed right-aligned at 524 and units at 531, y 434. */
static void dial_cluster(HudGfx *g, const HudState *st, int dx, int dy)
{
    g->sprite(g->ctx, 3, 0, 0, 137, 110, (float)dx, (float)dy, 137.0f, 110.0f, COL_ART, 255);   /* MAIN.PAK sprite 10 */
    static const char *const gn[] = { "1st", "2nd", "3rd", "4th", "5th", "6th" };
    const char *gs = st->gear < 0 ? "R" : st->gear == 0 ? "N" : gn[(st->gear > 6 ? 6 : st->gear) - 1];
    put(g, HUD_A_LEFT, SMALL, dx + (st->gear > 0 ? 46 : 86), dy + 94, gs, COL_LABEL, SH_SMALL_X, SH_SMALL_Y, 1, 1);
    char buf[16]; snprintf(buf, sizeof buf, "%d", st->speed);
    put(g, HUD_A_RIGHT, SMALL, dx + 54, dy + 118, buf, COL_LABEL, SH_SMALL_X, SH_SMALL_Y, 1, 1);
    put(g, HUD_A_LEFT, SMALL, dx + 61, dy + 118, st->units ? st->units : "MPH", COL_LABEL, SH_SMALL_X, SH_SMALL_Y, 1, 1);
    draw_odometer(g, st, dx, dy);
    if (st->max_revs > 0.0f) {   /* drawn last, over the figures, as in the original */
        float v[8];
        uint32_t c[4];
        hud_needle(st->rpm, st->max_revs, (float)(dx + 68), (float)(dy + 66), v, c);
        const float first[6] = { v[0], v[1], v[2], v[3], v[4], v[5] }, second[6] = { v[2], v[3], v[4], v[5], v[6], v[7] };
        g->triangle(g->ctx, first, c);
        g->triangle(g->ctx, second, c + 1);
    }
}

static void value_line(HudGfx *g, HudAnchor an, int x, int y, long ms, uint32_t col)
{
    char t[24]; hud_fmt_time(t, sizeof t, ms);
    put(g, an, SMALL, x, y, t, col, SH_SMALL_X, SH_SMALL_Y, 1, 1);
}

static void label(HudGfx *g, HudAnchor an, int x, int y, const char *s)
{
    put(g, an, BIG, x, y, s, COL_LABEL, SH_BIG_X, SH_BIG_Y, 1, 1);
}

/* label with its value one large-font height below */
static void pair(HudGfx *g, HudAnchor an, int x, int y, const char *name, long ms, uint32_t col)
{
    label(g, an, x, y, name);
    value_line(g, an, x, y + g->fs->fonts[BIG].h, ms, col);
}

static int has_time(long ms) { return ms != 0 && ms != HUD_NO_TIME; }

/* 0x8c064f64: ordinal suffix table (0="", 1="st", 2="nd", 3="rd", >3="th"). */
static const char *ordinal_suffix(int v)
{
    if (v <= 0) return "";
    if (v == 1) return "st";
    if (v == 2) return "nd";
    if (v == 3) return "rd";
    return "th";
}

int hud_mode_panels(int mode, int subtype)
{
    switch (mode) {
    case 0:   /* HOTLAP: the type byte selects the right column (0x8c079054) */
        if (subtype == 0) return HUD_SHOW_THIS_LAP | HUD_SHOW_TARGET | HUD_SHOW_YOUR_FASTEST | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        if (subtype == 1) return HUD_SHOW_THIS_LAP | HUD_SHOW_TARGET | HUD_SHOW_AVERAGE | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        if (subtype >= 2 && subtype <= 4) return HUD_SHOW_THIS_LAP | HUD_SHOW_TOP_LAPS | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        if (subtype == 5) return HUD_SHOW_THIS_LAP | HUD_SHOW_YOUR_BEST_LEFT | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        return -1;
    case 1: return HUD_SHOW_THIS_LAP | HUD_SHOW_TIME_LEFT | HUD_SHOW_YOUR_BEST | HUD_SHOW_FASTEST | HUD_SHOW_LAPS;
    case 2: return HUD_SHOW_THIS_LAP | HUD_SHOW_YOUR_BEST | HUD_SHOW_FASTEST | HUD_SHOW_SPLIT;
    case 3:
    case 5: return HUD_SHOW_THIS_LAP | HUD_SHOW_YOUR_BEST | HUD_SHOW_RACE_FASTEST | HUD_SHOW_LAPS | HUD_SHOW_POSITION | HUD_SHOW_SPLIT;
    case 4:
    case 7: return HUD_SHOW_THIS_LAP | HUD_SHOW_YOUR_BEST | HUD_SHOW_LAPS | HUD_SHOW_POSITION | HUD_SHOW_SPLIT;
    case 6:   /* CHALLENGE (0x8c079054 + 0x8c05346e) */
        if (subtype == 5 || subtype == 9) return HUD_SHOW_CHALLENGE | HUD_SHOW_TIME_LEFT;
        if (subtype == 6 || subtype == 7) return HUD_SHOW_CHALLENGE | HUD_SHOW_TIME_LEFT | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        if (subtype == 10) return HUD_SHOW_CHALLENGE | HUD_SHOW_THIS_LAP | HUD_SHOW_FASTEST | HUD_SHOW_TIME_LEFT | HUD_SHOW_LAPS | HUD_SHOW_SPLIT;
        return -1;
    case 8: return HUD_SHOW_THIS_LAP | HUD_SHOW_YOUR_BEST | HUD_SHOW_TARGET | HUD_SHOW_SPLIT;
    default: return -1;
    }
}

/* 0x8c05346e: CHALLENGE right-column and lapped banner (suppressed when failFlag G+0x1d8 != 0). */
static void challenge_panel(HudGfx *g, const HudState *st, int ox, int oy)
{
    if (st->challenge_fail) return;
    const HudFontSet *fs = g->fs;
    const int hb = fs->fonts[BIG].h, hs = fs->fonts[SMALL].h;
    const int R = 624 + ox, Y = 32 + oy;
    const int mph = st->units && !strcmp(st->units, "MPH");
    const char *u = mph ? "MPH" : "KPH";
    const float div = mph ? MPH_DIVISOR : 1.0f;
    char buf[48];

    if (st->subtype == 5 || st->subtype == 6 || st->subtype == 7) {
        label(g, HUD_A_RIGHT, R, Y, "Target");
        snprintf(buf, sizeof buf, "%.1f %s", (float)st->challenge_target, u);
        put(g, HUD_A_RIGHT, SMALL, R, Y + hs + 4, buf, COL_THISLAP, SH_SMALL_X, SH_SMALL_Y, 1, 1);
        label(g, HUD_A_RIGHT, R, Y + 60, st->subtype == 7 ? "Average" : "Your Best");
        if (st->subtype == 5 || (st->subtype == 6 && st->challenge_lap != -1)) {
            snprintf(buf, sizeof buf, "%.1f %s", st->challenge_top_kmh / div, u);
            put(g, HUD_A_RIGHT, SMALL, R, Y + 60 + hs + 4, buf, COL_THISLAP, SH_SMALL_X, SH_SMALL_Y, 1, 1);
        } else if (st->subtype == 7 && st->challenge_lap >= 0) {
            const int cnt = st->challenge_lap * 3 + st->challenge_split;
            if (cnt > 0) {
                snprintf(buf, sizeof buf, "%.1f %s", (st->challenge_speed_sum_kmh / (float)cnt) / div, u);
                put(g, HUD_A_RIGHT, SMALL, R, Y + 60 + hs + 4, buf, COL_THISLAP, SH_SMALL_X, SH_SMALL_Y, 1, 1);
            }
        }
    } else if (st->subtype == 9) {
        label(g, HUD_A_RIGHT, R, Y, "Overtaken");
        snprintf(buf, sizeof buf, "%d / %d", st->challenge_count, st->challenge_target);
        put(g, HUD_A_RIGHT, SMALL, R, Y + hb + 4, buf, COL_THISLAP, SH_SMALL_X, SH_SMALL_Y, 1, 1);
    } else if (st->subtype == 10 && st->challenge_count != 0) {
        label(g, HUD_A_CENTER, 320 + ox, 400 + oy, "Car has been lapped");
    }
}

static void panels_native(HudGfx *g, const HudState *st, int ox, int oy)
{
    const HudFontSet *fs = g->fs;
    const int hb = fs->fonts[BIG].h, hs = fs->fonts[SMALL].h;
    const int L = 16 + ox, R = 624 + ox, Y = 32 + oy;
    int show = hud_mode_panels(st->mode, st->subtype);
    if (show < 0) show = HUD_SHOW_THIS_LAP;

    if (show & HUD_SHOW_THIS_LAP) {
        if (st->this_lap_ms == HUD_BLANK) label(g, HUD_A_LEFT, L, Y, "This Lap");
        else pair(g, HUD_A_LEFT, L, Y, "This Lap", st->this_lap_ms, COL_THISLAP);
    }
    if (show & HUD_SHOW_CHALLENGE) challenge_panel(g, st, ox, oy);
    if ((show & HUD_SHOW_TARGET) && st->target_ms > 0) pair(g, HUD_A_RIGHT, R, Y, "Target Time", st->target_ms, COL_LABEL);
    if ((show & HUD_SHOW_FASTEST) && has_time(st->fastest_ms)) pair(g, HUD_A_RIGHT, R, Y, "Fastest Lap", st->fastest_ms, COL_LABEL);
    if ((show & HUD_SHOW_RACE_FASTEST) && st->fastest_ms != HUD_BLANK)
        pair(g, HUD_A_RIGHT, R, Y, "Fastest Lap", has_time(st->fastest_ms) ? st->fastest_ms : HUD_NO_TIME, COL_LABEL);
    if ((show & HUD_SHOW_YOUR_FASTEST) && has_time(st->fastest_ms)) pair(g, HUD_A_RIGHT, R, Y + 60, "Your Fastest", st->fastest_ms, COL_LABEL);
    if ((show & HUD_SHOW_YOUR_BEST) && has_time(st->best_ms)) pair(g, HUD_A_RIGHT, R, Y + 60, "Your Best", st->best_ms, COL_LABEL);
    if (show & HUD_SHOW_AVERAGE)
        pair(g, HUD_A_RIGHT, R, Y + 60, "Average Lap", has_time(st->average_ms) ? st->average_ms : HUD_NO_TIME, COL_AVERAGE);
    if (show & HUD_SHOW_TOP_LAPS) {
        const int n = st->subtype == 2 ? 2 : st->subtype == 3 ? 3 : 5;
        char hdr[24];
        snprintf(hdr, sizeof hdr, "TOP %d LAPS", n);
        label(g, HUD_A_RIGHT, R, Y, hdr);
        for (int i = 0; i < n; i++) {
            long v = st->top_laps[i];
            if (v < 0) continue;
            if (v == 0) v = HUD_NO_TIME;
            value_line(g, HUD_A_RIGHT, R, Y + hb + i * hs, v, (st->target_ms > 0 && v < st->target_ms) ? COL_LABEL : COL_HIT);
        }
        if (st->target_ms > 0) pair(g, HUD_A_RIGHT, R, 192 + oy, "TARGET", st->target_ms, COL_LABEL);
    }
    if (show & HUD_SHOW_YOUR_BEST_LEFT)
        pair(g, HUD_A_RIGHT, L, Y, "YOUR BEST", has_time(st->best_ms) ? st->best_ms : HUD_NO_TIME, COL_LABEL);
    if ((show & HUD_SHOW_LAPS) && st->lap >= 0 && st->laps_total > 0) {
        char t[48]; int lap = st->lap + 1; if (lap > st->laps_total) lap = st->laps_total;
        snprintf(t, sizeof t, "LAP %dof%d", lap, st->laps_total);
        label(g, HUD_A_LEFT, L, 432 + oy, t);
    }
    if ((show & HUD_SHOW_POSITION) && st->position > 0) {
        /* 0x8c07b4a0(20, 384, pos): 0.65-alpha black box behind unshadowed 1.5x2.0 number and 1:1 suffix. */
        char num[16], full[24];
        const char *suf = ordinal_suffix(st->position);
        snprintf(num, sizeof num, "%d", st->position);
        snprintf(full, sizeof full, "%s%s", num, suf);
        const int x = 20 + ox, y = 384 + oy;
        const int nw = hud_text_width(&fs->fonts[BIG], num), sw = hud_text_width(&fs->fonts[BIG], suf);
        const float boxW = (float)(int)((float)nw * 1.5f + (float)sw + 8.0f);
        if (g->rect) g->rect(g->ctx, (float)(x - 4), (float)(y - 4), boxW, 46.0f, 0x000000, 166);
        hud_text_draw_ex(g, BIG, x, y, num, COL_LABEL, 0, 0, 230, 3, 2, 2, 1);
        hud_text_draw_ex(g, BIG, x + (int)((float)nw * 1.5f), y + hb - 10, suf, COL_LABEL, 0, 0, 230, 1, 1, 1, 1);
        if (g->text) g->text(g->ctx, HUD_A_LEFT, x, y, full);
    }
    if (show & HUD_SHOW_TIME_LEFT) {
        /* 0x8c07acd4: anchored by whole-minute width so digits stay still; non-blinking; optional bonus below. */
        long t = st->left_ms < 0 ? 0 : st->left_ms;
        long m = t - (t % 60000L);
        char mb[24], tb[24];
        hud_fmt_left(mb, sizeof mb, m);
        hud_fmt_left(tb, sizeof tb, t);
        const int lx = 540 + ox - hud_text_width(&fs->fonts[BIG], mb) / 2;
        put(g, HUD_A_LEFT, BIG, lx, 288 + oy, tb, t < 5000 ? COL_LEFT_LOW : COL_LEFT, SH_BIG_X, SH_BIG_Y, 1, 1);
        if (st->bonus_ms != 0) {
            char bb[24]; hud_fmt_left(bb, sizeof bb, st->bonus_ms);
            put(g, HUD_A_CENTER, SMALL, 540 + ox, 300 + oy, bb, COL_BONUS, SH_SMALL_X, SH_SMALL_Y, 1, 1);
        }
    }
    if (st->message) {
        const int x = 320 + ox, y = 112 + oy;
        const char *text = st->message == HUD_MSG_UNLUCKY ? "UNLUCKY!" : st->message == HUD_MSG_WATCH_OUT ? "WATCH OUT!" :
                           st->message == HUD_MSG_WRONG_WAY ? "WRONG WAY!" : st->message == HUD_MSG_KUDOS_TEXT ? "WEY HEY!" : NULL;
        if (st->message == HUD_MSG_KUDOS_TEXT || st->message == HUD_MSG_KUDOS_MARK)
            g->sprite(g->ctx, ART_PAGE, 0, 159, 54, 73, (float)(x - 27), (float)(y + 16), 54.0f, 73.0f, COL_ART, 255);
        if (text) put(g, HUD_A_CENTER, BIG, x, st->message == HUD_MSG_WRONG_WAY ? y + 15 : y, text,
                      st->message == HUD_MSG_UNLUCKY || st->message == HUD_MSG_WATCH_OUT ? COL_HIT : COL_LABEL,
                      SH_BIG_X, SH_BIG_Y, 1, 1);
    }
    if (st->finish_state) {
        HudPos p = hud_panel_pos(HUD_P_FINISH, HUD_VIEW_SINGLE, 0, 0);
        put(g, HUD_A_CENTER, BIG, p.x + ox, p.y + oy, st->finish_state == 1 ? "FINISH!" : "FAILED!", COL_LABEL, SH_BIG_X, SH_BIG_Y, 1, 1);
    }
    if (st->countdown_on) {
        static const short art[4][2] = { {104, 99}, {0, 99}, {104, 39}, {0, 39} };   /* GO, 1, 2, 3 */
        const int x = 320 + ox, y = 160 + oy;
        char d[8];
        snprintf(d, sizeof d, "%d", st->countdown);
        /* E121 (X3, TA dump + 0x8c07ae28): the same fade for every digit: omitted below fraction 0.2 (but GO), linear
         * 0.2..0.4, full above. */
        const float alpha = hud_countdown_alpha(st->countdown, st->countdown_fraction);
        if (st->countdown >= 0 && st->countdown <= 3) {
            if (alpha >= 0.0f) {
                if (g->text) g->text(g->ctx, HUD_A_CENTER, x, y, st->countdown ? (st->countdown == 3 ? "art3" :
                                     st->countdown == 2 ? "art2" : "art1") : "artGO");
                /* 100 x 60 on screen and in the page: 0x8c092a4c and 0x8c092a7e add 1.0 to both extents (the source
                 * rectangle in the sprite table is 99 x 59; column 99 and row 59 of the page are clear). */
                g->sprite(g->ctx, ART_PAGE, art[st->countdown][0], art[st->countdown][1], 100, 60,
                          (float)(x - 49), (float)y, 100.0f, 60.0f, COL_COUNTDOWN, (int)(alpha * 255.0f + 0.5f));
            }
        } else if (alpha >= 0.0f) {   /* a longer start delay counts down in figures, 40 lines lower */
            /* the shadow keeps its 230: whether 0x8c091948 fades it too is not checked (E121 open item) */
            if (BIG < g->fs->nfonts) {
                if (g->text) g->text(g->ctx, (int)HUD_A_CENTER, x, 200 + oy, d);
                hud_text_draw_alpha(g, BIG, x - hud_text_width(&g->fs->fonts[BIG], d) / 2, 200 + oy, d, COL_COUNTDOWN,
                                    (int)(alpha * 255.0f + 0.5f), SH_BIG_X, SH_BIG_Y, 230, 1, 1, 1, 1);
            }
        }
    }
    if ((show & HUD_SHOW_SPLIT) && st->split_on) {
        const long b_age = st->split_banner_age_ms > 0 ? st->split_banner_age_ms : st->split_age_ms;
        const float ba = hud_split_banner_alpha(b_age);
        if (ba >= 0.0f)
            g->sprite(g->ctx, SPLIT_PAGE, 0, 0, 223, 31, (float)(320 + ox - 111), (float)(424 + oy),
                      223.0f, 31.0f, COL_SPLIT_BANNER, (int)(ba * 255.0f + 0.5f));
        if (!st->countdown_on && !st->finish_state && !st->message && st->split_delta_valid &&
            st->split_age_ms >= 0 && st->split_age_ms < 4000) {
            const int blink = st->split_blink_ms > 0 ? st->split_blink_ms : 500;
            if ((st->split_age_ms % 1000L) < blink) {
                char db[24]; hud_fmt_delta(db, sizeof db, st->split_delta_ms);
                put(g, HUD_A_CENTER, BIG, 320 + ox, 128 + oy, db,
                    st->split_delta_ms > 0 ? COL_HIT : COL_SPLIT_BLUE, SH_BIG_X, SH_BIG_Y, 1, 1);
            }
        }
    }
}

void hud_compose_native(HudGfx *g, const HudState *st, int ox, int oy)
{
    if (g->fs->nfonts < 3) return;
    panels_native(g, st, ox, oy);
    dial_cluster(g, st, 470 + ox, 316 + oy);
}

/* D14: uniform 0.5x scale of the 640x480 layout, centred inside the 400x240 top screen (x' = 40 + x*0.5, y' = y*0.5). */
static void top_glyph(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                      uint32_t rgb, int alpha)
{
    HudGfx *dst = ctx;
    dst->glyph(dst->ctx, page, sx, sy, sw, sh, (float)HUD_TOP_OX + dx * 0.5f, dy * 0.5f, dw * 0.5f, dh * 0.5f, rgb, alpha);
}
static void top_sprite(void *ctx, int page, int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh,
                       uint32_t rgb, int alpha)
{
    HudGfx *dst = ctx;
    dst->sprite(dst->ctx, page, sx, sy, sw, sh, (float)HUD_TOP_OX + dx * 0.5f, dy * 0.5f, dw * 0.5f, dh * 0.5f, rgb, alpha);
}
static void top_triangle(void *ctx, const float xy[6], const uint32_t rgb[3])
{
    HudGfx *dst = ctx;
    float s[6];
    for (int i = 0; i < 3; i++) { s[2 * i] = (float)HUD_TOP_OX + xy[2 * i] * 0.5f; s[2 * i + 1] = xy[2 * i + 1] * 0.5f; }
    dst->triangle(dst->ctx, s, rgb);
}
static void top_text(void *ctx, int anchor, int x, int y, const char *s)
{
    HudGfx *dst = ctx;
    if (dst->text) dst->text(dst->ctx, anchor, HUD_TOP_OX + x / 2, y / 2, s);
}
static void top_rect(void *ctx, float dx, float dy, float dw, float dh, uint32_t rgb, int alpha)
{
    HudGfx *dst = ctx;
    if (dst->rect) dst->rect(dst->ctx, (float)HUD_TOP_OX + dx * 0.5f, dy * 0.5f, dw * 0.5f, dh * 0.5f, rgb, alpha);
}
static void top_clip(void *ctx, int on, float x0, float y0, float x1, float y1)
{
    HudGfx *dst = ctx;
    if (dst->clip) dst->clip(dst->ctx, on, (float)HUD_TOP_OX + x0 * 0.5f, y0 * 0.5f, (float)HUD_TOP_OX + x1 * 0.5f, y1 * 0.5f);
}

void hud_compose_top(HudGfx *g, const HudState *st)
{
    if (g->fs->nfonts < 3) return;
    HudGfx proxy = { g->fs, g, top_glyph, top_sprite, top_triangle, g->text ? top_text : NULL,
                     g->rect ? top_rect : NULL, g->clip ? top_clip : NULL };
    hud_compose_native(&proxy, st, 0, 0);
}

void hud_compose_flyby_native(HudGfx *g, const char *city, const char *area, const char *clock, int ox, int oy)
{
    if (!g || !g->fs || g->fs->nfonts <= BIG || !city || !*city || !area || !*area) return;
    char l1[48], l2[64];
    snprintf(l1, sizeof l1, "%s,", city);
    snprintf(l2, sizeof l2, "%s, %s", area, clock && *clock ? clock : "");
    /* 0x8c0740c4: BIG font, rgb 0xC0C0C0, shadow alpha 0.75f (191/255), left-aligned at (32, 383) and (32, 410). */
    hud_text_draw_ex(g, BIG, 32 + ox, 383 + oy, l1, COL_LABEL, SH_BIG_X, SH_BIG_Y, 191, 1, 1, 1, 1);
    if (g->text) g->text(g->ctx, HUD_A_LEFT, 32 + ox, 383 + oy, l1);
    hud_text_draw_ex(g, BIG, 32 + ox, 410 + oy, l2, COL_LABEL, SH_BIG_X, SH_BIG_Y, 191, 1, 1, 1, 1);
    if (g->text) g->text(g->ctx, HUD_A_LEFT, 32 + ox, 410 + oy, l2);
}

void hud_compose_flyby_top(HudGfx *g, const char *city, const char *area, const char *clock)
{
    if (!g || !g->fs || g->fs->nfonts <= BIG) return;
    HudGfx proxy = { g->fs, g, top_glyph, top_sprite, top_triangle, g->text ? top_text : NULL,
                     g->rect ? top_rect : NULL, g->clip ? top_clip : NULL };
    hud_compose_flyby_native(&proxy, city, area, clock, 0, 0);
}

void hud_compose_attract_native(HudGfx *g, const char *banner, float banner_alpha,
                                int show_rec_icon, int show_press_start, int ox, int oy)
{
    if (!g || !g->fs || g->fs->nfonts < 3) return;
    /* 0x8c078bd4: timed banner in SMALL, 0x80CF80, alpha = banner_alpha / 2.0f, left at (24, 70). */
    if (banner && *banner && banner_alpha > 0.0f) {
        if (banner_alpha > 1.0f) banner_alpha = 1.0f;
        const int a = (int)(banner_alpha * 128.0f + 0.5f);
        if (a > 0) {
            hud_text_draw_alpha(g, SMALL, 24 + ox, 70 + oy, banner, COL_ATTRACT_GREEN, a,
                                SH_SMALL_X, SH_SMALL_Y, a, 1, 1, 1, 1);
            if (g->text) g->text(g->ctx, HUD_A_LEFT, 24 + ox, 70 + oy, banner);
        }
    }
    /* 0x8c078bd4: blinking REC icon (_DAT_8c536aa2 = MAIN.PAK sprite 3) at (24, 408), 0xFFFFFF, alpha 0.5f. */
    if (show_rec_icon) {
        g->sprite(g->ctx, REC_PAGE, 48, 36, 23, 23, (float)(24 + ox), (float)(408 + oy),
                  23.0f, 23.0f, 0xFFFFFFu, 128);
    }
    /* 0x8c078bd4: "REC" is drawn every frame (outside the ms2000 > 1000 blink check) at (48, 410), alpha 0.5f. */
    hud_text_draw_alpha(g, SMALL, 48 + ox, 410 + oy, "REC", COL_ATTRACT_GREEN, 128,
                        SH_SMALL_X, SH_SMALL_Y, 128, 1, 1, 1, 1);
    if (g->text) g->text(g->ctx, HUD_A_LEFT, 48 + ox, 410 + oy, "REC");
    /* 0x8c078bd4 -> 0x8c060d8e: "PRESS START BUTTON", BIG, 0xA0A0A0, shadow (3, 3), alpha 0.5f, right at (592, 410). */
    if (show_press_start) {
        const char *prompt = "PRESS START BUTTON";
        const int w = hud_text_width(&g->fs->fonts[BIG], prompt);
        hud_text_draw_alpha(g, BIG, 592 + ox - w, 410 + oy, prompt, COL_ATTRACT_PROMPT, 128,
                            3, 3, 128, 1, 1, 1, 1);
        if (g->text) g->text(g->ctx, HUD_A_RIGHT, 592 + ox, 410 + oy, prompt);
    }
}

void hud_compose_attract_top(HudGfx *g, const char *banner, float banner_alpha,
                             int show_rec_icon, int show_press_start)
{
    if (!g || !g->fs || g->fs->nfonts < 3) return;
    HudGfx proxy = { g->fs, g, top_glyph, top_sprite, top_triangle, g->text ? top_text : NULL,
                     g->rect ? top_rect : NULL, g->clip ? top_clip : NULL };
    hud_compose_attract_native(&proxy, banner, banner_alpha, show_rec_icon, show_press_start, 0, 0);
}
