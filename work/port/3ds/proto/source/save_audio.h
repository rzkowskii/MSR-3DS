/* D32 / E50. Called between synchronous save steps, on the game thread.
 * A scope may have the SD archive and file open. Only touch clocks, memory
 * and the already-open DSP queues here. Report after the scope has closed. */
#ifndef MSR_SAVE_AUDIO_H
#define MSR_SAVE_AUDIO_H

#include <3ds.h>
#include "audio_player.h"
#include "saves_store.h"

#define SAVE_AUDIO_STEPS 48
typedef struct {
    u64 start, last, refill;
    unsigned count, calls;
    struct { const char *name; u64 ticks; } step[SAVE_AUDIO_STEPS];
    void (*previous)(void *, const char *);
    void *user;
} SaveAudio;

static inline void saveAudioStep(void *user, const char *name)
{
    SaveAudio *s = user;
    u64 now = svcGetSystemTick();
    if (s->count < SAVE_AUDIO_STEPS) {
        s->step[s->count].name = name;
        s->step[s->count++].ticks = now - s->last;
    }
    audioPlayerRefillMusic();
    s->calls++;
    s->last = svcGetSystemTick();
    s->refill += s->last - now;
    if (s->previous) s->previous(s->user, name);
}

static inline void saveAudioBegin(SaveAudio *s, SavesFs *fs)
{
    s->previous = fs->step;
    s->user = fs->stepUser;
    fs->step = saveAudioStep;
    fs->stepUser = s;
    s->count = s->calls = 0;
    s->refill = 0;
    s->start = s->last = svcGetSystemTick();
}

static inline void saveAudioEnd(const SaveAudio *s, SavesFs *fs)
{
    fs->step = s->previous;
    fs->stepUser = s->user;
}
#endif
