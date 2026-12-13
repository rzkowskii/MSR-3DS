/* render_worker.c: see render_worker.h. */
#ifdef __3DS__
#include "render_worker.h"
#include <3ds.h>

#define WORKER_CORE 2
#define WORKER_STACK 32768u   /* qsort of the transparent triangles runs on it */
#define WORKER_JOBS 8u        /* the renderer has at most two outstanding */

static Thread worker;
static LightEvent wake, finished;
static struct { RenderJob run; void *arg; } jobs[WORKER_JOBS];
/* given: written by the main thread. completed: written by the worker (by the main thread without one). Both only count
 * up, across starts, so a ticket kept from an earlier race is already done. */
static u32 given, completed, stopping, startedAt;
#ifdef __arm__
static u32 mainFpscr;   /* the jobs compute as the main thread would: same rounding and flush-to-zero mode */
#endif

static void workerMain(void *unused)
{
	(void)unused;
#ifdef __arm__
	__builtin_arm_set_fpscr(mainFpscr);
#endif
	u32 next=startedAt;
	for (;;) {
		LightEvent_Wait(&wake);
		while (next!=__atomic_load_n(&given,__ATOMIC_ACQUIRE)) {
			jobs[next%WORKER_JOBS].run(jobs[next%WORKER_JOBS].arg);
			__atomic_store_n(&completed,++next,__ATOMIC_RELEASE);
			LightEvent_Signal(&finished);
		}
		if (__atomic_load_n(&stopping,__ATOMIC_ACQUIRE)) return;
	}
}

bool renderWorkerStart(void)
{
	renderWorkerStop();
	startedAt=given;
	stopping=0;
	bool newModel=false;
	if (R_FAILED(APT_CheckNew3DS(&newModel)) || !newModel) return false;
	/* One step above the main thread: the music reader shares this core at the main thread's priority, and threads of
	 * one priority do not time-slice, so an equal worker could wait out a decode. */
	s32 priority=0x30;
	if (R_FAILED(svcGetThreadPriority(&priority,CUR_THREAD_HANDLE)) || priority<0x19 || priority>0x3f) priority=0x30;
	LightEvent_Init(&wake,RESET_ONESHOT);
	LightEvent_Init(&finished,RESET_ONESHOT);
#ifdef __arm__
	mainFpscr=__builtin_arm_get_fpscr();
#endif
	worker=threadCreate(workerMain,NULL,WORKER_STACK,priority-1,WORKER_CORE,false);
	return worker!=NULL;
}

void renderWorkerStop(void)
{
	if (worker) {
		__atomic_store_n(&stopping,1u,__ATOMIC_RELEASE);
		LightEvent_Signal(&wake);
		threadJoin(worker,U64_MAX);
		threadFree(worker);
		worker=NULL;
	}
	startedAt=given;
}

unsigned renderWorkerRun(RenderJob job,void *arg)
{
	const u32 ticket=given+1u;
	if (!worker) {
		job(arg);
		given=completed=ticket;
		return ticket;
	}
	renderWorkerWait(ticket-WORKER_JOBS);   /* its slot is free */
	jobs[given%WORKER_JOBS].run=job;
	jobs[given%WORKER_JOBS].arg=arg;
	__atomic_store_n(&given,ticket,__ATOMIC_RELEASE);
	LightEvent_Signal(&wake);
	return ticket;
}

void renderWorkerWait(unsigned ticket)
{
	/* A signal between the test and the wait is kept by the one-shot event, so none is lost. */
	while (worker && (s32)(__atomic_load_n(&completed,__ATOMIC_ACQUIRE)-ticket)<0) LightEvent_Wait(&finished);
}

unsigned renderWorkerJobs(void)
{
	return given-startedAt;
}
#endif
