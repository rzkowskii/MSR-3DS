#include "diag.h"
#include "diag_queue.h"
#include <3ds.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RING_LINES 16
#define RING_WIDTH 512
#if DIAG_QUEUE_BYTES < 64 * RING_WIDTH
#error "Race logs must hold at least 64 maximum-length lines"
#endif
#define PATH_WIDTH 160
#define SAMPLE_COUNT 600
#define HEARTBEAT_MS 5000
#define DIAG_JOIN_NS 5000000000ULL
static char root_[96],build_[64];
static FILE *logFile;
static char ring[RING_LINES][RING_WIDTH];static unsigned ringCount;
static u64 startTick,lastFlushTick,frameStartTick,stageTick[DIAG_STAGE_COUNT+1],lastHeartbeatTick;
static float sample[SAMPLE_COUNT];static unsigned sampleHead,sampleFill;
static double stageSum[DIAG_STAGE_COUNT],stageMax[DIAG_STAGE_COUNT];static unsigned stageFrames;
static unsigned totalFrames,hitches,frameBeginFailures;
/* Phase 0 perf telemetry. Times in ms, folded per frame, reset with the heartbeat window. */
static u64 subLast;static double subFrame[DIAG_SUB_COUNT],subSum[DIAG_SUB_COUNT],subMax[DIAG_SUB_COUNT];
static unsigned frDraws,frTris,frBinds;static double perfDraws,perfTris,perfBinds,perfDrawsMax,perfTrisMax;
static unsigned perfFrames,vbl[6];static double gpuDrawSum,gpuDrawMax,gpuProcSum,gpuProcMax;static unsigned long linMin=~0ul,linMinWindow=~0ul;
static unsigned perfSampleFrames;
static double failedBeginWaitMs;
static bool lastQueueSample;
static double physSum,physMax,physTotalSum,physTotalMax;static unsigned long long physCount,physTotalCount;
static float lastDrawGpu,lastProcGpu,lastCmd,peakCmd;
static double lastFrameMs;
static const char *phase_="boot";
static u32 progressSession,progressFrame;
static LightEvent watchdogStop;
static u32 progressSequence;
static u32 watchdogPaused;
static volatile bool exceptionHandled;
static bool new3ds,speedup;static double boostRatio;static char overlay[96];
static unsigned stallLimitSeconds=30;
static LightLock lock;
static Thread watchdogThread;
static u8 handlerStack[16384] __attribute__((aligned(8)));

/* The race writer owns logFile from start until a successful join. */
static Thread raceLogThread;
static LightEvent raceLogWake;
static u32 raceLogging;
static DiagQueue raceLog;
static unsigned raceLogPeak,raceLogDropped;
static bool raceLogStopping,raceLogDrainTimedOut;
static _Atomic bool logWriteFailed,logIncomplete;

typedef enum { FAULT_NONE, FAULT_NULLWRITE, FAULT_CRASH, FAULT_ASSERT, FAULT_STALL } DiagFault;
static const char *const faultNames[]={
    [FAULT_NULLWRITE]="nullwrite", [FAULT_CRASH]="crash", [FAULT_ASSERT]="assert", [FAULT_STALL]="stall"
};
static DiagFault testFault;

typedef struct {
    const char *phase;
    u64 detectedTick;
    u32 session,frame,sequence;
    unsigned seconds,limit;
    bool saved;
} StallNotice;
/* Only the watchdog produces notices. The main thread consumes them. */
static StallNotice pendingStall;
static u32 stallPending;

typedef struct {
    unsigned slot,frames,hitches,sampleCount,tailCount,beginFailures;
    bool queueSample;
    unsigned long linearFreeKiB;
    char appFree[DIAG_MEMORY_TEXT];
    int heapUsedKiB;
    unsigned long long physicsTicks;
    double elapsedMs,stageAvg[DIAG_STAGE_COUNT],physicsAvg,physicsMax,writeMs,failedWaitMs;
    float drawGpu,procGpu,cmdPeak,samples[SAMPLE_COUNT];
    const char *phase;
    char reason[64],tail[RING_LINES][RING_WIDTH];
    bool saved;
} ManualReport;
/* The main thread fills an empty slot. The worker owns it until it publishes completion. */
enum { REPORT_EMPTY, REPORT_QUEUED, REPORT_FINISHED };
static ManualReport manualReport;
static u32 reportState,reportStopping;
static LightEvent reportWake;
static Thread reportThread;

