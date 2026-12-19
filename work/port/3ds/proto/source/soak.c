#include "soak.h"
#include <string.h>
void soakReset(SoakSeries *s) { memset(s, 0, sizeof(*s)); }
void soakAdd(SoakSeries *s, int64_t v)
{
    double x = (double)s->n, y = (double)v;
    if (!s->n) { s->first = s->minv = s->maxv = v; }
    if (v < s->minv) s->minv = v;
    if (v > s->maxv) s->maxv = v;
    s->last = v; s->n++;
    s->sx += x; s->sy += y; s->sxx += x * x; s->sxy += x * y;
}
double soakSlope(const SoakSeries *s)
{
    double n = (double)s->n, d = n * s->sxx - s->sx * s->sx;
    return (s->n < 2 || d == 0.0) ? 0.0 : (n * s->sxy - s->sx * s->sy) / d;
}
int soakLeaks(const SoakSeries *s, double tol, int64_t tolTotal)
{
    double sl = soakSlope(s); int64_t net = s->last - s->first;
    if (net < 0) net = -net;
    return (sl > tol || sl < -tol) && net > tolTotal;
}
int soakGrows(const SoakSeries *s, int sign)
{
    return s->n >= SOAK_MIN_SAMPLES && soakLeaks(s, SOAK_TOL_PER_SAMPLE, SOAK_TOL_TOTAL) &&
           soakSlope(s) * sign > 0.0 && (s->last - s->first) * sign > 0;
}
int soakCountGrows(const SoakSeries *s)
{
    return s->n >= SOAK_MIN_SAMPLES && soakSlope(s) > SOAK_COUNT_TOL_PER_SAMPLE && s->last - s->first > SOAK_COUNT_TOL_TOTAL;
}

#ifdef __3DS__
#include <3ds.h>
#include <inttypes.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include "diag.h"

#define POSITION_FRAMES 120u   /* DRIVEPOS line */
#define MEMORY_FRAMES 600u     /* in-race memory sample */
#define RACE_LINE_FRAMES 3600u /* in-race SOAK line; MEMORY_FRAMES with soak.txt */
#define DETAIL_FILE "sdmc:/3ds/msr3ds/soak.txt"
#define FD_SLOTS 1024          /* newlib's descriptor table */

/* Things the game could leave open. libctru: open newlib descriptors (stdio and POSIX files, not raw FSUSER
 * handles) and the process resource-limit counters. */
enum { C_FILES, C_THREADS, C_EVENTS, C_MUTEXES, C_SEMAPHORES, C_LINEAR_BLOCKS, C_COUNT };
static const char *const countNames[C_COUNT] = {"files", "threads", "events", "mutexes", "semaphores", "linear_blocks"};
extern void *__get_handle(int fd);               /* newlib sys/iosupport.h: NULL when fd is not open */
__attribute__((weak)) int soakLinearBlocks(void) { return -1; }

static void readCounts(int64_t c[C_COUNT])
{
    static ResourceLimitType names[4] = {RESLIMIT_THREAD, RESLIMIT_EVENT, RESLIMIT_MUTEX, RESLIMIT_SEMAPHORE};
    s64 values[4] = {-1, -1, -1, -1};
    Handle limit = 0;
    if (R_SUCCEEDED(svcGetResourceLimit(&limit, CUR_PROCESS_HANDLE))) {
        if (R_FAILED(svcGetResourceLimitCurrentValues(values, limit, names, 4))) values[0] = values[1] = values[2] = values[3] = -1;
        svcCloseHandle(limit);
    }
    int files = 0;
    for (int fd = 0; fd < FD_SLOTS; fd++) files += __get_handle(fd) != NULL;
    c[C_FILES] = files;
    for (int i = 0; i < 4; i++) c[C_THREADS + i] = values[i];
    c[C_LINEAR_BLOCKS] = soakLinearBlocks();
}
#define PLACED_JUMP_M 30.0f    /* a longer step in one frame is a restart, not driving */

static struct {
    uint64_t startMs, awayFromMs, awayMs;
    uint32_t races, events[4];                   /* suspend, restore, sleep, wake */
    uint64_t frames;
    SoakSeries linear, heap, counts[C_COUNT];    /* one sample per race, first race left out as warm-up */
    int64_t heapPeak, linearLow, countPeak[C_COUNT]; /* high-water marks of every sample taken */
    int detail;                                  /* soak.txt */
    SoakSeries raceLinear, raceHeap;             /* samples inside the current race */
    uint32_t raceFrames;
    float startX, startZ, lastX, lastZ, pathM, farM;
} run;

