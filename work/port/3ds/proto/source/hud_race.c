#include "hud_race.h"
#include <math.h>
#include <string.h>

#define HOLD_MS 4000     /* 07b93c holds the crossing time this long */
#define FIELD_CARS 33    /* car 0 is the player (EVENT_MAX_OPPONENTS) */
#define MAX_GATES 96     /* up to 32 laps * 3 gates for One-on-One gap (0x8c07ab88) */

/* Opponents' laps of this attempt, for "Fastest Lap" in a race with opponents. The original keeps one word,
 * 0x8c1a3fb8: 07dd64 lowers it to every completed lap of any car (36000000 at race start, 07db6e). */
static int32_t fieldStart[FIELD_CARS], fieldBest[FIELD_CARS];
/* Per-attempt split tracking for 0x8c07c062 / 0x8c07c1a2 / 0x8c07bee8 / 0x8c07ab88. */
static int32_t bestSplits[3];        /* [0]=lap, [1]=split2, [2]=split1 (same order as RaceEvent.times) */
static unsigned lastCrossings;
static bool lastDeltaValid;
static long lastDeltaMs;
static int32_t h2hCross[2][MAX_GATES];
static bool h2hHave[2][MAX_GATES];
static bool h2hGapValid;
static long h2hGapMs;
static int32_t h2hStampMs;

static void fieldReset(void)
{
    for (int i = 0; i < FIELD_CARS; i++) { fieldStart[i] = 0; fieldBest[i] = EVENT_NO_TIME; }
    bestSplits[0] = bestSplits[1] = bestSplits[2] = EVENT_NO_TIME;
    lastCrossings = 0;
    lastDeltaValid = false;
    lastDeltaMs = 0;
    memset(h2hHave, 0, sizeof h2hHave);
    h2hGapValid = false;
    h2hGapMs = 0;
    h2hStampMs = 0;
}

static void h2hRecord(int car, int gateIndex, int32_t crossingMs)
{
    if (car < 0 || car > 1 || gateIndex <= 0 || gateIndex >= MAX_GATES) return;
    h2hCross[car][gateIndex] = crossingMs;
    h2hHave[car][gateIndex] = true;
    if (h2hHave[0][gateIndex] && h2hHave[1][gateIndex]) {
        /* 0x8c07ab88 + 0x8c07974e: negative when player crossed first (ahead, blue), positive when behind (red). */
        h2hGapMs = (long)h2hCross[0][gateIndex] - (long)h2hCross[1][gateIndex];
        h2hStampMs = h2hCross[0][gateIndex] > h2hCross[1][gateIndex] ? h2hCross[0][gateIndex] : h2hCross[1][gateIndex];
        h2hGapValid = true;
    }
}

void hudRaceOpponentLap(int car, bool started, int32_t crossingMs)
{
    if (car < 1 || car >= FIELD_CARS) return;
    if (!started) fieldBest[car] = EVENT_NO_TIME;
    else if (crossingMs - fieldStart[car] < fieldBest[car]) fieldBest[car] = crossingMs - fieldStart[car];
    fieldStart[car] = crossingMs;
}

void hudRaceOpponentGate(int car, int lap, int gate, int32_t crossingMs)
{
    if (car != 1 || lap < 0 || gate < 0 || gate > 2) return;
    h2hRecord(1, lap * 3 + gate, crossingMs);
}

int hudRacePosition(const uint8_t *driver0, float aiClock)
{
    if (!driver0) return 0;
    int32_t finished = 0, place = 0, rank0 = 0;
    float stamp = 0.0f;
    memcpy(&finished, driver0 + 0x224, 4);
    memcpy(&place, driver0 + 0x228, 4);
    memcpy(&rank0, driver0 + 0x1f4, 4);
    memcpy(&stamp, driver0 + 0x200, 4);
    if (finished) return place > 0 ? (int)place : 0;
    if (aiClock - stamp < 1.0f) return 0;
    return rank0 >= 0 ? (int)rank0 + 1 : 0;
}

float hudOdometerStep(float distM, float vx, float vz)
{
    const float step = sqrtf(vx * vx + vz * vz);
    return step > 0.005f ? distM + step : distM;
}

static float raceOdometerM;
void hudRaceOdometerReset(float startM) { raceOdometerM = startM >= 0.0f ? startM : 0.0f; }
void hudRaceOdometerTick(const uint8_t *car)
{
    if (!car) return;
    float vx = 0.0f, vz = 0.0f;
    memcpy(&vx, car + 0x40, 4);
    memcpy(&vz, car + 0x48, 4);
    raceOdometerM = hudOdometerStep(raceOdometerM, vx, vz);
}
float hudRaceOdometerValue(void) { return raceOdometerM; }

static int messageTimer, messageNow;
static int32_t messageClock;

