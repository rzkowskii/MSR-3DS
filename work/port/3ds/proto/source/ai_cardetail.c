/* Car detail levels, see ai_cardetail.h. carDetailChoose is the original's rule; tools/check_car_detail.py runs it
 * against the original code. */
#include "ai_cardetail.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "asset_hash.h"

/* Squared distances of levels 0 to 5 in a one-player race (set at 0x8c03b444) and the cars each level may hold. */
static const float LIMIT[6] = {0.0f, 144.0f, 676.0f, 2500.0f, 4900.0f, 250000.0f};
static const int HOLDS[6] = {0, 1, 2, 4, 5, 10};

static int takeLevel(int level, int used[6])
{
    while (level < 6 && used[level] >= HOLDS[level]) level++;
    if (level < 6) used[level]++;
    return level == 7 ? CAR_DETAIL_NOT_DRAWN : level;
}

void carDetailChoose(const float (*xz)[2], unsigned count, unsigned followed, const float camera[2], float zoom,
                     bool mirror, int level[])
{
    if (count > CAR_DETAIL_CARS) count = CAR_DETAIL_CARS;
    float key[CAR_DETAIL_CARS];
    unsigned order[CAR_DETAIL_CARS];
    const float scale = 320.0f / zoom;
    for (unsigned i = 0; i < count; i++) {
        const float dx = xz[i][0] - camera[0], dz = xz[i][1] - camera[1];
        key[i] = (dx * dx + dz * dz) * scale;
        order[i] = i;
    }
    /* Nearest first; equal keys keep the car order (the original swaps only a strictly farther neighbour). */
    for (unsigned i = 1; i < count; i++) {
        const unsigned car = order[i];
        unsigned at = i;
        for (; at && key[car] < key[order[at - 1]]; at--) order[at] = order[at - 1];
        order[at] = car;
    }
    int used[6] = {0};
    if (mirror) used[1] = used[2] = used[3] = 100;
    if (followed < count) level[followed] = takeLevel(count == 1 ? 0 : 1, used);
    for (unsigned i = 0; i < count; i++) {
        const unsigned car = order[i];
        if (car == followed) continue;
        int first = 7;
        for (int k = 0; k < 6; k++)
            if (key[car] < LIMIT[k]) { first = k; break; }
        level[car] = takeLevel(first, used);
    }
}

char carDetailDriverLetter(unsigned raceSlot, bool ghost)
{
    /* E124, 0x8c033968 and 0x8c0369e8. */
    return ghost ? '\0' : (char)('A' + raceSlot % 6);
}

uint32_t carDetailPlateKey(const char *plate)
{
    return assetFnv32(ASSET_FNV32_INIT, plate, strlen(plate));
}

static bool span(CarDetailSpan *out, unsigned long first, unsigned long count, uint32_t corners)
{
    if (!count || count % 3 || first % 3 || first > corners || count > corners - first || out->count) return false;
    *out = (CarDetailSpan){(uint32_t)first, (uint32_t)count};
    return true;
}