static const char *verdict(const SoakSeries *linear, const SoakSeries *heap)
{
    if (soakGrows(linear, -1) || soakGrows(heap, 1)) return "LEAK";
    return linear->n < SOAK_MIN_SAMPLES ? "too-few-samples" : "ok";
}
/* Between races: memory and every count. leak= names what grew, "-" when nothing did. */
static const char *raceVerdict(char leak[96])
{
    int n = 0;
    leak[0] = 0;
    if (soakGrows(&run.linear, -1)) n += snprintf(leak + n, 96 - n, "linear,");
    if (soakGrows(&run.heap, 1)) n += snprintf(leak + n, 96 - n, "heap,");
    for (int i = 0; i < C_COUNT; i++)
        if (soakCountGrows(&run.counts[i])) n += snprintf(leak + n, 96 - n, "%s,", countNames[i]);
    if (n) { leak[n - 1] = 0; return "LEAK"; }
    snprintf(leak, 96, "-");
    return run.linear.n < SOAK_MIN_SAMPLES ? "too-few-samples" : "ok";
}
/* Take one sample into the high-water marks; counts come back for the caller. */
static void markHighWater(int64_t c[C_COUNT])
{
    int64_t heap = (int64_t)mallinfo().uordblks, linear = (int64_t)linearSpaceFree();
    if (heap > run.heapPeak) run.heapPeak = heap;
    if (linear < run.linearLow) run.linearLow = linear;
    readCounts(c);
    for (int i = 0; i < C_COUNT; i++) if (c[i] > run.countPeak[i]) run.countPeak[i] = c[i];
}
static void formatCounts(char out[160], const int64_t c[C_COUNT])
{
    int n = 0;
    for (int i = 0; i < C_COUNT; i++) n += snprintf(out + n, 160 - n, "%s%s=%ld", i ? " " : "", countNames[i], (long)c[i]);
}
static unsigned uptimeSeconds(void) { return (unsigned)((osGetTime() - run.startMs) / 1000u); }
static unsigned long linearKiB(void) { return (unsigned long)(linearSpaceFree() / 1024); }
static long heapUsedKiB(void) { return (long)(mallinfo().uordblks / 1024); }

void soakRunStart(void)
{
    memset(&run, 0, sizeof run);
    run.startMs = osGetTime();
    run.linearLow = INT64_MAX;
    for (int i = 0; i < C_COUNT; i++) run.countPeak[i] = -1;   /* stays -1 where a count cannot be read */
    FILE *request = fopen(DETAIL_FILE, "rb");
    if (request) { run.detail = 1; fclose(request); }
    int64_t c[C_COUNT];
    char counts[160];
    markHighWater(c);
    formatCounts(counts, c);
    char appFree[DIAG_MEMORY_TEXT];
    diagAppFree(appFree,false);
    diagLog("SOAK start linear_kib=%lu heap_used_kib=%ld app_free_kib=%s detail=%d %s", linearKiB(), heapUsedKiB(), appFree,
            run.detail, counts);
}

void soakRunApt(int type)
{
    static const char *const names[4] = {"suspend", "restore", "sleep", "wake"};
    int i = type == APTHOOK_ONSUSPEND ? 0 : type == APTHOOK_ONRESTORE ? 1 :
            type == APTHOOK_ONSLEEP ? 2 : type == APTHOOK_ONWAKEUP ? 3 : -1;
    if (i < 0) return;
    run.events[i]++;
    unsigned away = 0;
    if (i == 0 || i == 2) {                      /* leaving: nested lid-in-HOME keeps the first time */
        if (!run.awayFromMs) run.awayFromMs = osGetTime();
    } else if (run.awayFromMs) {
        uint64_t ms = osGetTime() - run.awayFromMs;
        run.awayMs += ms; run.awayFromMs = 0; away = (unsigned)(ms / 1000u);
    }
    char appFree[DIAG_MEMORY_TEXT];
    diagAppFree(appFree,false);
    diagLog("SOAK event=%s n=%" PRIu32 " uptime_s=%u away_s=%u races=%" PRIu32 " linear_kib=%lu heap_used_kib=%ld app_free_kib=%s",
            names[i], run.events[i], uptimeSeconds(), away, run.races, linearKiB(), heapUsedKiB(), appFree);
    int64_t c[C_COUNT];
    markHighWater(c);
    if (run.detail) {
        char counts[160];
        formatCounts(counts, c);
        diagLog("SOAK handles event=%s n=%" PRIu32 " %s", names[i], run.events[i], counts);
    }
    diagFlush();                                 /* power can be lost while asleep or in HOME */
}

