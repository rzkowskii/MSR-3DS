#include "car_options.h"
#include <string.h>

bool caoRoofAvailable(const CaoCar *car, int style)
{
    if (!car) return false;
    return (style == CAO_ROOF_TOPLESS && car->topless) || (style == CAO_ROOF_HARD && car->hard) ||
           (style == CAO_ROOF_SOFT && car->soft);
}

int caoRoofDefault(const CaoCar *c, bool wet, bool night)
{
    if (wet) {
        if (c->hard) return CAO_ROOF_HARD;
        return c->soft ? CAO_ROOF_SOFT : CAO_ROOF_TOPLESS;
    }
    if (night) {
        if (c->soft) return CAO_ROOF_SOFT;
        if (c->topless) return CAO_ROOF_TOPLESS;
        return c->hard ? CAO_ROOF_HARD : CAO_ROOF_TOPLESS;
    }
    if (c->topless) return CAO_ROOF_TOPLESS;
    if (c->soft) return CAO_ROOF_SOFT;
    return c->hard ? CAO_ROOF_HARD : CAO_ROOF_TOPLESS;
}

int caoRoofResolve(const CaoCar *c, int style)
{
    if (caoRoofAvailable(c, style)) return style;
    if (c->topless) return CAO_ROOF_TOPLESS;
    if (c->soft) return CAO_ROOF_SOFT;
    if (c->hard) return CAO_ROOF_HARD;
    return style;
}

int caoRoofChoices(const CaoCar *c, CaoChoice out[3])
{
    int n = 0;
    if (c->topless) out[n++] = (CaoChoice){"Topless", CAO_ROOF_TOPLESS};
    if (c->soft) out[n++] = (CaoChoice){"Softtop", CAO_ROOF_SOFT};
    if (c->hard) out[n++] = (CaoChoice){"Hardtop", CAO_ROOF_HARD};
    return n;
}

int caoRoofForConditions(const CaoCar *car, const SavesGarageSlot *rec, bool wet, bool night)
{
    int style = wet ? rec->roofRain : night ? rec->roofNight : rec->roofDay;
    return caoRoofResolve(car, style);
}

static void setPlate(SavesGarageSlot *rec, const char *text)
{
    memset(rec->registration, 0, sizeof rec->registration);
    if (text) strncpy(rec->registration, text, SAVES_NAME_BYTES);
}

void caoNewRecord(SavesGarageSlot *rec, const CaoCar *car, int carIdent, bool carCheat)
{
    memset(rec, 0, sizeof *rec);
    rec->used = 0;
    rec->carIdent = carIdent;
    rec->roofDay = caoRoofResolve(car, caoRoofDefault(car, false, false));
    rec->roofNight = caoRoofResolve(car, caoRoofDefault(car, false, true));
    rec->roofRain = caoRoofResolve(car, caoRoofDefault(car, true, false));
    rec->windowsTint = 2;
    rec->colourIndex = 0;
    if (car->colourCount > 0) { rec->colour0 = car->colours[0].c0; rec->colour1 = car->colours[0].c1; }
    rec->odometerM = 0.0f;
    rec->transmission = 1;
    rec->abs = 1;
    /* 0x8c0524f8 takes the plate as its 2nd argument: 0x8c052700 passes the car's RegPlate, the CarCheat
     * branch of 0x8c052594 passes the empty string at 0x8c0f2320 (sceptic finding, 12 Dec). */
    setPlate(rec, carCheat ? "" : car->regPlate);
}

static const char *const windowNames[5] = {"Fully light", "Light", "Medium", "Dark", "Fully dark"};

int caoRows(CaoRow rows[CAO_ROWS_MAX], const CaoCar *car, CaoPage page, bool carCheat, bool withDrivetrain)
{
    int n = 0;
    memset(rows, 0, sizeof rows[0] * CAO_ROWS_MAX);
#define ROW(k, text) do { rows[n].kind = (k); rows[n].label = (text); rows[n].y = 0x78 + 0x1e * n; ++n; } while (0)
#define COLOUR_ROW() do { CaoRow *r = &rows[n]; ROW(CAO_ROW_COLOUR, "COLOUR"); \
        r->choiceCount = car->colourCount < CAO_COLOURS_MAX ? car->colourCount : CAO_COLOURS_MAX; \
        for (int i = 0; i < r->choiceCount; ++i) r->choices[i] = (CaoChoice){car->colours[i].name, i}; } while (0)
