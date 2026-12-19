#ifndef MSR_DIAG_H
#define MSR_DIAG_H
#include <stdbool.h>
#include <stdint.h>
/* Hardware-test diagnostics, modelled on the Halo3DS/Halo2-3DS/AC3DS/Kingdom ports
 * (see work/port/3ds/qa/3ds-diagnostics-study.md). Everything lands under the pack folder on the SD card:
 *   msr.log (+ msr.previous.log and msr.2.log through msr.7.log), msr-fatal.log, msr-crash.txt, msr-stall.txt, msr-report-N.txt, msr.running.
 * A tester copies those files back; nothing here needs a debugger. */
void diagInit(const char *root,const char *buildId);
/* Inconsistent system counters are recorded as "unknown". */
enum { DIAG_MEMORY_TEXT=16 };
void diagAppFree(char out[DIAG_MEMORY_TEXT],bool withUnit);
void diagLog(const char *fmt,...) __attribute__((format(printf,1,2)));
/* Phase names must have static lifetime. diagPhase also writes a log line. */
void diagPhase(const char *phase);
void diagMark(const char *phase);
/* Mark a new operation after completed work and restart its watchdog interval. */
void diagBeginPhase(const char *phase);
const char *diagCurrentPhase(void);
/* Synchronous outside a race; requests a background flush during a race. */
void diagFlush(void);
/* Main thread only. Transfer the stream before the frame loop and drain it after. */
void diagBeginRaceLog(void);
/* False while the writer still owns the stream after a join error. */
bool diagEndRaceLog(void);
/* True when the stream is back on the main thread with no known log loss. */
bool diagLogComplete(void);
/* Main thread only. An open race writer with no known stream error. */
bool diagRaceRecording(void);
/* Optional guest marker for a host timing recorder. submittedFrames counts guest submissions. */
void diagRaceWindow(const char *event,unsigned session,unsigned attempt,int raceIndex,unsigned submittedFrames,const char *reason);
/* Signal completed work from loops that do not record race frame statistics. */
void diagProgress(void);
/* Start tracking the new race session before its first load operation. */
void diagStartSession(unsigned session);
/* Main thread only: log completed watchdog and report notices. */
void diagPollReports(void);
/* Intentional applet suspension is not a stall. Restart timing on resume. */
void diagWatchdogSetPaused(bool paused);
/* Per-frame timing stages. Call diagFrameBegin at the top of the loop, diagStage after each stage, diagFrameEnd last. */
typedef enum { DIAG_STAGE_INPUT,DIAG_STAGE_SIM,DIAG_STAGE_SERVICES,DIAG_STAGE_PREP,DIAG_STAGE_BEGIN_WAIT,
               DIAG_STAGE_DRAW,DIAG_STAGE_SUBMIT,DIAG_STAGE_PRESENT,DIAG_STAGE_COUNT } DiagStage;
void diagFrameBegin(void);
void diagStage(DiagStage stage);
/* Phase 0 perf telemetry: one buffered "PERF" line per heartbeat (it can add to the log flushes the race log already does; no separate writes).
 * diagSub splits the draw stage: call it right after each segment; time since the previous call (or since BEGIN_WAIT ended) is charged to it.
 * diagCountDraw/diagCountBind count GPU submissions per frame (see the wrappers in render_state.h). */
typedef enum { DIAG_SUB_SKY,DIAG_SUB_CITY,DIAG_SUB_CARS,DIAG_SUB_FX,DIAG_SUB_TRANSPARENT,DIAG_SUB_DASH,DIAG_SUB_TAIL,DIAG_SUB_COUNT } DiagSub;
void diagSub(DiagSub sub);
void diagCountDraw(unsigned triangles);
void diagCountBind(void);
/* Perf lab (P1): diagLabBegin resets the per-configuration accumulators; diagLabLine writes one flushed PERFLAB line. */
void diagLabBegin(void);
void diagLabLine(const char *cfg,unsigned ticks,float fx,float fy,float fz);
void diagLabNote(const char *fmt,...) __attribute__((format(printf,1,2)));
/* Optional one-shot SD read benchmark: runs only when <root>sd_bench.txt exists (first line = file path relative to the root, file must be >= 16 MiB), then renames the flag to sd_bench.done. Logs one SDBENCH line per request size. */
void diagSdBench(void);
/* From render_frame.c when a frame is opened: the vblanks since the last one (the PERF histogram; 0: use the frame
 * time), and under a presentation lock its interval and the last frame's CPU or GPU time (render_pace.h). */
void diagPace(unsigned vblanks,unsigned lock,float workMs);
/* Pass attempt zero outside driving, -1 for unavailable prior GPU or command time.
 * viewChanged starts a new timing window with this frame's submission. */
void diagDriveFrame(unsigned frame,unsigned attempt,float priorGpuMs,float priorCommandMs,bool viewChanged);
/* Record a refused C3D_FrameBegin after marking DIAG_STAGE_BEGIN_WAIT. */
void diagFrameBeginFailed(void);
void diagFrameEnd(unsigned frame,bool priorSample,float completedQueueMs,float completedCpuMs,float cmdBufUsage);
/* Menu loop: one call per drawn frontend frame; logs a STATS frontend line (fps, p50/p95/p99, draw, gpu) every heartbeat window. */
void diagMenuFrame(float drawMs,float gpuDraw,float gpuProc);
/* Physics cost: call once per vehicleSimTick with the elapsed svcGetSystemTick() delta. STATS lines gain "physics=avg/max ms per tick (n ticks)",
 * reset with the heartbeat window; diagPhysicsTotals returns the whole run. */
void diagPhysicsTick(unsigned long long ticks);
void diagPhysicsTotals(unsigned long long *count,double *avgMs,double *maxMs);
/* Format one status line on demand for the on-screen overlay (no newline). */
const char *diagOverlay(void);
/* Snapshot a report for background write (rotating 0-4). One request in flight. */
void diagReport(const char *reason);
void diagFatal(const char *file,int line,const char *what) __attribute__((noreturn));
typedef enum { DIAG_SHUTDOWN_OK, DIAG_SHUTDOWN_INCOMPLETE, DIAG_SHUTDOWN_WORKER_BUSY } DiagShutdownResult;
/* A busy worker retains its resources. A clean receipt requires a successful
 * final log close and running-marker removal. */
DiagShutdownResult diagShutdown(bool clean);
/* Trigger the controlled fault staged in diag_test.txt at launch, once at frame 120. */
void diagTestHook(unsigned frame);
#define DIAG_ASSERT(cond) do{ if(!(cond)) diagFatal(__FILE__,__LINE__,#cond); }while(0)
#endif