int hudMessage(bool blocked, bool hit, float styleHeld, bool wrongWay, bool chain, int *timer)
{
    if (blocked) return HUD_MSG_NONE;
    int shown = HUD_MSG_NONE;
    if (hit) shown = styleHeld > 1.2f ? HUD_MSG_UNLUCKY : HUD_MSG_WATCH_OUT;
    else if (wrongWay) shown = HUD_MSG_WRONG_WAY;
    else {
        if (chain) *timer = 30;
        if (*timer) shown = *timer > 20 ? HUD_MSG_KUDOS_TEXT : HUD_MSG_KUDOS_MARK;
    }
    if (*timer) (*timer)--;
    return shown;
}

long hudThisLap(int split, int lap, int limit, int32_t clock, int32_t lapStart, int32_t crossing, int32_t held)
{
    if (split == -2) return clock - crossing < HOLD_MS ? held : HUD_BLANK;
    if (split == -1) return HUD_NO_TIME;
    /* the time at the last crossing is held for 4 s (not after the very first, the start of lap 1), and for good
     * once the car has done all the laps */
    if ((lap != 0 || split != 0) && clock - crossing <= HOLD_MS) return held;
    if (limit != 0 && lap == limit) return held;
    return clock - lapStart;
}

static void fillTopLaps(long out[5], const RaceEvent *event)
{
    for (int i = 0; i < 5; i++) out[i] = HUD_NO_TIME;
    const unsigned rows = eventCompletedLapRows(event);
    for (unsigned r = 0; r < rows; r++) {
        const long t = (long)event->times[r][0];
        if (t <= 0 || t >= HUD_NO_TIME) continue;
        for (int k = 0; k < 5; k++) {
            if (t < out[k]) {
                for (int j = 4; j > k; j--) out[j] = out[j - 1];
                out[k] = t;
                break;
            }
        }
    }
}