const char *carDetailParse(CarDetail *out, const void *data, size_t size)
{
    memset(out, 0, sizeof *out);
    const char *at = data, *end = at + size;
    char line[160];
    unsigned number = 0;
    while (at < end) {
        const char *lf = memchr(at, '\n', (size_t)(end - at));
        if (!lf || (size_t)(lf - at) >= sizeof line || memchr(at, 0, (size_t)(lf - at))) return "unfinished or too long line";
        memcpy(line, at, (size_t)(lf - at));
        line[lf - at] = 0;
        at = lf + 1;
        number++;
        int used = 0;
        if (number == 1) {
            if (strcmp(line, "MSRD1")) return "not MSRD1";
            continue;
        }
        if (number == 2) {
            if (sscanf(line, "car %31s %47s %d%n", out->ident, out->model, &out->paint, &used) != 3 || line[used])
                return "bad car row";
            continue;
        }
        if (number == 3) {
            unsigned long a, b, c;
            if (sscanf(line, "corners %lu %lu %lu%n", &a, &b, &c, &used) != 3 || line[used] || !a || a > 60000 ||
                b > 60000 || c > 60000 || a % 3 || b % 3 || c % 3) return "bad corners row";
            out->corners = (uint32_t)a;
            out->glassCorners = (uint32_t)b;
            out->hlcCorners = (uint32_t)c;
            continue;
        }
        char kind[8];
        int level, slot;
        unsigned long first, count;
        if (!strncmp(line, "driver_corners ", 15)) {
            unsigned long bc, wc;
            float wx, wy, wz;
            if (out->driverCorners ||
                sscanf(line + 15, "%lu %lu %f %f %f%n", &bc, &wc, &wx, &wy, &wz, &used) != 5 ||
                line[15 + used] || !bc || bc > 60000 || bc % 3 || (wc != 0 && wc != 12) ||
                !isfinite(wx) || !isfinite(wy) || !isfinite(wz))
                return "bad driver_corners row";
            out->driverCorners = (uint32_t)bc;
            out->driverWheelCorners = (uint32_t)wc;
            out->driverWheel[0] = wx;
            out->driverWheel[1] = wy;
            out->driverWheel[2] = wz;
            continue;
        }
        if (!strncmp(line, "driver ", 7)) {
            if (sscanf(line + 7, "%d %lu %lu%n", &level, &first, &count, &used) != 3 ||
                line[7 + used] || level < 1 || level > CAR_DETAIL_LAST || !out->driverCorners)
                return "bad driver row";
            CarDetailSpan *into = level == 1 ? &out->playerDriver : &out->level[level - CAR_DETAIL_FIRST].driver;
            if (!span(into, first, count, out->driverCorners)) return "bad driver range";
            continue;
        }
        if (sscanf(line, "%7s %d%n", kind, &level, &used) != 2 || level < CAR_DETAIL_FIRST || level > CAR_DETAIL_LAST)
            return "bad level row";
        CarDetailLevel *l = &out->level[level - CAR_DETAIL_FIRST];
        const char *rest = line + used;
        if (!strcmp(kind, "part")) {
            CarDetailPart p = {{0, 0}, 0, 0, 0, 0};
            if (sscanf(rest, "%d %lu %lu %f %f %f %f%n", &slot, &first, &count, &p.x, &p.y, &p.z, &p.radius, &used) != 7 ||
                rest[used] || slot < 0 || slot >= CAR_DETAIL_SLOTS || l->part[slot].corners.count ||
                !isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z) || !(p.radius >= 0 && p.radius <= 10) ||
                (p.radius > 0) != (slot >= 1 && slot <= 8) || !span(&p.corners, first, count, out->corners))
                return "bad part row";
            l->part[slot] = p;
            continue;
        }
        CarDetailSpan *into = NULL;
        uint32_t corners = out->corners;
        if (!strcmp(kind, "night")) into = &l->night;
        else if (!strcmp(kind, "plate")) {
            if (rest[0] != ' ' || (rest[1] != 'f' && rest[1] != 'r') || rest[2] != ' ') return "bad plate row";
            into = &l->plate[rest[1] == 'r'];
            rest += 2;
        }
        else if (!strcmp(kind, "shade")) { into = &l->shade; corners = out->glassCorners; }
        else if (!strcmp(kind, "ws2")) { into = &l->ws2; corners = out->glassCorners; }
        else if (!strcmp(kind, "hlc")) { into = &l->hlc; corners = out->hlcCorners; }
        if (!into || sscanf(rest, "%lu %lu%n", &first, &count, &used) != 2 || rest[used] ||
            !span(into, first, count, corners)) return "bad range row";
    }
    if (number < 4) return "no levels";
    for (unsigned i = 0; i < CAR_DETAIL_LEVELS; i++) {
        const CarDetailPart *part = out->level[i].part;
        for (unsigned wheel = 0; wheel < 4; wheel++) {
            if (!part[0].corners.count || !part[1 + wheel].corners.count) return "a level lacks its body or a wheel";
            /* A caliper turns on its disc's pivot. */
            if (part[9 + wheel].corners.count && !part[5 + wheel].corners.count) return "a caliper without its disc";
        }
        if (out->driverCorners && !out->level[i].driver.count) return "a level lacks its driver";
    }
    return NULL;
}

const char *carDetailPlayerDriverParse(CarDetail *out, const char *ident, bool *lhd, bool *rhd,
                                       const void *data, size_t size)
{
    memset(out, 0, sizeof *out);
    if (lhd) *lhd = true;
    if (rhd) *rhd = true;
    const char *at = data, *end = at + size;
    char line[160];
    unsigned number = 0;
    while (at < end) {
        const char *lf = memchr(at, '\n', (size_t)(end - at));
        if (!lf || (size_t)(lf - at) >= sizeof line || memchr(at, 0, (size_t)(lf - at)))
            return "unfinished or too long line";
        memcpy(line, at, (size_t)(lf - at));
        line[lf - at] = 0;
        at = lf + 1;
        number++;
        int used = 0;
        if (number == 1) {
            if (strcmp(line, "MSRPDRV1")) return "not MSRPDRV1";
            continue;
        }
        if (number == 2) {
            unsigned long bc, wc;
            float wx, wy, wz;
            if (strncmp(line, "driver_corners ", 15) ||
                sscanf(line + 15, "%lu %lu %f %f %f%n", &bc, &wc, &wx, &wy, &wz, &used) != 5 ||
                line[15 + used] || !bc || bc > 60000 || bc % 3 || (wc != 0 && wc != 12) ||
                !isfinite(wx) || !isfinite(wy) || !isfinite(wz))
                return "bad driver_corners row";
            out->driverCorners = (uint32_t)bc;
            out->driverWheelCorners = (uint32_t)wc;
            out->driverWheel[0] = wx;
            out->driverWheel[1] = wy;
            out->driverWheel[2] = wz;
            out->playerDriver = (CarDetailSpan){0, (uint32_t)bc};
            continue;
        }
        char car[32];
        int l = 0, r = 0;
        if (strncmp(line, "hand ", 5) ||
            sscanf(line + 5, "%31s %d %d%n", car, &l, &r, &used) != 3 ||
            line[5 + used] || (l != 0 && l != 1) || (r != 0 && r != 1))
            return "bad hand row";
        if (ident && !strcmp(car, ident)) {
            if (lhd) *lhd = l != 0;
            if (rhd) *rhd = r != 0;
        }
    }
    return out->driverCorners ? NULL : "missing driver_corners";
}