static void makePath(char out[PATH_WIDTH],const char *name)
{
    snprintf(out,PATH_WIDTH,"%s%s",root_,name);
}
static FILE *openDiagnosticFile(const char *name,const char *mode)
{
    char file[PATH_WIDTH];
    makePath(file,name);
    return fopen(file,mode);
}
static double ms(u64 ticks){return ticks*1000.0/SYSCLOCK_ARM11;}
static double sinceStart(void){return ms(svcGetSystemTick()-startTick);}
static bool writeText(const char *name,const char *mode,const char *text)
{
    FILE *f=openDiagnosticFile(name,mode);
    if (!f) return false;
    bool ok=fputs(text,f)!=EOF;
    if (fclose(f)!=0) ok=false;
    return ok;
}
static void appendRing(const char *line)
{
    snprintf(ring[ringCount%RING_LINES],RING_WIDTH,"%s",line);ringCount++;
}
static unsigned copyRing(char tail[RING_LINES][RING_WIDTH])
{
    unsigned count=ringCount<RING_LINES?ringCount:RING_LINES;
    unsigned first=ringCount-count;
    for (unsigned i=0;i<count;i++) memcpy(tail[i],ring[(first+i)%RING_LINES],RING_WIDTH);
    return count;
}
static void flushLog(void)
{
    if (logFile && fflush(logFile)!=0) logWriteFailed=true;
    lastFlushTick=svcGetSystemTick();
}
static void writeLogLine(const char *line)
{
    if (fputs(line,logFile)==EOF || fputc('\n',logFile)==EOF) logWriteFailed=true;
}
static void raceLogWriter(void *arg)
{
    (void)arg;
    for (;;) {
        LightEvent_Wait(&raceLogWake);
        for (;;) {
            char batch[RING_WIDTH];
            LightLock_Lock(&lock);
            size_t count=diagQueueTake(&raceLog,batch,sizeof batch);
            bool stopping=raceLogStopping;
            LightLock_Unlock(&lock);
            if (!count) {
                flushLog();
                if (stopping) return;
                break;
            }
            if (fwrite(batch,1,count,logFile)!=count) logWriteFailed=true;
        }
    }
}
static void finishRaceSamples(void);
void diagBeginRaceLog(void)
{
    if (__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) return;
    raceLog.head=raceLog.used=0;
    raceLogPeak=raceLogDropped=0;
    raceLogStopping=raceLogDrainTimedOut=false;
    LightEvent_Init(&raceLogWake,RESET_ONESHOT);
    Thread writer=logFile?threadCreate(raceLogWriter,NULL,16384,0x3f,-2,false):NULL;
    LightLock_Lock(&lock);
    raceLogThread=writer;
    __atomic_store_n(&raceLogging,1,__ATOMIC_RELEASE);
    LightLock_Unlock(&lock);
}
bool diagEndRaceLog(void)
{
    if (!__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) return true;
    /* Finish the partial heartbeat before the worker drains. Otherwise the
     * last few seconds are lost or counted against the next circuit. */
    if (!raceLogStopping) finishRaceSamples();
    bool available=raceLogThread!=NULL;
    if (available) {
        LightLock_Lock(&lock);
        raceLogStopping=true;
        LightLock_Unlock(&lock);
        LightEvent_Signal(&raceLogWake);
        if (threadJoin(raceLogThread,DIAG_JOIN_NS)!=0) {
            logIncomplete=true;
            raceLogDrainTimedOut=true;
            static const char message[]="MSR race log writer drain timed out";
            svcOutputDebugString(message,sizeof message-1);
            return false;
        }
        threadFree(raceLogThread);
    }
    LightLock_Lock(&lock);
    raceLogThread=NULL;
    __atomic_store_n(&raceLogging,0,__ATOMIC_RELEASE);
    LightLock_Unlock(&lock);
    diagLog("LOG race queue session=%lu peak_bytes=%u capacity_bytes=%u dropped=%u",
        (unsigned long)__atomic_load_n(&progressSession,__ATOMIC_RELAXED),raceLogPeak,DIAG_QUEUE_BYTES,raceLogDropped);
    if (!available || raceLogDropped || logWriteFailed || raceLogDrainTimedOut) {
        logIncomplete=true;
        diagLog("LOG race output incomplete: writer=%s dropped=%u write_failed=%u drain_timed_out=%u",
            available?"joined":"unavailable",raceLogDropped,(unsigned)logWriteFailed,(unsigned)raceLogDrainTimedOut);
    }
    return true;
}
bool diagRaceRecording(void)
{
    return raceLogThread && !logIncomplete && !logWriteFailed;
}
bool diagLogComplete(void)
{
    return !__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE) && !logIncomplete && !logWriteFailed;
}
void diagFlush(void)
{
    if (__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) {
        if (raceLogThread) LightEvent_Signal(&raceLogWake);
    } else flushLog();
}
typedef enum { LOG_BUFFERED, LOG_TIMED, LOG_IMMEDIATE } LogFlush;
static void logLine(LogFlush mode,const char *fmt,va_list ap)
{
    char text[RING_WIDTH-24],line[RING_WIDTH];
    vsnprintf(text,sizeof text,fmt,ap);
    snprintf(line,sizeof line,"[%9.1f] %s",sinceStart(),text);
    bool queued=false;
    LightLock_Lock(&lock);
    appendRing(line);
    if (__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) {
        bool empty=raceLog.used==0;
        if (raceLogThread && !raceLogStopping && diagQueuePush(&raceLog,line)) {
            queued=empty;
            if (raceLog.used>raceLogPeak) raceLogPeak=(unsigned)raceLog.used;
        } else {
            raceLogDropped++;
            logIncomplete=true;
        }
        LightLock_Unlock(&lock);
        if (queued) LightEvent_Signal(&raceLogWake);
        return;
    }
    if (logFile) {
        writeLogLine(line);
        if (mode==LOG_IMMEDIATE || (mode==LOG_TIMED && ms(svcGetSystemTick()-lastFlushTick)>=1000.0)) flushLog();
    }
    LightLock_Unlock(&lock);
}
void diagLog(const char *fmt,...){va_list ap;va_start(ap,fmt);logLine(LOG_TIMED,fmt,ap);va_end(ap);}
static void logUrgent(const char *fmt,...){va_list ap;va_start(ap,fmt);logLine(LOG_IMMEDIATE,fmt,ap);va_end(ap);}
static void logWithFlush(LogFlush mode,const char *fmt,...) __attribute__((format(printf,2,3)));
static void logWithFlush(LogFlush mode,const char *fmt,...)
{
    va_list ap;va_start(ap,fmt);logLine(mode,fmt,ap);va_end(ap);
}
const char *diagCurrentPhase(void){return __atomic_load_n(&phase_,__ATOMIC_RELAXED);}
static u32 completedFrame(void){return __atomic_load_n(&progressFrame,__ATOMIC_RELAXED);}
static void logPendingStall(void)
{
    if (!__atomic_load_n(&stallPending,__ATOMIC_ACQUIRE)) return;
    StallNotice notice=pendingStall;
    __atomic_store_n(&stallPending,0,__ATOMIC_RELEASE);
    const char *phase=diagCurrentPhase();
    diagMark("diagnostic-stall-log");
    logUrgent("STALL main loop did not advance for %u s after %lu frames phase=%s report=%s progress_sequence=%lu"
              " session=%lu detected_ms=%.1f log_delay_ms=%.1f threshold_s=%u",
        notice.seconds,(unsigned long)notice.frame,notice.phase,notice.saved?"written":"unavailable",(unsigned long)notice.sequence,
        (unsigned long)notice.session,ms(notice.detectedTick-startTick),ms(svcGetSystemTick()-notice.detectedTick),notice.limit);
    diagMark(phase);
}
static void logFinishedReport(void)
{
    if (__atomic_load_n(&reportState,__ATOMIC_ACQUIRE)!=REPORT_FINISHED) return;
    const char *phase=diagCurrentPhase();
    diagMark("diagnostic-report-log");
    if (manualReport.saved)
        diagLog("REPORT written: msr-report-%u.txt (%s) write_ms=%.1f",manualReport.slot,manualReport.reason,manualReport.writeMs);
    else
        diagLog("REPORT msr-report-%u.txt could not be written (%s) write_ms=%.1f",manualReport.slot,manualReport.reason,manualReport.writeMs);
    __atomic_store_n(&reportState,REPORT_EMPTY,__ATOMIC_RELEASE);
    diagMark(phase);
}
void diagPollReports(void)
{
    logPendingStall();
    logFinishedReport();
}
void diagRaceWindow(const char *event,unsigned session,unsigned attempt,int raceIndex,unsigned submittedFrames,const char *reason)
{
    char marker[192];
    int length=snprintf(marker,sizeof marker,"MSR_RACE_WINDOW/1 event=%s session=%u attempt=%u race_index=%d submitted_frames=%u reason=%s",
        event,session,attempt,raceIndex,submittedFrames,reason);
    if (length>0 && (size_t)length<sizeof marker) svcOutputDebugString(marker,length);
}
void diagMark(const char *phase){__atomic_store_n(&phase_,phase,__ATOMIC_RELAXED);}
void diagPhase(const char *phase){diagMark(phase);logUrgent("PHASE %s",phase);}
void diagAppFree(char out[DIAG_MEMORY_TEXT],bool withUnit)
{
    /* libctru's unsigned subtraction wraps if the application region
     * reports more used bytes than its configured size. */
    const u32 total=osGetMemRegionSize(MEMREGION_APPLICATION);
    s64 used=-1;
    if (!total || R_FAILED(svcGetSystemInfo(&used,0,MEMREGION_APPLICATION)) || used<0 || used>total)
        strcpy(out,"unknown");
    else
        snprintf(out,DIAG_MEMORY_TEXT,"%lu%s",(unsigned long)((total-(u32)used)/1024),withUnit ? " KiB" : "");
}
static void memoryLine(const char *tag)
{
    struct mallinfo mi=mallinfo();
    char appFree[DIAG_MEMORY_TEXT];
    diagAppFree(appFree,true);
    logUrgent("MEM %s: app_free=%s linear_free=%lu KiB heap_used=%d KiB heap_free=%d KiB",tag,
        appFree,(unsigned long)(linearSpaceFree()/1024),mi.uordblks/1024,mi.fordblks/1024);
}
static double spinRate(void)
{
    u64 end=svcGetSystemTick()+SYSCLOCK_ARM11/50;volatile unsigned long n=0;
    while (svcGetSystemTick()<end) n++;
    return (double)n;
}
static bool rotateLog(void)
{
    char current[PATH_WIDTH],previous[PATH_WIDTH];
    makePath(current,"msr.log");
    makePath(previous,"msr.previous.log");
    if (access(current,F_OK)!=0) return errno==ENOENT;
    /* Keep eight launches, including the two names used by existing tools.
     * Move older logs only at boot, never during a race. */
    if (access(previous,F_OK)==0) {
        char src[PATH_WIDTH],dst[PATH_WIDTH],leaf[32];
        makePath(dst,"msr.7.log");
        if (remove(dst)!=0 && errno!=ENOENT) return false;
        for (int i=6;i>=1;i--) {
            snprintf(leaf,sizeof leaf,"msr.%d.log",i);
            makePath(src,i==1 ? "msr.previous.log" : leaf);
            if (rename(src,dst)!=0 && errno!=ENOENT) return false;
            strcpy(dst,src);
        }
    } else if (errno!=ENOENT) return false;
    return rename(current,previous)==0;
}
static void writeCrash(const char *kind,const char *detail,const u32 *r,u32 sp,u32 lr,u32 pc,u32 cpsr)
{
    static char tail[RING_LINES][RING_WIDTH];
    unsigned count=0;
    bool haveTail=LightLock_TryLock(&lock)==0;
    if (haveTail) {
        count=copyRing(tail);
        LightLock_Unlock(&lock);
    }
    FILE *f=openDiagnosticFile("msr-crash.txt","wb");if (!f) return;
    fprintf(f,"MSR 3DS crash report\nbuild: %s\nkind: %s\n%s\nphase: %s\nframe: %lu\nelapsed_ms: %.1f\n",build_,kind,detail,diagCurrentPhase(),(unsigned long)completedFrame(),sinceStart());
    if (r) {
        fprintf(f,"pc=%08lx lr=%08lx sp=%08lx cpsr=%08lx\n",(unsigned long)pc,(unsigned long)lr,(unsigned long)sp,(unsigned long)cpsr);
        for (int i=0;i<13;i++) fprintf(f,"r%d=%08lx%s",i,(unsigned long)r[i],i%4==3?"\n":" ");
        fprintf(f,"\ncode words at pc-8..pc+4:");
        if (pc>0x100000 && pc<0x30000000) {const u32 *c=(const u32*)(pc&~3u);for (int i=-2;i<=1;i++) fprintf(f," %08lx",(unsigned long)c[i]);}
        fprintf(f,"\nstack (sp..sp+0x80):\n");
        if (sp>0x1000000 && sp<0x10000000) {const u32 *s=(const u32*)(sp&~3u);for (int i=0;i<32;i++) fprintf(f,"%08lx%s",(unsigned long)s[i],i%8==7?"\n":" ");}
    }
    fprintf(f,"\nlast log lines:\n");
    if (!haveTail) fputs("  (unavailable: log ring was busy)\n",f);
    for (unsigned i=0;i<count;i++) fprintf(f,"  %s\n",tail[i]);
    fprintf(f,"\nSymbolize pc/lr against the matching msr3ds.elf (build %s). Keep the ELF of every tested 3DSX.\n",build_);
    fclose(f);
}
static void __attribute__((noreturn)) onException(ERRF_ExceptionInfo *info,CpuRegisters *regs)
{
    if (!exceptionHandled) {
        exceptionHandled=true;
        char detail[160];
        snprintf(detail,sizeof detail,"exception type %d fsr=%08lx far=%08lx",(int)info->type,(unsigned long)info->fsr,(unsigned long)info->far);
        writeCrash("CPU exception",detail,regs->r,regs->sp,regs->lr,regs->pc,regs->cpsr);
        if (!__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) {
            logUrgent("CRASH %s pc=%08lx lr=%08lx",detail,(unsigned long)regs->pc,(unsigned long)regs->lr);
            if (logFile) fclose(logFile);
        }
    }
    ERRF_ExceptionHandler(info,regs);
    for (;;) svcSleepThread(1000000000LL);
}
void __real_svcBreak(UserBreakType reason);
void __wrap_svcBreak(UserBreakType reason)
{
    if (!exceptionHandled) {
        exceptionHandled=true;char detail[96];snprintf(detail,sizeof detail,"svcBreak(%d) called (assert, abort or library panic)",(int)reason);
        writeCrash("svcBreak",detail,NULL,0,0,0,0);
        if (!__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) logUrgent("CRASH %s",detail);
    }
    __real_svcBreak(reason);
}
void __real_abort(void);
void __wrap_abort(void) __attribute__((noreturn));
void __wrap_abort(void)
{
    if (!exceptionHandled) {
        exceptionHandled=true;writeCrash("abort","abort() called",NULL,0,0,0,0);
        if (!__atomic_load_n(&raceLogging,__ATOMIC_ACQUIRE)) logUrgent("CRASH abort()");
    }
    for (;;) __real_svcBreak(USERBREAK_PANIC);
}
void diagFatal(const char *file,int line,const char *what)
{
    const char *base=strrchr(file,'/');base=base?base+1:file;
    const char *phase=diagCurrentPhase();u32 frame=completedFrame();
    logUrgent("FATAL: %s:%d: %s (phase %s frame %lu)",base,line,what,phase,(unsigned long)frame);
    FILE *f=openDiagnosticFile("msr-fatal.log","ab");if (f) {fprintf(f,"build %s FATAL: %s:%d: %s phase=%s frame=%lu\n",build_,base,line,what,phase,(unsigned long)frame);fclose(f);}
    diagEndRaceLog();
    svcBreak(USERBREAK_PANIC);
    for (;;) svcSleepThread(1000000000LL);
}
static float percentile(float *sorted,unsigned n,float p)
{
    if (!n) return 0;
    unsigned rank=(unsigned)(p*n+0.999f);if (rank<1) rank=1;if (rank>n) rank=n;return sorted[rank-1];
}
static int cmpf(const void *a,const void *b){float x=*(const float*)a,y=*(const float*)b;return x<y?-1:x>y;}
static void sampleStats(float *samples,unsigned n,float *p50,float *p95,float *p99,float *mx)
{
    qsort(samples,n,sizeof(float),cmpf);
    *p50=percentile(samples,n,.5f);*p95=percentile(samples,n,.95f);*p99=percentile(samples,n,.99f);*mx=n?samples[n-1]:0;
}
void diagPhysicsTick(unsigned long long ticks)
{
    double d=ms(ticks);physSum+=d;physCount++;if (d>physMax) physMax=d;
    physTotalSum+=d;physTotalCount++;if (d>physTotalMax) physTotalMax=d;
}
void diagPhysicsTotals(unsigned long long *count,double *avgMs,double *maxMs)
{
    *count=physTotalCount;*avgMs=physTotalCount?physTotalSum/physTotalCount:0;*maxMs=physTotalMax;
}
static double stageAverage(DiagStage stage)
{
    return stageFrames ? stageSum[stage]/stageFrames : 0.0;
}
static double stageElapsed(DiagStage stage,u64 now)
{
    u64 start=stageTick[stage],end=stageTick[stage+1]?stageTick[stage+1]:now;
    return end>=start ? ms(end-start) : 0.0;
}
static void statsLine(const char *tag,LogFlush mode)
{
    float tmp[SAMPLE_COUNT],p50,p95,p99,mx;unsigned n=sampleFill;
    memcpy(tmp,sample,n*sizeof(float));sampleStats(tmp,n,&p50,&p95,&p99,&mx);
    double fps=0;if (n) {double sum=0;for (unsigned i=0;i<n;i++) sum+=sample[i];fps=1000.0*n/sum;}
    const double prep=stageAverage(DIAG_STAGE_PREP),wait=stageAverage(DIAG_STAGE_BEGIN_WAIT);
    const double commands=stageAverage(DIAG_STAGE_DRAW),submit=stageAverage(DIAG_STAGE_SUBMIT);
    logWithFlush(mode,"STATS %s: frames=%u fps=%.1f ms p50=%.1f p95=%.1f p99=%.1f max=%.1f hitches>50ms=%u | input=%.2f sim=%.2f draw=%.2f present=%.2f | gpu draw=%.2f proc=%.2f cmdbuf=%.0f%% peak=%.0f%% | physics=%.4f/%.4f ms/tick n=%llu"
        " | prep=%.2f beginwait=%.2f commands=%.2f submit=%.2f beginfail=%u failedwaitms=%.2f queuesample=%d services=%.2f",
        tag,totalFrames,fps,p50,p95,p99,mx,hitches,
        stageAverage(DIAG_STAGE_INPUT),stageAverage(DIAG_STAGE_SIM),prep+wait+commands,submit+stageAverage(DIAG_STAGE_PRESENT),
        lastDrawGpu,lastProcGpu,lastCmd*100,peakCmd*100,physCount?physSum/physCount:0,physMax,physCount,
        prep,wait,commands,submit,frameBeginFailures,failedBeginWaitMs,lastQueueSample,stageAverage(DIAG_STAGE_SERVICES));
}
/* Frontend heartbeat (T6, 12 Dec): the menu loop has no diagFrameEnd, so the console log never showed its frame rate (F11). Once
 * per HEARTBEAT_MS window, one line shaped like the race STATS line. frameMs is the time since the previous drawn menu frame,
 * drawMs the CPU time from C3D_FrameBegin to C3D_FrameEnd, gpuDraw/gpuProc the citro3d timers (0 when no sample). */
