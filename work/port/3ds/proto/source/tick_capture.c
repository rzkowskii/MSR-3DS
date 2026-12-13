#include "tick_capture.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { MAX_CAPTURE_TICKS = 18000 };

struct TickCaptureRow {
    VehicleSimPad pad;
    uint32_t dispatchBefore, dispatchAfter;
    TickCaptureState state;
};

static uint32_t fromLE(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

const char *tickCaptureLoad(TickCapture *capture, const char *path, unsigned race)
{
    FILE *file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? NULL : "could not open tick schedule";
    uint8_t header[64];
    if (fread(header, 1, sizeof header, file) != sizeof header || memcmp(header, "MSRTICK1", 8)) {
        fclose(file);
        return "invalid tick schedule header";
    }
    const uint32_t count = fromLE(header + 56);
    if (count == 0 || count > MAX_CAPTURE_TICKS || fromLE(header + 60) != race) {
        fclose(file);
        return "invalid tick schedule length or race";
    }
    capture->schedule = malloc(count * sizeof *capture->schedule);
    capture->rows = malloc(count * sizeof *capture->rows);
    const char *error = NULL;
    if (!capture->schedule || !capture->rows) error = "could not allocate tick capture buffer";
    for (uint32_t i = 0; !error && i < count; i++) {
        uint8_t pad[3];
        if (fread(pad, 1, sizeof pad, file) != sizeof pad || pad[0] > 254 || (pad[1] && pad[2])) {
            error = "invalid or truncated scheduled pad input";
        } else {
            capture->schedule[i] = (VehicleSimPad){pad[0], pad[1], pad[2]};
        }
    }
    if (!error && (fgetc(file) != EOF || ferror(file))) error = "invalid tick schedule tail";
    if (fclose(file) && !error) error = "could not close tick schedule";
    if (error) {
        tickCaptureFree(capture);
        return error;
    }
    memcpy(capture->planHash, header + 8, sizeof capture->planHash);
    memcpy(capture->token, header + 40, sizeof capture->token);
    capture->count = count;
    capture->race = race;
    return NULL;
}

static bool finiteState(const TickCaptureState *state)
{
    return isfinite(state->x) && isfinite(state->y) && isfinite(state->z)
        && isfinite(state->yaw) && isfinite(state->speed);
}

bool tickCaptureBegin(TickCapture *capture, const TickCaptureState *state)
{
    if (!finiteState(state)) return false;
    capture->initial = *state;
    capture->started = true;
    return true;
}

bool tickCaptureAppend(TickCapture *capture, VehicleSimPad pad, uint32_t dispatchBefore,
                       uint32_t dispatchAfter, const TickCaptureState *state)
{
    if (!capture->started || capture->used >= capture->count || !finiteState(state)) return false;
    capture->rows[capture->used++] = (TickCaptureRow){pad, dispatchBefore, dispatchAfter, *state};
    return true;
}

static bool writeWords(FILE *file, const uint32_t *words, unsigned count)
{
    uint8_t bytes[4 * 15];
    if (count > sizeof bytes / 4) return false;
    for (unsigned i = 0; i < count; i++) {
        for (unsigned j = 0; j < 4; j++) bytes[4*i+j] = (uint8_t)(words[i] >> (8*j));
    }
    return fwrite(bytes, 4, count, file) == count;
}

static uint32_t floatBits(float value)
{
    _Static_assert(sizeof(float) == sizeof(uint32_t), "capture requires 32-bit floats");
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

static bool writeState(FILE *file, const TickCaptureState *s)
{
    const uint32_t words[] = {s->phase, floatBits(s->x), floatBits(s->y), floatBits(s->z),
        floatBits(s->yaw), floatBits(s->speed), (uint32_t)s->clockMs, (uint32_t)s->crossingMs,
        (uint32_t)s->bestMs, s->laps, s->nextGate, s->crossings, s->contacts,
        s->scored, (uint32_t)s->kudosTenths};
    return writeWords(file, words, sizeof words / sizeof *words);
}

bool tickCaptureSave(const TickCapture *capture, const char *path,
                     unsigned session, unsigned attempt, unsigned hz)
{
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *file = fdopen(fd, "wb");
    if (!file) {
        close(fd);
        return false;
    }
    const uint32_t header[] = {capture->race, session, attempt, hz,
        capture->count, capture->used, capture->started};
    bool ok = fwrite("MSRRAW02", 1, 8, file) == 8
        && fwrite(capture->planHash, 1, sizeof capture->planHash, file) == sizeof capture->planHash
        && fwrite(capture->token, 1, sizeof capture->token, file) == sizeof capture->token
        && writeWords(file, header, sizeof header / sizeof *header);
    if (ok && capture->started) ok = writeState(file, &capture->initial);
    for (unsigned i = 0; ok && i < capture->used; i++) {
        const TickCaptureRow *row = &capture->rows[i];
        const uint8_t pad[4] = {row->pad.steer, row->pad.throttle, row->pad.brake, 0};
        const uint32_t dispatch[] = {row->dispatchBefore, row->dispatchAfter};
        ok = fwrite(pad, 1, sizeof pad, file) == sizeof pad
            && writeWords(file, dispatch, sizeof dispatch / sizeof *dispatch)
            && writeState(file, &row->state);
    }
    const uint32_t status = capture->status;
    if (ok) ok = fwrite("MSREND02", 1, 8, file) == 8 && writeWords(file, &status, 1);
    return fclose(file) == 0 && ok;
}

void tickCaptureFree(TickCapture *capture)
{
    free(capture->schedule);
    free(capture->rows);
    *capture = (TickCapture){0};
}