bool hudRaceFill(HudState *st, const RaceEvent *event, const EventSetup *setup, const EventKind *kind,
                 const HudRaceInput *in)
{
    static const HudRaceInput none = {0};
    if (!in) in = &none;
    memset(st, 0, sizeof *st);
    st->mode = -1;
    st->this_lap_ms = st->best_ms = st->fastest_ms = st->average_ms = HUD_NO_TIME;
    for (int i = 0; i < 5; i++) st->top_laps[i] = HUD_NO_TIME;
    if (!event || !setup || !kind) return false;
    const bool crossed = event->phase == EVENT_RACING ||
                         (event->phase == EVENT_RESULTS && (event->crossings || event->completed));
    st->mode = setup->mode;
    st->subtype = setup->subtype;
    st->lap = crossed ? (int)event->completed : -1;
    st->laps_total = (int)event->config.laps;
    st->target_ms = (long)eventKindTargetMs(kind, &event->config);
    st->left_ms = (long)kind->timeLeftMs;
    if (event->phase == EVENT_COUNTDOWN || event->crossings < lastCrossings) fieldReset();
    if (setup->mode == EVENT_TIME_ATTACK && bestSplits[0] == EVENT_NO_TIME && in->recordMs > 0 && in->recordMs < EVENT_NO_TIME) {
        bestSplits[0] = in->recordMs;
        if (in->recordSplits[0] > 0) bestSplits[2] = in->recordSplits[0];   /* split 1 -> times[][2] */
        if (in->recordSplits[1] > 0) bestSplits[1] = in->recordSplits[1];   /* split 2 -> times[][1] */
    }
    if (event->bestMs != EVENT_NO_TIME && event->completed) {
        st->best_ms = (long)event->bestMs;                         /* "Your Best" 07b7a8: D+0x244 */
        const int32_t average = eventHotlapTime(event, HOTLAP_AVERAGE);
        if (average > 0 && average != EVENT_NO_TIME) st->average_ms = (long)average;
    }
    fillTopLaps(st->top_laps, event);
    if (setup->mode == EVENT_ONE_ON_ONE || setup->mode == EVENT_STREET_RACE) {
        /* "Fastest Lap" 07c880: the fastest lap of any car. Without the opponents' laps the panel is left out. */
        long fastest = st->best_ms;
        for (int i = 1; i < FIELD_CARS; i++)
            if (fieldBest[i] > 0 && fieldBest[i] < fastest) fastest = fieldBest[i];
        st->fastest_ms = in->fieldKnown ? fastest : HUD_BLANK;
    } else {
        /* "Fastest Lap" / "Your Fastest" 07c6de, one player: the standing record 0x8c1a3fa4. Race init 07da16 loads
         * the saved Time Attack record into it; every faster lap of the player replaces it. */
        st->fastest_ms = st->best_ms;
        if (setup->mode == EVENT_TIME_ATTACK && in->recordMs > 0 && in->recordMs < st->fastest_ms)
            st->fastest_ms = in->recordMs;
    }
    if (in->rules) {
        st->bonus_ms = (long)in->rules->clockBonus;
        if (setup->mode == EVENT_CHALLENGE) {
            st->left_ms = (long)in->rules->clockLeft;
            st->challenge_fail = (int)in->rules->failFlag;
            st->challenge_target = (int)in->rules->reqChallenge;
            st->challenge_count = (int)in->rules->challengeCount;
            st->challenge_top_kmh = in->rules->topSpeed;
            st->challenge_speed_sum_kmh = in->rules->speedSum;
            st->challenge_lap = in->rulesLap;
            st->challenge_split = in->rulesSplit;
        }
    }
    if (in->driver0) st->position = hudRacePosition(in->driver0, in->aiClock);
    if (in->odometerOn) { st->odometer_on = 1; st->odometer_m = in->odometerM; }

    /* Split deltas (0x8c07c062 / 0x8c07c1a2 / 0x8c07bee8 / 0x8c07974e) and SPLIT TIME banner (0x8c07c30c). */
    if (event->crossings > lastCrossings) {
        lastCrossings = event->crossings;
        if (event->crossings > 1) {
            const int gateIdx = (int)event->completed * 3 + (int)event->split;
            h2hRecord(0, gateIdx, event->crossingMs);
            const int idx = event->split == 0 ? 0 : event->split == 1 ? 2 : 1;
            const long cur = event->split == 0 ? (long)event->lastMs : (long)(event->crossingMs - event->startMs);
            const long ref = (long)bestSplits[idx];
            lastDeltaValid = ref > 0 && ref < HUD_NO_TIME;
            lastDeltaMs = cur - ref;
            if (event->split == 0 && event->lastMs > 0 && event->lastMs < bestSplits[0]) {
                const unsigned rows = eventCompletedLapRows(event);
                if (rows > 0) {
                    const unsigned lastRow = rows - 1;
                    bestSplits[0] = event->times[lastRow][0];
                    bestSplits[1] = event->times[lastRow][1];
                    bestSplits[2] = event->times[lastRow][2];
                } else {
                    bestSplits[0] = event->lastMs;
                }
            }
        }
    }
    if (event->crossings > 1) {
        st->split_on = 1;
        st->split_banner_age_ms = (long)(event->clock - event->crossingMs);
        if (setup->mode == EVENT_ONE_ON_ONE) {
            st->split_blink_ms = 666;
            st->split_age_ms = st->split_banner_age_ms;
            if (h2hGapValid && event->clock - h2hStampMs >= 0 && event->clock - h2hStampMs < HOLD_MS) {
                st->split_age_ms = (long)(event->clock - h2hStampMs);
                st->split_delta_valid = 1;
                st->split_delta_ms = h2hGapMs;
            }
        } else {
            st->split_blink_ms = 500;
            st->split_age_ms = st->split_banner_age_ms;
            st->split_delta_valid = lastDeltaValid ? 1 : 0;
            st->split_delta_ms = lastDeltaMs;
        }
    }

    if (crossed)
        st->this_lap_ms = hudThisLap((int)event->split, (int)event->completed, (int)event->config.laps, event->clock,
                                     event->startMs, event->crossingMs,
                                     event->split ? event->crossingMs - event->startMs : event->lastMs);
    if (event->phase != EVENT_RESULTS) {
        static RaceEvent copy;   /* eventStartHud advances the sound's state: ask a copy */
        copy = *event;
        const RaceStartHud start = eventStartHud(&copy);
        st->countdown_on = start.digit >= 0;
        st->countdown = start.digit < 0 ? 0 : start.digit;
        st->countdown_fraction = start.param;
    }
    /* 0x8c07cff2 (verified against SH-4 oracle, qa/evidence/V8b-hud-panels-and-check.md):
     * D+0x220 != 0 -> FINISH! if D+0x224 != 0 else FAILED!. */
    if (setup->mode == EVENT_CHALLENGE && in->rules && (event->phase == EVENT_RESULTS || in->rules->timedOut))
        st->finish_state = in->rules->completed ? 1 : (in->rules->failFlag || in->rules->timedOut || kind->timedOut) ? 2 : 0;
    else if (event->phase == EVENT_RESULTS)
        st->finish_state = kind->timedOut ? 2 : event->config.laps && event->completed >= event->config.laps ? 1 : 0;
    /* The message area 07cc88, which the dispatcher does not call in mode 8. One call for each tick of the race
     * clock, as the original calls it once a frame at 30 a second. */
    if (event->phase == EVENT_COUNTDOWN) messageTimer = messageNow = 0;
    if (setup->mode != EVENT_CAR_CHALLENGE) {
        const bool blocked = st->countdown_on || event->phase == EVENT_RESULTS || st->finish_state != 0;
        if (event->clock != messageClock) {
            messageClock = event->clock;
            messageNow = hudMessage(blocked, in->scoring && in->hit, in->styleHeld, in->wrongWay,
                                    in->scoring && in->chain, &messageTimer);
        }
        st->message = blocked ? HUD_MSG_NONE : messageNow;
    }
    if (setup->mode == EVENT_CHALLENGE && !in->rules) return false;
    return hud_mode_panels(st->mode, st->subtype) >= 0;
}