void diagMenuFrame(float drawMs,float gpuDraw,float gpuProc)
{
    static float ring[SAMPLE_COUNT],drawSum,gpuDrawSum,gpuProcSum;static unsigned n,hitch,gpuN,frames;
    static u64 lastTick,windowTick;
    const u64 now=svcGetSystemTick();
    if (!lastTick) {lastTick=windowTick=now;return;}
    const float total=(float)ms(now-lastTick);lastTick=now;
    if (n<SAMPLE_COUNT) ring[n++]=total;
    frames++;drawSum+=drawMs;if (total>50.0f) hitch++;
    if (gpuDraw>0||gpuProc>0) {gpuN++;gpuDrawSum+=gpuDraw;gpuProcSum+=gpuProc;}
    if (ms(now-windowTick)<HEARTBEAT_MS) return;
    float p50,p95,p99,mx;double sum=0;for (unsigned i=0;i<n;i++) sum+=ring[i];
    sampleStats(ring,n,&p50,&p95,&p99,&mx);
    const double g=gpuN?gpuN:1;
    logWithFlush(LOG_BUFFERED,"STATS frontend: frames=%u fps=%.1f ms p50=%.1f p95=%.1f p99=%.1f max=%.1f hitches>50ms=%u | draw=%.2f | gpu draw=%.2f proc=%.2f",
        frames,sum>0?1000.0*n/sum:0.0,p50,p95,p99,mx,hitch,drawSum/(frames?frames:1),gpuDrawSum/g,gpuProcSum/g);
    n=frames=hitch=gpuN=0;drawSum=gpuDrawSum=gpuProcSum=0;windowTick=now;
}
/* Perf lab (P1): per-configuration accumulators, separate from the heartbeat PERF window. */
#define LAB_MAX_FRAMES 2048
static struct {bool on;unsigned n,vbl[6];float ms[LAB_MAX_FRAMES];double draw,drawMax,proc,cmd,tris,trisMax,draws,drawsMax,binds;unsigned gpuN;} lab;
void diagLabBegin(void){memset(&lab,0,sizeof lab);lab.on=true;}
void diagLabLine(const char *cfg,unsigned ticks,float fx,float fy,float fz)
{
    float p50,p95,p99,mx;unsigned n=lab.n;double sum=0;for (unsigned i=0;i<n;i++) sum+=lab.ms[i];
    sampleStats(lab.ms,n,&p50,&p95,&p99,&mx);
    const double fn=n?n:1,g=lab.gpuN?lab.gpuN:1;
    logWithFlush(LOG_IMMEDIATE,"PERFLAB cfg=%s ticks=%u frames=%u fps=%.1f frame_ms p50/p95/max=%.1f/%.1f/%.1f gpu_draw_ms avg/max=%.2f/%.2f gpu_proc_ms avg=%.2f"
        " cmd_ms avg=%.2f tris avg/max=%.0f/%.0f draws avg/max=%.0f/%.0f binds avg=%.0f vblank1=%u vblank2=%u vblank3+=%u final=%.4f,%.4f,%.4f",
        cfg,ticks,n,sum>0?1000.0*n/sum:0.0,p50,p95,mx,lab.draw/g,lab.drawMax,lab.proc/g,lab.cmd/fn,lab.tris/fn,lab.trisMax,lab.draws/fn,lab.drawsMax,lab.binds/fn,
        lab.vbl[1],lab.vbl[2],lab.vbl[3]+lab.vbl[4]+lab.vbl[5],(double)fx,(double)fy,(double)fz);
    lab.on=false;
}
void diagLabNote(const char *fmt,...)
{
    char text[160];va_list ap;va_start(ap,fmt);vsnprintf(text,sizeof text,fmt,ap);va_end(ap);
    logWithFlush(LOG_IMMEDIATE,"%s",text);
}
/* Presentation (render_pace.h): vblanks the frame being measured lasted, the lock, and the work time under it. */
static unsigned paceVblanks,paceLock,paceSamples;static double paceSum,paceMax;
static float paceWorkMs;
void diagPace(unsigned vblanks,unsigned lock,float workMs)
{
    paceVblanks=vblanks;paceLock=lock;paceWorkMs=workMs;
    if (lock && workMs>0) {paceSamples++;paceSum+=workMs;if (workMs>paceMax) paceMax=workMs;}
}
/* Count only intervals between two consecutive driving frames in the
 * same attempt. The prior GPU sample belongs to the earlier submission.
 * Keep exact summed and worst intervals even for stalls longer than 5. */
