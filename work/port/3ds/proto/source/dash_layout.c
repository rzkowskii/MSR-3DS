/* dash_layout.c: see dash_layout.h. */
#include "dash_layout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static bool dashMapFitCore(DashMap *m, const float *xz, unsigned count, unsigned stride, DashRect box, float pad,
                           float maxScale)
{
    m->valid = false;
    m->box = box;
    if (!xz || count < 2 || stride < 2) return false;
    float minX = INFINITY, maxX = -INFINITY, minZ = INFINITY, maxZ = -INFINITY;
    for (unsigned i = 0; i < count; i++) {
        float x = xz[i * stride], z = xz[i * stride + 1];
        if (!isfinite(x) || !isfinite(z)) return false;
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (z < minZ) minZ = z;
        if (z > maxZ) maxZ = z;
    }
    float w = box.w - 2 * pad, h = box.h - 2 * pad;
    if (w <= 0 || h <= 0) return false;
    float spanX = maxX - minX, spanZ = maxZ - minZ;
    if (spanX < 1e-3f && spanZ < 1e-3f) return false;
    float sx = spanX > 1e-3f ? w / spanX : INFINITY, sz = spanZ > 1e-3f ? h / spanZ : INFINITY;
    m->scale = sx < sz ? sx : sz;
    if (maxScale > 0.0f && m->scale > maxScale) m->scale = maxScale;
    m->minX = minX;
    m->minZ = minZ;
    m->offX = box.x + pad + (w - spanX * m->scale) * 0.5f;
    m->offY = box.y + pad + (h - spanZ * m->scale) * 0.5f;
    /* A true top-down view of the right-handed world: +z is up the map, so +x is to the LEFT (a car heading up the
     * map has its right, forward x up = -x, on the right). Screen y grows downwards. Flip both within the fitted span. */
    m->offX += spanX * m->scale;
    m->offY += spanZ * m->scale;
    m->valid = true;
    return true;
}

bool dashMapFit(DashMap *m, const float *xz, unsigned count, unsigned stride, DashRect box, float pad)
{
    return dashMapFitCore(m, xz, count, stride, box, pad, 0.0f);
}

bool dashMapFitScaled(DashMap *m, const float *xz, unsigned count, unsigned stride, DashRect box, float pad, bool scaleMap)
{
    /* Retail 0x8c049954 + 0x8c049aac (75 px Dreamcast minimap): 0.15 px/m when scaleMap=0, capped at 0.50 px/m when 1. */
    const float w = box.w - 2.0f * pad, h = box.h - 2.0f * pad;
    const float boxRef = (w < h ? w : h) / 75.0f;
    const float cap = boxRef > 0.0f ? (scaleMap ? 0.50f : 0.15f) * boxRef : 0.0f;
    return dashMapFitCore(m, xz, count, stride, box, pad, cap);
}

void dashMapProject(const DashMap *m, float x, float z, float *sx, float *sy)
{
    *sx = m->offX - (x - m->minX) * m->scale;
    *sy = m->offY - (z - m->minZ) * m->scale;
}

/* Bottom strip of five 60x34 touch buttons (y 204..238) plus 26x24 top-right "..." toggle; all >= 24x24 (V13). */
DashRect dashButtonRect(DashButton b)
{
    if (b < 0 || b >= DASH_BTN_COUNT) return (DashRect){0, 0, 0, 0};
    if (b == DASH_BTN_DEBUG) return (DashRect){294.0f, 0.0f, 26.0f, 24.0f};   /* "..." top-right, >= 24x24 */
    return (DashRect){4.0f + (float)b * 63.0f, 204.0f, 60.0f, 34.0f};
}

static bool inRect(DashRect r, int x, int y)
{
    return (float)x >= r.x && (float)x < r.x + r.w && (float)y >= r.y && (float)y < r.y + r.h;
}

DashButton dashHitButton(int tx, int ty)
{
    for (int b = 0; b < DASH_BTN_COUNT; b++)
        if (inRect(dashButtonRect((DashButton)b), tx, ty)) return (DashButton)b;
    return DASH_BTN_NONE;
}

int dashListHit(int tx, int ty, int rows)
{
    if (tx < 0 || tx >= DASH_W || ty < DASH_LIST_TOP) return -1;
    int r = (ty - DASH_LIST_TOP) / DASH_ROW_H;
    return r < rows && r < DASH_LIST_ROWS ? r : -1;
}