void soakRunFrame(float x, float z, float speed, uint32_t keys)
{
    float dx = x - run.lastX, dz = z - run.lastZ, step = sqrtf(dx * dx + dz * dz);
    if (!run.raceFrames || step > PLACED_JUMP_M) { run.startX = x; run.startZ = z; }
    else run.pathM += step;
    run.lastX = x; run.lastZ = z;
    dx = x - run.startX; dz = z - run.startZ;
    float from = sqrtf(dx * dx + dz * dz);
    if (from > run.farM) run.farM = from;
    run.frames++;
    uint32_t n = ++run.raceFrames;
    if (n == 1 || !(n % POSITION_FRAMES))
        diagLog("DRIVEPOS race=%" PRIu32 " frame=%" PRIu32 " x=%.1f z=%.1f speed=%.2f keys=0x%" PRIx32 " from_start_m=%.1f path_m=%.1f",
                run.races + 1, n, (double)x, (double)z, (double)speed, keys, (double)from, (double)run.pathM);
    int64_t c[C_COUNT];
    if (n == 1) markHighWater(c);                /* the race is loaded: usually the fullest moment */
    if (n % MEMORY_FRAMES) return;
    soakAdd(&run.raceLinear, (int64_t)linearSpaceFree());
    soakAdd(&run.raceHeap, (int64_t)mallinfo().uordblks);
    markHighWater(c);
    if (n % (run.detail ? MEMORY_FRAMES : RACE_LINE_FRAMES)) return;
    char counts[160];
    formatCounts(counts, c);
    diagLog("SOAK race=%" PRIu32 " frame=%" PRIu32 " uptime_s=%u linear_kib=%lu linear_drift_kib=%ld heap_used_kib=%ld heap_drift_kib=%ld %s verdict=%s",
            run.races + 1, n, uptimeSeconds(), linearKiB(), (long)((run.raceLinear.last - run.raceLinear.first) / 1024),
            heapUsedKiB(), (long)((run.raceHeap.last - run.raceHeap.first) / 1024), counts, verdict(&run.raceLinear, &run.raceHeap));
}

void soakRunRaceEnd(int sessionEnd)
{
    run.races++;
    int64_t c[C_COUNT];
    markHighWater(c);
    if (run.races > 1) {
        soakAdd(&run.linear, (int64_t)linearSpaceFree());
        soakAdd(&run.heap, (int64_t)mallinfo().uordblks);
        for (int i = 0; i < C_COUNT; i++) soakAdd(&run.counts[i], c[i]);
    }
    char counts[160], leak[96];
    formatCounts(counts, c);
    const char *result = raceVerdict(leak);
    char appFree[DIAG_MEMORY_TEXT];
    diagAppFree(appFree,false);
    diagLog("SOAK end race=%" PRIu32 " result=%d uptime_s=%u frames=%" PRIu32 " far_m=%.1f path_m=%.1f linear_kib=%lu heap_used_kib=%ld app_free_kib=%s %s leak=%s verdict=%s",
            run.races, sessionEnd, uptimeSeconds(), run.raceFrames, (double)run.farM, (double)run.pathM,
            linearKiB(), heapUsedKiB(), appFree, counts, leak, result);
    diagFlush();
    soakReset(&run.raceLinear); soakReset(&run.raceHeap);
    run.raceFrames = 0; run.pathM = run.farM = 0.0f;
}

void soakRunFinish(void)
{
    char leak[96];
    const char *result = raceVerdict(leak);
    /* High-water marks first, on their own line: the summary line is near the log's line limit. */
    diagLog("SOAK peaks heap_peak_kib=%ld linear_low_free_kib=%ld files_peak=%ld threads_peak=%ld events_peak=%ld mutexes_peak=%ld semaphores_peak=%ld linear_blocks_peak=%ld",
            (long)(run.heapPeak / 1024), (long)(run.linearLow / 1024), (long)run.countPeak[C_FILES], (long)run.countPeak[C_THREADS],
            (long)run.countPeak[C_EVENTS], (long)run.countPeak[C_MUTEXES], (long)run.countPeak[C_SEMAPHORES], (long)run.countPeak[C_LINEAR_BLOCKS]);
    diagLog("SOAK summary uptime_s=%u away_s=%u races=%" PRIu32 " race_frames=%llu suspend=%" PRIu32 " restore=%" PRIu32
            " sleep=%" PRIu32 " wake=%" PRIu32 " linear_first_kib=%ld linear_last_kib=%ld heap_first_kib=%ld heap_last_kib=%ld leak=%s verdict=%s",
            uptimeSeconds(), (unsigned)(run.awayMs / 1000u), run.races, (unsigned long long)run.frames,
            run.events[0], run.events[1], run.events[2], run.events[3],
            (long)(run.linear.first / 1024), (long)(run.linear.last / 1024),
            (long)(run.heap.first / 1024), (long)(run.heap.last / 1024), leak, result);
}
#endif