static struct {
    unsigned attempt,first,last,count,total,one,two,worst,worstFrame;
    unsigned lock1,lock2,missed,worstLock;
    unsigned draws,tris,binds;
    float peakGpu,worstGpu,worstWork,worstCommand;
    unsigned pairs,overOne,overTwo;
    double pairSum;
} drive;
static unsigned roadDraws,roadTris,roadBinds;

static void driveLine(void)
{
    if (drive.count) {
        logWithFlush(LOG_BUFFERED,"ROAD PACE session=%lu attempt=%u first=%u last=%u intervals=%u vblanks=%u"
                     " one=%u two=%u late=%u worst=%u at=%u gpu_max_ms=%.2f"
                     " lock1=%u lock2=%u missed=%u at_lock=%u at_gpu_ms=%.2f at_work_ms=%.2f"
                     " at_draws=%u at_tris=%u at_binds=%u at_cmd_ms=%.2f"
                     " pair_n=%u pair_sum_ms=%.2f over1=%u over2=%u",
                     (unsigned long)__atomic_load_n(&progressSession,__ATOMIC_RELAXED),drive.attempt,
                     drive.first,drive.last,drive.count,drive.total,drive.one,drive.two,
                     drive.count-drive.one-drive.two,drive.worst,drive.worstFrame,drive.peakGpu,
                     drive.lock1,drive.lock2,drive.missed,drive.worstLock,drive.worstGpu,drive.worstWork,
                     drive.draws,drive.tris,drive.binds,drive.worstCommand,
                     drive.pairs,drive.pairSum,drive.overOne,drive.overTwo);
        drive.pairs=drive.overOne=drive.overTwo=0;
        drive.pairSum=0;
        drive.lock1=drive.lock2=drive.missed=0;
        drive.count=drive.total=drive.one=drive.two=drive.worst=0;
        drive.peakGpu=0;
    }
}
void diagDriveFrame(unsigned frame,unsigned attempt,float priorGpuMs,float priorCommandMs,bool viewChanged)
{
    if (drive.attempt!=attempt) driveLine();
    else if (attempt && paceVblanks && frame) {
        if (!drive.count) drive.first=frame-1;
        drive.last=frame;
        drive.count++;
        drive.total+=paceVblanks;
        drive.one+=paceVblanks==1;
        drive.two+=paceVblanks==2;
        drive.lock1+=paceLock==1;
        drive.lock2+=paceLock==2;
        drive.missed+=paceLock && paceVblanks>paceLock;
        /* Work for one submission, independent of how the governor paced it.
         * Count budgets separately from actual missed display intervals. */
        if (paceLock && priorCommandMs>=0 && priorGpuMs>=0) {
            const float pair=priorCommandMs+priorGpuMs;
            drive.pairs++;
            drive.pairSum+=pair;
            drive.overOne+=pair>1000.0f/59.83f;
            drive.overTwo+=pair>2000.0f/59.83f;
        }
        if (paceVblanks>drive.worst || (paceVblanks==drive.worst && priorGpuMs>drive.worstGpu)) {
            drive.worst=paceVblanks;drive.worstFrame=frame-1;
            drive.worstLock=paceLock;drive.worstGpu=priorGpuMs;
            drive.worstCommand=priorCommandMs;
            drive.worstWork=paceLock && paceWorkMs>0 ? paceWorkMs : -1.0f;
            drive.draws=roadDraws;drive.tris=roadTris;drive.binds=roadBinds;
        }
        if (priorGpuMs>drive.peakGpu) drive.peakGpu=priorGpuMs;
    }
    /* This interval still belongs to the outgoing view. The current
     * submission's counters go with the NEXT interval, even at a switch. */
    if (viewChanged) driveLine();
    drive.attempt=attempt;
    roadDraws=frDraws;roadTris=frTris;roadBinds=frBinds;
}

