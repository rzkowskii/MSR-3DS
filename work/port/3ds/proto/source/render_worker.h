#ifndef MSR_RENDER_WORKER_H
#define MSR_RENDER_WORKER_H
/* One worker thread for the renderer's CPU work (queue P10). On a New 3DS it runs on core 2, so that a job overlaps the
 * main thread's own work and its wait for the GPU. Where that core cannot be had, a job runs on the calling thread at
 * the call that gives it, with the same result.
 *
 * Ownership. One thread, the main one, gives jobs and waits for them; jobs run one at a time in the order given. From
 * renderWorkerRun until renderWorkerWait of its ticket returns, what the job writes belongs to the job: the main thread
 * neither reads nor writes it, and changes nothing the job reads. The two calls order memory in both directions.
 * A job writes ordinary (heap or static) memory only, never memory the GPU reads (the main thread copies and flushes
 * that, so no cache line the GPU needs is written by another core), and makes no GPU, citro3d state, log, allocation,
 * file or clock call. */
#include <stdbool.h>

typedef void (*RenderJob)(void *arg);

/* Starts the thread. False: there is no second core to use, and jobs will run on the calling thread. */
bool renderWorkerStart(void);
/* Finishes every job given and ends the thread. Safe without a thread. */
void renderWorkerStop(void);
/* The ticket to wait for. */
unsigned renderWorkerRun(RenderJob job,void *arg);
/* Returns when the job of this ticket, and every job before it, has finished. Ticket 0: nothing to wait for. */
void renderWorkerWait(unsigned ticket);
/* Jobs given since renderWorkerStart, for the log; 0 after renderWorkerStop. */
unsigned renderWorkerJobs(void);

#endif
