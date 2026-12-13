#ifndef MSR_TICK_CAPTURE_H
#define MSR_TICK_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>
#include "vehicle_sim.h"

enum {
    TICK_CAPTURE_COMPLETE,
    TICK_CAPTURE_BAD_SETUP,
    TICK_CAPTURE_INTERRUPTED,
    TICK_CAPTURE_SIM_FAILED,
    TICK_CAPTURE_BAD_STATE,
    TICK_CAPTURE_EARLY_RESULTS,
    TICK_CAPTURE_SHORT_WINDOW,
    TICK_CAPTURE_DISPATCH_GAP = 7,
};

typedef struct {
    float x, y, z, yaw, speed;
    uint32_t phase, laps, nextGate, crossings, contacts, scored;
    int32_t clockMs, crossingMs, bestMs, kudosTenths;
} TickCaptureState;

typedef struct TickCaptureRow TickCaptureRow;
typedef struct {
    unsigned count, used, status, race;
    bool started;
    uint8_t planHash[32], token[16];
    VehicleSimPad *schedule;
    TickCaptureRow *rows;
    TickCaptureState initial;
} TickCapture;

/* For a zero-initialized recorder. Missing request leaves count zero. */
const char *tickCaptureLoad(TickCapture *capture, const char *path, unsigned race);
bool tickCaptureBegin(TickCapture *capture, const TickCaptureState *state);
bool tickCaptureAppend(TickCapture *capture, VehicleSimPad pad, uint32_t dispatchBefore,
                       uint32_t dispatchAfter, const TickCaptureState *state);
bool tickCaptureSave(const TickCapture *capture, const char *path,
                     unsigned session, unsigned attempt, unsigned hz);
void tickCaptureFree(TickCapture *capture);
#endif