int dashListScroll(int selected, int count, int visible)
{
    if (visible <= 0 || count <= visible || selected < 0) return 0;
    int first = selected - visible / 2;
    if (first < 0) first = 0;
    if (first > count - visible) first = count - visible;
    return first;
}

DashDebugButton dashDebugHit(int tx, int ty)
{
    if (ty < 216 || ty >= 240 || tx < 0) return DASH_DBG_NONE;
    int col = tx / 8;
    if (col <= 5) return DASH_DBG_CITY;                    /* "[CITY]" cols 0..5 */
    if (col >= 8 && col <= 14) return DASH_DBG_ROUTE;      /* "[ROUTE]" cols 8..14 */
    if (col >= 17 && col <= 24) return DASH_DBG_REPORT;    /* "[REPORT]" cols 17..24 */
    if (col >= 28 && col <= 33) return DASH_DBG_DASH;      /* "[DASH]" cols 28..33 */
    return DASH_DBG_NONE;
}

float dashRevFraction(float rpm, float idle, float maxRevs)
{
    if (!isfinite(rpm) || !isfinite(idle) || !isfinite(maxRevs) || maxRevs <= idle) return 0.0f;
    float f = (rpm - idle) / (maxRevs - idle);
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

void dashFormatTime(int32_t ms, char *out, unsigned size)
{
    if (ms < 0) { snprintf(out, size, "--:--.---"); return; }
    snprintf(out, size, "%ld:%02ld.%03ld", (long)(ms / 60000), (long)(ms / 1000 % 60), (long)(ms % 1000));
}

void dashFormatDelta(int32_t ms, char *out, unsigned size)
{
    long a = labs((long)ms);
    snprintf(out, size, "%c%ld.%03ld", ms < 0 ? '-' : '+', a / 1000, a % 1000);
}

void dashFormatGear(int32_t gear, char *out, unsigned size)
{
    if (gear < 0) snprintf(out, size, "R");
    else if (gear == 0) snprintf(out, size, "N");
    else snprintf(out, size, "%ld", (long)gear);
}

void dashSortStandings(int *order, const int *rank, unsigned count)
{
    for (unsigned i = 0; i < count; i++) order[i] = (int)i;
    for (unsigned i = 1; i < count; i++) {
        const int car = order[i];
        const int key = rank[car] > 0 ? rank[car] : (int)(count + (unsigned)car + 1u);
        unsigned j = i;
        while (j > 0) {
            const int prev = order[j - 1];
            const int pkey = rank[prev] > 0 ? rank[prev] : (int)(count + (unsigned)prev + 1u);
            if (pkey <= key) break;
            order[j] = prev;
            j--;
        }
        order[j] = car;
    }
}

static bool itemLine(const char *t)
{
    return (t[0] == '>' || t[0] == ' ') && (t[1] == ' ' || t[1] == '-' || t[1] == '?') && t[2] && t[2] != ' ';
}

static float menuTextHeight(const char *line, int index)
{
    return index == 0 && line[0] != '!' ? 24.0f : line[0] ? 14.0f : 6.0f;
}

static float layoutMenuText(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1],
                            int start, int end, float y, float bottom)
{
    for (int i = start; i < end; i++) {
        float height = menuTextHeight(lines[i], i);
        if (y + height > bottom) break;
        DashMenuRow *row = &out->row[out->count++];
        *row = (DashMenuRow){.line = i, .itemIndex = -1, .r = {10.0f, y, 300.0f, height}};
        y += height;
    }
    return y;
}

static bool listHasFocusableItem(const char (*lines)[MENUS_VIEW_COLS + 1], int start, int stop)
{
    for (int i = start; i < stop; i++) if (lines[i][1] != '-') return true;
    return false;
}