static void perfLine(void)
{
    driveLine();
    const double n=perfFrames?perfFrames:1,g=perfSampleFrames?perfSampleFrames:1;
    logWithFlush(LOG_BUFFERED,"PERF frames=%u | sub ms avg/max (CPU command recording): clear+sky=%.2f/%.2f city=%.2f/%.2f cars=%.2f/%.2f hl+win+opp=%.2f/%.2f transp=%.2f/%.2f dash=%.2f/%.2f tail=%.2f/%.2f"
        " | 3D-scene per frame (excludes dashboard/citro2d): draws=%.0f(max %.0f) tris=%.0f(max %.0f) texbinds=%.0f | gpu drawing=%.2f/%.2f proc=%.2f/%.2f"
        " | vblanks/frame 1=%u 2=%u 3=%u 4=%u 5+=%u | linear_min_KiB window=%lu run=%lu",perfFrames,
        subSum[0]/n,subMax[0],subSum[1]/n,subMax[1],subSum[2]/n,subMax[2],subSum[3]/n,subMax[3],subSum[4]/n,subMax[4],subSum[5]/n,subMax[5],subSum[6]/n,subMax[6],
        perfDraws/n,perfDrawsMax,perfTris/n,perfTrisMax,perfBinds/n,gpuDrawSum/g,gpuDrawMax,gpuProcSum/g,gpuProcMax,
        vbl[1],vbl[2],vbl[3],vbl[4],vbl[5],linMinWindow==~0ul?0ul:linMinWindow,linMin==~0ul?0ul:linMin);
    if (paceLock) logWithFlush(LOG_BUFFERED,"PERF pace lock=%u work_ms avg=%.1f max=%.1f",paceLock,paceSum/(paceSamples?paceSamples:1),paceMax);
    paceSamples=0;paceSum=paceMax=0;
    for (int i=0;i<DIAG_SUB_COUNT;i++) subSum[i]=subMax[i]=0;
    perfFrames=perfSampleFrames=0;perfDraws=perfTris=perfBinds=perfDrawsMax=perfTrisMax=0;
    gpuDrawSum=gpuDrawMax=gpuProcSum=gpuProcMax=0;memset(vbl,0,sizeof vbl);linMinWindow=~0ul;
}
static void finishRaceSamples(void)
{
    if (perfFrames) perfLine();
    drive.attempt=0;
    for (int i=0;i<DIAG_STAGE_COUNT;i++) stageSum[i]=stageMax[i]=0;
    stageFrames=0;physSum=physMax=0;physCount=0;
}
void diagFrameBegin(void){frameStartTick=svcGetSystemTick();stageTick[0]=frameStartTick;frDraws=frTris=frBinds=0;for (int i=0;i<DIAG_SUB_COUNT;i++) subFrame[i]=0;}
void diagProgress(void){__atomic_add_fetch(&progressSequence,1,__ATOMIC_RELEASE);}
void diagStartSession(unsigned session)
{
    __atomic_store_n(&progressSession,session,__ATOMIC_RELAXED);
    __atomic_store_n(&progressFrame,0,__ATOMIC_RELAXED);
    diagProgress();
}
void diagBeginPhase(const char *phase)
{
    diagMark(phase);
    diagProgress();
}
void diagWatchdogSetPaused(bool paused)
{
    diagProgress();
    __atomic_store_n(&watchdogPaused,paused,__ATOMIC_RELEASE);
}
void diagStage(DiagStage s){u64 t=svcGetSystemTick();stageTick[s+1]=t;if (s==DIAG_STAGE_BEGIN_WAIT) subLast=t;}
void diagSub(DiagSub sub){u64 t=svcGetSystemTick();subFrame[sub]+=ms(t-subLast);subLast=t;}
void diagCountDraw(unsigned tris){frDraws++;frTris+=tris;}
void diagCountBind(void){frBinds++;}
void diagFrameBeginFailed(void)
{
    frameBeginFailures++;
    failedBeginWaitMs+=stageElapsed(DIAG_STAGE_BEGIN_WAIT,stageTick[DIAG_STAGE_BEGIN_WAIT+1]);
    memset(stageTick,0,sizeof stageTick);
}
void diagFrameEnd(unsigned frame,bool priorSample,float drawGpu,float procGpu,float cmd)
{
    u64 now=svcGetSystemTick();double total=ms(now-frameStartTick);
    __atomic_store_n(&progressFrame,frame+1,__ATOMIC_RELAXED);
    lastFrameMs=total;
    totalFrames++;lastQueueSample=priorSample;lastDrawGpu=drawGpu;lastProcGpu=procGpu;lastCmd=cmd;if (cmd>peakCmd) peakCmd=cmd;
    diagProgress();
    sample[sampleHead]=(float)total;sampleHead=(sampleHead+1)%SAMPLE_COUNT;if (sampleFill<SAMPLE_COUNT) sampleFill++;
    for (int i=0;i<DIAG_STAGE_COUNT;i++) {
        double d=stageElapsed((DiagStage)i,now);
        stageSum[i]+=d;if (d>stageMax[i]) stageMax[i]=d;
    }
    stageFrames++;
    for (int i=0;i<DIAG_SUB_COUNT;i++) {subSum[i]+=subFrame[i];if (subFrame[i]>subMax[i]) subMax[i]=subFrame[i];subFrame[i]=0;}
    const double perfTrisThis=frTris,perfDrawsThis=frDraws,perfBindsThis=frBinds;
    perfFrames++;perfDraws+=frDraws;perfTris+=frTris;perfBinds+=frBinds;
    if (frDraws>perfDrawsMax) perfDrawsMax=frDraws;
    if (frTris>perfTrisMax) perfTrisMax=frTris;
    frDraws=frTris=frBinds=0;
    /* Vblanks from this frame's opening to the one before; without that count, the frame time at 59.83 Hz. */
    {
        int b=paceVblanks?(int)(paceVblanks>5u?5u:paceVblanks):(int)(total/16.71+0.5);
        paceVblanks=0;
        b=b<1?1:b>5?5:b;
        vbl[b]++;
        if (lab.on) lab.vbl[b]++;
    }
    if (lab.on) {
        if (lab.n<LAB_MAX_FRAMES) lab.ms[lab.n]=(float)total;
        lab.n++;if (lab.n>LAB_MAX_FRAMES) lab.n=LAB_MAX_FRAMES;
        lab.cmd+=stageElapsed(DIAG_STAGE_DRAW,now);
        lab.tris+=perfTrisThis;lab.draws+=perfDrawsThis;lab.binds+=perfBindsThis;
        if (perfTrisThis>lab.trisMax) lab.trisMax=perfTrisThis;
        if (perfDrawsThis>lab.drawsMax) lab.drawsMax=perfDrawsThis;
        if (priorSample) {lab.gpuN++;lab.draw+=drawGpu;if (drawGpu>lab.drawMax) lab.drawMax=drawGpu;lab.proc+=procGpu;}
    }
    if (priorSample) {perfSampleFrames++;gpuDrawSum+=drawGpu;if (drawGpu>gpuDrawMax) gpuDrawMax=drawGpu;gpuProcSum+=procGpu;if (procGpu>gpuProcMax) gpuProcMax=procGpu;}
    if (!(totalFrames&15)) {unsigned long lin=(unsigned long)(linearSpaceFree()/1024);if (lin<linMin) linMin=lin;if (lin<linMinWindow) linMinWindow=lin;} /* every 16th frame */
    /* The next heartbeat or shutdown flushes the row. Avoid a forced SD write here. */
    if (total>50.0 && hitches++<20) {
        const double prep=stageElapsed(DIAG_STAGE_PREP,now),wait=stageElapsed(DIAG_STAGE_BEGIN_WAIT,now);
        const double commands=stageElapsed(DIAG_STAGE_DRAW,now),submit=stageElapsed(DIAG_STAGE_SUBMIT,now);
        logWithFlush(LOG_BUFFERED,"FRAME HITCH frame=%u total=%.1f ms input=%.1f sim=%.1f draw=%.1f present=%.1f gpu_draw=%.1f"
            " prep=%.1f beginwait=%.1f commands=%.1f submit=%.1f queuesample=%d services=%.1f",frame,total,
            stageElapsed(DIAG_STAGE_INPUT,now),stageElapsed(DIAG_STAGE_SIM,now),prep+wait+commands,
            submit+stageElapsed(DIAG_STAGE_PRESENT,now),drawGpu,prep,wait,commands,submit,priorSample,
            stageElapsed(DIAG_STAGE_SERVICES,now));
    }
    for (int i=0;i<=DIAG_STAGE_COUNT;i++) stageTick[i]=0;
    if (ms(now-lastHeartbeatTick)>=HEARTBEAT_MS) {
        lastHeartbeatTick=now;
        statsLine("heartbeat",LOG_BUFFERED);
        memoryLine("heartbeat");
        perfLine();
        for (int i=0;i<DIAG_STAGE_COUNT;i++) {stageSum[i]=0;stageMax[i]=0;}
        stageFrames=0;physSum=physMax=0;physCount=0;
    }
    diagPollReports();
}
const char *diagOverlay(void)
{
    snprintf(overlay,sizeof overlay,"%.0f/%.0f ms in%.1f sim%.1f dr%.1f gpu%.1f lin%luK",lastFrameMs,lastFrameMs,
        stageAverage(DIAG_STAGE_INPUT),stageAverage(DIAG_STAGE_SIM),
        stageAverage(DIAG_STAGE_PREP)+stageAverage(DIAG_STAGE_BEGIN_WAIT)+stageAverage(DIAG_STAGE_DRAW),
        lastDrawGpu,(unsigned long)(linearSpaceFree()/1024));
    return overlay;
}
void diagReport(const char *reason)
{
    static unsigned counter;
    if (!reportThread || __atomic_load_n(&reportState,__ATOMIC_ACQUIRE)!=REPORT_EMPTY) return;
    ManualReport *report=&manualReport;
    report->slot=counter++%5;
    snprintf(report->reason,sizeof report->reason,"%s",reason);
    report->phase=diagCurrentPhase();
    report->frames=totalFrames;
    report->beginFailures=frameBeginFailures;
    report->failedWaitMs=failedBeginWaitMs;
    report->queueSample=lastQueueSample;
    report->elapsedMs=sinceStart();
    report->hitches=hitches;
    report->sampleCount=sampleFill;
    memcpy(report->samples,sample,sampleFill*sizeof(float));
    for (int i=0;i<DIAG_STAGE_COUNT;i++) report->stageAvg[i]=stageAverage((DiagStage)i);
    report->drawGpu=lastDrawGpu;
    report->procGpu=lastProcGpu;
    report->cmdPeak=peakCmd;
    diagPhysicsTotals(&report->physicsTicks,&report->physicsAvg,&report->physicsMax);
    diagAppFree(report->appFree,true);
    report->linearFreeKiB=(unsigned long)(linearSpaceFree()/1024);
    report->heapUsedKiB=mallinfo().uordblks/1024;
    /* The main thread owns the log ring. The watchdog can take a read-only copy. */
    report->tailCount=copyRing(report->tail);
    __atomic_store_n(&reportState,REPORT_QUEUED,__ATOMIC_RELEASE);
    LightEvent_Signal(&reportWake);
}
static bool writeManualReport(ManualReport *report)
{
    char name[32];snprintf(name,sizeof name,"msr-report-%u.txt",report->slot);
    FILE *f=openDiagnosticFile(name,"wb");if (!f) return false;
    float p50,p95,p99,mx;sampleStats(report->samples,report->sampleCount,&p50,&p95,&p99,&mx);
    fprintf(f,"MSR 3DS diagnostic report (%s)\nbuild: %s\nnew3ds=%d speedup=%d boost_ratio=%.2f\nphase=%s frames=%u elapsed_ms=%.1f\n",
        report->reason,build_,new3ds,speedup,boostRatio,report->phase,report->frames,report->elapsedMs);
    fprintf(f,"frame ms p50=%.2f p95=%.2f p99=%.2f max=%.2f hitches>50ms=%u (last %u samples)\n",p50,p95,p99,mx,report->hitches,report->sampleCount);
    fprintf(f,"stages avg ms: input=%.2f sim=%.2f draw=%.2f present=%.2f; gpu draw=%.2f proc=%.2f cmdbuf peak=%.0f%%\n",
        report->stageAvg[DIAG_STAGE_INPUT],report->stageAvg[DIAG_STAGE_SIM],
        report->stageAvg[DIAG_STAGE_PREP]+report->stageAvg[DIAG_STAGE_BEGIN_WAIT]+report->stageAvg[DIAG_STAGE_DRAW],
        report->stageAvg[DIAG_STAGE_SUBMIT]+report->stageAvg[DIAG_STAGE_PRESENT],report->drawGpu,report->procGpu,report->cmdPeak*100);
    fprintf(f,"frame work avg ms: prep=%.2f beginwait=%.2f commands=%.2f submit=%.2f services=%.2f; refused begins=%u wait_ms=%.2f queuesample=%d\n",
        report->stageAvg[DIAG_STAGE_PREP],report->stageAvg[DIAG_STAGE_BEGIN_WAIT],report->stageAvg[DIAG_STAGE_DRAW],
        report->stageAvg[DIAG_STAGE_SUBMIT],report->stageAvg[DIAG_STAGE_SERVICES],report->beginFailures,report->failedWaitMs,report->queueSample);
    fprintf(f,"physics: ticks=%llu avg=%.4f ms max=%.4f ms (vehicleSimTick, whole run)\n",report->physicsTicks,report->physicsAvg,report->physicsMax);
    fprintf(f,"memory: app_free=%s linear_free=%lu KiB heap_used=%d KiB\nlast log lines:\n",report->appFree,report->linearFreeKiB,report->heapUsedKiB);
    for (unsigned i=0;i<report->tailCount;i++) fprintf(f,"  %s\n",report->tail[i]);
    fputs("\nSend this file with msr.log, msr.previous.log and any msr-crash.txt / msr-stall.txt from the same folder.\n",f);
    bool ok=fflush(f)==0 && !ferror(f);
    if (fclose(f)!=0) ok=false;
    return ok;
}
static void reportWriter(void *arg)
{
    (void)arg;
    for (;;) {
        LightEvent_Wait(&reportWake);
        /* Observe shutdown before the queue so a request published before it is still drained. */
        bool stopping=__atomic_load_n(&reportStopping,__ATOMIC_ACQUIRE)!=0;
        if (__atomic_load_n(&reportState,__ATOMIC_ACQUIRE)==REPORT_QUEUED) {
            u64 started=svcGetSystemTick();
            manualReport.saved=writeManualReport(&manualReport);
            manualReport.writeMs=ms(svcGetSystemTick()-started);
            __atomic_store_n(&reportState,REPORT_FINISHED,__ATOMIC_RELEASE);
        }
        if (stopping) return;
    }
}
static bool writeStallReport(const StallNotice *notice)
{
    static char tail[RING_LINES][RING_WIDTH]; /* watchdog-owned storage, off its stack */
    unsigned count=0;
    bool haveTail=LightLock_TryLock(&lock)==0;
    if (haveTail) {
        count=copyRing(tail);
        LightLock_Unlock(&lock);
    }

    FILE *f=openDiagnosticFile("msr-stall.txt","wb");
    if (!f) return false;
    bool ok=fprintf(f,"MSR 3DS stall report\nbuild: %s\nmain loop did not advance for %u s after %lu frames\n"
                      "phase: %s\nprogress_sequence: %lu\nsession: %lu\ndetected_ms: %.1f\nthreshold_s: %u\nlast log lines:\n",
                      build_,notice->seconds,(unsigned long)notice->frame,notice->phase,(unsigned long)notice->sequence,
                      (unsigned long)notice->session,ms(notice->detectedTick-startTick),notice->limit)>=0;
    if (!haveTail && fputs("  (unavailable: log writer was busy)\n",f)==EOF) ok=false;
    for (unsigned i=0;i<count;i++) if (fprintf(f,"  %s\n",tail[i])<0) ok=false;
    if (fflush(f)!=0) ok=false;
    if (fclose(f)!=0) ok=false;
    return ok;
}
static void watchdog(void *arg)
{
    (void)arg;
    u32 last=__atomic_load_n(&progressSequence,__ATOMIC_ACQUIRE);
    u64 lastProgress=svcGetSystemTick();
    bool reported=false,wasLoading=true;
    while (LightEvent_WaitTimeout(&watchdogStop,1000000000LL)) {
        bool paused=__atomic_load_n(&watchdogPaused,__ATOMIC_ACQUIRE)!=0;
        u32 now=__atomic_load_n(&progressSequence,__ATOMIC_ACQUIRE);
        u64 tick=svcGetSystemTick();
        const char *phase=diagCurrentPhase();
        bool loading=!strncmp(phase,"load",4)||!strncmp(phase,"boot",4);
        if (paused || now!=last || loading!=wasLoading) {
            last=now;lastProgress=tick;wasLoading=loading;reported=false;
            continue;
        }
        unsigned limit=loading?180u:__atomic_load_n(&stallLimitSeconds,__ATOMIC_RELAXED);
        u64 stalled=tick-lastProgress;
        if (reported || stalled<(u64)limit*SYSCLOCK_ARM11) continue;
        StallNotice notice={.phase=phase,.sequence=now,
                            .session=__atomic_load_n(&progressSession,__ATOMIC_RELAXED),.frame=completedFrame(),
                            .limit=limit};
        notice.detectedTick=svcGetSystemTick();
        notice.seconds=(unsigned)((notice.detectedTick-lastProgress)/SYSCLOCK_ARM11);
        /* Keep the sampled frame and phase with their detection time. */
        if (diagCurrentPhase()!=notice.phase || completedFrame()!=notice.frame ||
            __atomic_load_n(&progressSession,__ATOMIC_RELAXED)!=notice.session ||
            __atomic_load_n(&progressSequence,__ATOMIC_ACQUIRE)!=now ||
            __atomic_load_n(&watchdogPaused,__ATOMIC_ACQUIRE)) continue;
        reported=true;
        notice.saved=writeStallReport(&notice);
        /* The file can retain a later stall while the main thread still owns the first notice. */
        if (!__atomic_load_n(&stallPending,__ATOMIC_ACQUIRE)) {
            pendingStall=notice;
            __atomic_store_n(&stallPending,1,__ATOMIC_RELEASE);
        }
    }
}
static DiagFault readTestFault(void)
{
    FILE *f=openDiagnosticFile("diag_test.txt","rb");
    if (!f) return FAULT_NONE;

    char command[16];
    size_t length=fread(command,1,sizeof command,f);
    bool ok=!ferror(f);
    if (fclose(f)!=0) ok=false;
    if (ok && length<sizeof command) {
        if (length && command[length-1]=='\n') length--;
        if (length && command[length-1]=='\r') length--;
        for (unsigned i=FAULT_NULLWRITE;i<sizeof faultNames/sizeof faultNames[0];i++) {
            if (strlen(faultNames[i])==length && memcmp(command,faultNames[i],length)==0) return (DiagFault)i;
        }
    }
    logUrgent("DIAG TEST FILE ignored: expected one supported fault command");
    return FAULT_NONE;
}
void diagInit(const char *root,const char *buildId)
{
    snprintf(root_,sizeof root_,"%s",root);snprintf(build_,sizeof build_,"%s",buildId);
    LightLock_Init(&lock);startTick=lastFlushTick=lastHeartbeatTick=svcGetSystemTick();
    char running[PATH_WIDTH];makePath(running,"msr.running");
    bool unclean=access(running,F_OK)==0;
    bool rotated=rotateLog();
    logFile=openDiagnosticFile("msr.log",rotated?"wb":"ab");
    if (logFile) setvbuf(logFile,NULL,_IOFBF,8192);
    bool markedRunning=writeText("msr.running","wb","running\n");
    logIncomplete=!logFile || !markedRunning;
    logUrgent("MSR 3DS build %s",build_);
    if (!rotated) logUrgent("LOG rotation failed; appending to msr.log");
    if (unclean) logUrgent("PREVIOUS RUN ENDED UNCLEANLY (msr.running existed): check msr.previous.log, msr-crash.txt, msr-stall.txt");
    bool n3=false;APT_CheckNew3DS(&n3);new3ds=n3;
    double before=spinRate();
    if (new3ds) {osSetSpeedupEnable(true);speedup=true;}
    double after=spinRate();boostRatio=before>0?after/before:0;
    logUrgent("CPU new3ds=%d speedup_requested=%d spin_before=%.0f spin_after=%.0f boost_ratio=%.2f%s",new3ds,speedup,before,after,boostRatio,
        (new3ds && boostRatio<1.5)?" WARNING: 804 MHz mode not confirmed (ratio near 1)":"");
    u32 ver=osGetFirmVersion();logUrgent("SYSTEM firmware=%lu.%lu.%lu kernel=%lu.%lu.%lu app_mem_total=%lu KiB",(unsigned long)GET_VERSION_MAJOR(osGetKernelVersion()),(unsigned long)GET_VERSION_MINOR(osGetKernelVersion()),(unsigned long)GET_VERSION_REVISION(osGetKernelVersion()),
        (unsigned long)GET_VERSION_MAJOR(ver),(unsigned long)GET_VERSION_MINOR(ver),(unsigned long)GET_VERSION_REVISION(ver),(unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION)/1024));
    memoryLine("boot");
    logUrgent("MEM boot: libctru heap=%lu KiB linear_heap=%lu KiB",(unsigned long)(envGetHeapSize()/1024),(unsigned long)(envGetLinearHeapSize()/1024));
    testFault=readTestFault();
    if (testFault!=FAULT_NONE) logUrgent("DIAG TEST FILE PRESENT: a controlled fault will be triggered at frame 120");
    threadOnException(onException,handlerStack+sizeof handlerStack,WRITE_DATA_TO_HANDLER_STACK);
    LightEvent_Init(&watchdogStop,RESET_STICKY);
    watchdogThread=threadCreate(watchdog,NULL,16384,0x3f,-2,false);
    diagLog("WATCHDOG startup=%s",watchdogThread?"created":"unavailable");
    LightEvent_Init(&reportWake,RESET_ONESHOT);
    reportThread=threadCreate(reportWriter,NULL,16384,0x3f,-2,false);
    if (!reportThread) diagLog("REPORT unavailable: could not start the report writer");
    diagPhase("boot");
}
void diagSdBench(void)
{
    char flag[PATH_WIDTH];makePath(flag,"sd_bench.txt");
    FILE *f=fopen(flag,"rb");if (!f) return;
    char rel[48];size_t n=fread(rel,1,sizeof rel-1,f);fclose(f);rel[n]=0;
    while (n && (rel[n-1]=='\n' || rel[n-1]=='\r' || rel[n-1]==' ')) rel[--n]=0;
    /* One-shot: rename the flag first so a crash or hang here cannot repeat on every boot. */
    char done[PATH_WIDTH];makePath(done,"sd_bench.done");remove(done);
    if (rename(flag,done)!=0) {logUrgent("SDBENCH: could not rename sd_bench.txt; skipped");return;}
    if (!n) return;
    char path[PATH_WIDTH];makePath(path,rel);
    static const unsigned sizes[]={4096,32768,262144,1048576};
    const long region=4L*1048576;               /* bytes read per request size */
    unsigned char *buf=malloc(1048576);if (!buf) {logUrgent("SDBENCH: no memory");return;}
    struct stat st;
    if (stat(path,&st)!=0 || st.st_size<(off_t)(4*region)) {
        logUrgent("SDBENCH file=%s too small or missing (need >= %ld MiB)",rel,(long)(4*region/1048576));free(buf);return;
    }
    /* open/close latency */
    u64 t0=svcGetSystemTick();unsigned opened=0;
    for (int i=0;i<20;i++) {int fd=open(path,O_RDONLY);if (fd>=0) {opened++;close(fd);}}
    logUrgent("SDBENCH file=%s open+close x%u = %.2f ms each",rel,opened,opened?ms(svcGetSystemTick()-t0)/opened:0.0);
    for (unsigned s=0;s<sizeof sizes/sizeof sizes[0];s++) {
        int fd=open(path,O_RDONLY);if (fd<0) break;       /* raw read(): the request size reaches the filesystem unchanged */
        if (lseek(fd,(off_t)s*region,SEEK_SET)<0) {close(fd);break;} /* different region per size so a card cache cannot help */
        u64 start=svcGetSystemTick();long total=0;unsigned calls=0;
        while (total<region) {ssize_t r=read(fd,buf,sizes[s]);if (r<=0) break;total+=r;calls++;}
        double dt=ms(svcGetSystemTick()-start);close(fd);
        logUrgent("SDBENCH read request=%u B: %u calls, %ld KiB in %.1f ms = %.2f MiB/s, %.2f ms/call",sizes[s],calls,total/1024,dt,dt>0?(total/1048576.0)/(dt/1000.0):0.0,calls?dt/calls:0.0);
    }
    free(buf);
}
void diagTestHook(unsigned frame)
{
    DiagFault fault=testFault;
    if (frame<120 || fault==FAULT_NONE) return;
    testFault=FAULT_NONE;
    logUrgent("DIAG TEST: triggering '%s'",faultNames[fault]);
    switch (fault) {
    case FAULT_NULLWRITE: {
        /* Faults on hardware. Azahar logs and continues. */
        volatile u32 *volatile p=(volatile u32*)(uintptr_t)(frame-frame+8);
        *p=1;
        break;
    }
    case FAULT_CRASH:
        __asm__ volatile(".word 0xe7f000f0"); /* Permanently undefined ARM instruction. */
        break;
    case FAULT_ASSERT:
        DIAG_ASSERT(frame==0);
        break;
    case FAULT_STALL:
        __atomic_store_n(&stallLimitSeconds,3,__ATOMIC_RELAXED);
        svcSleepThread(8000000000LL);
        break;
    case FAULT_NONE:
        break;
    }
}
static DiagShutdownResult shutdownFailure(DiagShutdownResult result,const char *message)
{
    svcOutputDebugString(message,(int)strlen(message));
    return result;
}