#define WINDOWS_ROW() do { CaoRow *r = &rows[n]; ROW(CAO_ROW_WINDOWS, "WINDOWS"); r->choiceCount = 5; \
        for (int i = 0; i < 5; ++i) r->choices[i] = (CaoChoice){windowNames[i], i}; } while (0)
#define DRIVETRAIN_ROWS() do { CaoRow *r = &rows[n]; ROW(CAO_ROW_TRANSMISSION, "TRANSMISSION"); r->choiceCount = 2; \
        r->choices[0] = (CaoChoice){"Manual", 0}; r->choices[1] = (CaoChoice){"Automatic", 1}; \
        r = &rows[n]; ROW(CAO_ROW_ABS, "ABS"); r->choiceCount = 2; \
        r->choices[0] = (CaoChoice){"ON", 1}; r->choices[1] = (CaoChoice){"OFF", 0}; } while (0)
#define ROOF_ROW(k, text) do { CaoRow *r = &rows[n]; ROW(k, text); r->choiceCount = caoRoofChoices(car, r->choices); } while (0)
    if (page == CAO_PAGE_FULL) {
        ROW(CAO_ROW_REGISTRATION, "REGISTRATION");
        if (carCheat) COLOUR_ROW();
        ROOF_ROW(CAO_ROW_DAYTIME, "DAYTIME");
        ROOF_ROW(CAO_ROW_NIGHTTIME, "NIGHTTIME");
        ROOF_ROW(CAO_ROW_RAINING, "RAINING");
        if (carCheat) { WINDOWS_ROW(); DRIVETRAIN_ROWS(); }
    } else {
        COLOUR_ROW();
        WINDOWS_ROW();
        if (withDrivetrain) DRIVETRAIN_ROWS();
    }
    ROW(CAO_ROW_CONTINUE, "CONTINUE");
#undef ROW
#undef COLOUR_ROW
#undef WINDOWS_ROW
#undef DRIVETRAIN_ROWS
#undef ROOF_ROW
    return n;
}

int caoRowValue(const SavesGarageSlot *rec, CaoRowKind kind)
{
    switch (kind) {
    case CAO_ROW_COLOUR: return rec->colourIndex;
    case CAO_ROW_DAYTIME: return rec->roofDay;
    case CAO_ROW_NIGHTTIME: return rec->roofNight;
    case CAO_ROW_RAINING: return rec->roofRain;
    case CAO_ROW_WINDOWS: return rec->windowsTint;
    case CAO_ROW_TRANSMISSION: return rec->transmission;
    case CAO_ROW_ABS: return rec->abs;
    default: return -1;
    }
}

bool caoRowApply(SavesGarageSlot *rec, const CaoCar *car, CaoRowKind kind, int value, int *previewRoof)
{
    switch (kind) {
    case CAO_ROW_COLOUR:
        if (value < 0 || value >= car->colourCount || value >= CAO_COLOURS_MAX) return false;
        rec->colourIndex = value;
        rec->colour0 = car->colours[value].c0;
        rec->colour1 = car->colours[value].c1;
        return true;
    case CAO_ROW_DAYTIME: case CAO_ROW_NIGHTTIME: case CAO_ROW_RAINING:
        if (!caoRoofAvailable(car, value)) return false;
        if (kind == CAO_ROW_DAYTIME) rec->roofDay = value;
        else if (kind == CAO_ROW_NIGHTTIME) rec->roofNight = value;
        else rec->roofRain = value;
        if (previewRoof) *previewRoof = value;
        return true;
    case CAO_ROW_WINDOWS:
        if (value < 0 || value > CAO_WINDOWS_MAX) return false;
        rec->windowsTint = value;
        return true;
    case CAO_ROW_TRANSMISSION:
        if (value != 0 && value != 1) return false;
        rec->transmission = value;
        return true;
    case CAO_ROW_ABS:
        if (value != 0 && value != 1) return false;
        rec->abs = value;
        return true;
    default:
        return false;
    }
}

bool caoSetRegistration(SavesGarageSlot *rec, const char *text)
{
    size_t n = text ? strlen(text) : 0;
    if (n < 1 || n > CAO_PLATE_MAX) return false;
    setPlate(rec, text);
    return true;
}

bool caoContinue(SavesGarageSlot *rec, const CaoCar *car, char lastPlate[SAVES_NAME_BYTES + 1])
{
    rec->used = 1;
    if (strncmp(car->regPlate ? car->regPlate : "", rec->registration, SAVES_NAME_BYTES) == 0) return false;
    memset(lastPlate, 0, SAVES_NAME_BYTES + 1);
    memcpy(lastPlate, rec->registration, SAVES_NAME_BYTES);
    return true;
}