static void menuLayoutCore(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1], int nlines, bool native)
{
    out->count = out->items = 0;
    out->helpFrom = out->helpTo = 0;
    out->cursorItem = -1;
    out->scrollUp = out->scrollDown = out->back = (DashRect){0};
    if (nlines > DASH_MENU_MAX) nlines = DASH_MENU_MAX;
    int cur = -1, first = -1, last = -1;
    for (int i = 0; i < nlines; i++) if (lines[i][0] == '>' && itemLine(lines[i])) { cur = i; break; }
    if (cur >= 0) {
        first = last = cur;
        while (first > 0 && itemLine(lines[first - 1])) first--;
        while (last + 1 < nlines && itemLine(lines[last + 1])) last++;
    }
    int end = nlines;
    while (end > 0 && !lines[end - 1][0]) end--;
    int notice = end;
    while (notice > 0 && end - notice < MENUS_PACK_NOTICE_ROWS && lines[notice - 1][0] == '!') notice--;
    const float noticeLimit = native ? 204.0f : 220.0f;
    const float noticeTop = noticeLimit - 14.0f * (end - notice);
    const float bottom = native ? fminf(notice < end ? noticeTop : 218.0f, 204.0f) : notice < end ? noticeTop : 218.0f;
    if (cur < 0) {
        layoutMenuText(out, lines, 0, notice, 6.0f, bottom);
    } else {
        float helpHeight = 0.0f, pendingHeight = 0.0f;
        if (native) { out->helpFrom = last + 1; out->helpTo = notice; }
        for (int i = last + 1, rows = 0; !native && i < notice && rows < 2; i++) {
            pendingHeight += menuTextHeight(lines[i], i);
            if (lines[i][0]) {
                helpHeight = pendingHeight;
                rows++;
            }
        }
        const float listBottom = fmaxf(70.0f, bottom - helpHeight);
        const int count = last - first + 1;
        /* Keep both actions visible on two-choice pages such as Results (26 px pitch in native for >= 24 px rows). */
        const float reserved = native ? (count == 2 ? 52.0f : 26.0f) : (count == 2 ? 44.0f : 22.0f);
        float y = layoutMenuText(out, lines, 0, first, 6.0f, listBottom - reserved);
        const float listHeight = listBottom - y;
        float itemHeight = helpHeight > 0.0f && count * 22.0f > listHeight &&
            count * 18.0f <= listHeight ? 18.0f : 22.0f;
        if (native) {   /* touch-sized rows >= 24 px tall (itemHeight - 2 >= 24): biggest that fits, else 26 with scrolling */
            itemHeight = count * 44.0f <= listHeight ? 44.0f : count * 38.0f <= listHeight ? 38.0f :
                         count * 32.0f <= listHeight ? 32.0f : count * 28.0f <= listHeight ? 28.0f : 26.0f;
        }
        const int visible = (int)(listHeight / itemHeight);
        const bool scrolling = visible < last - first + 1;
        const int begin = first + dashListScroll(cur - first, last - first + 1, visible);
        const int stop = begin + visible;
        if (listHasFocusableItem(lines, first, begin))
            out->scrollUp = (DashRect){284.0f, y, 26.0f, itemHeight - 2.0f};
        if (listHasFocusableItem(lines, stop, last + 1))
            out->scrollDown = (DashRect){284.0f, y + (visible - 1) * itemHeight, 26.0f, itemHeight - 2.0f};
        for (int i = begin; i <= last && i < stop; i++) {
            DashMenuRow *row = &out->row[out->count++];
            *row = (DashMenuRow){.line = i, .item = true, .enabled = lines[i][1] == ' ',
                                 .itemIndex = i - first, .r = {10.0f, y, scrolling ? 268.0f : 300.0f, itemHeight - 2.0f}};
            out->items++;
            if (i == cur) out->cursorItem = row->itemIndex;
            y += itemHeight;
        }
        if (!native) layoutMenuText(out, lines, last + 1, notice, y, bottom);
    }
    layoutMenuText(out, lines, notice, end, noticeTop, noticeLimit);
}

void dashMenuLayout(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1], int nlines)
{
    menuLayoutCore(out, lines, nlines, false);
}

void dashMenuLayoutNative(DashMenuLayout *out, const char (*lines)[MENUS_VIEW_COLS + 1], int nlines)
{
    menuLayoutCore(out, lines, nlines, true);
}

void dashMenuInvalidate(DashMenuLayout *layout)
{
    layout->cursorItem = -1;
    layout->back = (DashRect){0};
}

int dashMenuHit(const DashMenuLayout *l, int tx, int ty)
{
    if (inRect(l->back, tx, ty)) return DASH_MENU_BACK;
    if (l->cursorItem < 0) return DASH_MENU_NONE;
    if (inRect(l->scrollUp, tx, ty)) return DASH_MENU_UP;
    if (inRect(l->scrollDown, tx, ty)) return DASH_MENU_DOWN;
    for (int i = 0; i < l->count; i++)
        if (l->row[i].item && inRect(l->row[i].r, tx, ty)) return l->row[i].itemIndex;
    return DASH_MENU_NONE;
}