DiagShutdownResult diagShutdown(bool clean)
{
    if (reportThread) {
        __atomic_store_n(&reportStopping,1,__ATOMIC_RELEASE);
        LightEvent_Signal(&reportWake);
    }
    if (watchdogThread) {
        LightEvent_Signal(&watchdogStop);
        /* A report may still be writing to SD. Keep the unclean marker on timeout. */
        if (threadJoin(watchdogThread,DIAG_JOIN_NS)!=0)
            return shutdownFailure(DIAG_SHUTDOWN_WORKER_BUSY,"MSR shutdown: watchdog join failed");
        threadFree(watchdogThread);
        watchdogThread=NULL;
    }
    if (!diagEndRaceLog()) return DIAG_SHUTDOWN_WORKER_BUSY;
    if (reportThread) {
        if (threadJoin(reportThread,DIAG_JOIN_NS)!=0)
            return shutdownFailure(DIAG_SHUTDOWN_WORKER_BUSY,"MSR shutdown: report writer join failed");
        threadFree(reportThread);
        reportThread=NULL;
    }
    diagPollReports();
    clean=clean && diagLogComplete();
    statsLine(clean?"final":"final-abnormal",LOG_IMMEDIATE);memoryLine("exit");
    clean=clean && diagLogComplete();
    unsigned long long ticks;
    double avgMs,maxMs;
    diagPhysicsTotals(&ticks,&avgMs,&maxMs);
    logUrgent("SUMMARY reason=%s frames=%u elapsed_ms=%.0f hitches=%u cmdbuf_peak=%.0f%% physics_ticks=%llu physics_avg_ms=%.4f physics_max_ms=%.4f",clean?"clean":"abnormal",totalFrames,sinceStart(),hitches,peakCmd*100,
        ticks,avgMs,maxMs);
    if (logFile) {
        if (fclose(logFile)!=0) {
            logWriteFailed=true;
            logFile=NULL;
            return shutdownFailure(DIAG_SHUTDOWN_INCOMPLETE,"MSR shutdown: diagnostic log close failed");
        }
        logFile=NULL;
    }
    if (!diagLogComplete())
        return shutdownFailure(DIAG_SHUTDOWN_INCOMPLETE,"MSR shutdown: final diagnostic log incomplete");
    if (clean) {
        char running[PATH_WIDTH];
        makePath(running,"msr.running");
        if (remove(running)!=0)
            return shutdownFailure(DIAG_SHUTDOWN_INCOMPLETE,"MSR shutdown: could not remove running marker");
    }
    return DIAG_SHUTDOWN_OK;
}
