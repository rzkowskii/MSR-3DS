#include "radio_audio.h"
#include <math.h>
#include <stdio.h>

float radio_audio_gain(int32_t cb)
{
    if (cb <= -960) return 0.0f;
    if (cb >= 0) return 1.0f;
    return (float)pow(10.0, (double)cb / 200.0);
}

int radio_audio_path(char *out, unsigned n, int part, int id)
{
    static const char *const nm[4] = {"london", "sanfran", "tokyo", "voice"};
    if (part < 0 || part > 3 || id < 0 || id > 999) return -1;
    return snprintf(out, n, "audio/music/%s_%02d.msa", nm[part], id) < (int)n ? 0 : -1;
}

static RadioAudio *self(void *u) { return (RadioAudio *)u; }
static int e_snd(void *u) { return self(u)->snd; }
static uint32_t e_rand(void *u) { RadioAudio *a = self(u); a->lcg = a->lcg * 0x41c64e6du + 0x3039u; return (a->lcg >> 16) & 0x7fff; }
static void e_clock(void *u, int *m, int *s)
{
    RadioAudio *a = self(u);
    *m = 0; *s = 0;
    if (a->clock_fn) (void)a->clock_fn(a->clock_user, m, s);
}
/* retail status: 0 idle, 5 finished, 1..4 starting/playing.  The runner only distinguishes "idle or finished" from busy. */
static uint32_t cur_secs(RadioAudio *a) { return (uint32_t)radio_gtab_secs(a->rad.cur); }
/* A clip that cannot be played counts as already played to its end (duration from the game table); 8 in a row switch the radio off. */
static void clip_failed(RadioAudio *a, int ch)
{
    a->log_open_fail++;
    a->active[ch] = 1;
    a->fail_frames[ch] = (cur_secs(a) ? cur_secs(a) : 1) * 44100u;
    if (++a->fail_run >= 8) { a->gave_up = 1; a->snd = 6; a->rad.on = 0; }
}
/* Backends that open on a reader thread accept every start: a clip that failed there goes idle without playing a frame.
 * Checked wherever the runner looks at a voice (status and position), so a bad clip is treated like a failed open. */
static int idle_unplayed(RadioAudio *a, int ch)
{
    if (a->active[ch] && !a->fail_frames[ch] && !a->ops.busy(a->ops.user, ch) && a->ops.frames(a->ops.user, ch) == 0) {
        clip_failed(a, ch);
        return 1;
    }
    return 0;
}
static int e_status(void *u, int ch)
{
    RadioAudio *a = self(u);
    if (a->ops.busy(a->ops.user, ch)) return 3;
    idle_unplayed(a, ch);
    return a->active[ch] ? 5 : 0;
}
static void e_pos(void *u, int ch, int32_t *s, int32_t *rate)
{
    RadioAudio *a = self(u);
    idle_unplayed(a, ch);
    *s = (int32_t)a->ops.frames(a->ops.user, ch);
    *rate = (int32_t)a->ops.rate(a->ops.user, ch);
    if (a->fail_frames[ch]) { *s = (int32_t)a->fail_frames[ch]; *rate = 44100; }
    else if (*s > 0) a->fail_run = 0;     /* a clip really played: the failure streak is over */
    if (*rate == 0) *rate = 1;
}
static void e_start(void *u, int ch, int part, int id)
{
    RadioAudio *a = self(u);
    char p[64];
    a->ops.close(a->ops.user, ch);
    a->active[ch] = 0; a->fail_frames[ch] = 0;
    a->log_opens++;
    if (radio_audio_path(p, sizeof p, part, id) == 0 && a->ops.open(a->ops.user, ch, p) == 0) {
        a->active[ch] = 1;
        if (a->firstPart < 0) {
            a->firstPart = part;
            a->firstClip = id;
        }
        a->lastPart[ch] = part;
        a->lastClip[ch] = id;
    }
    else clip_failed(a, ch);        /* a missing clip counts as already played to its end: the runner moves on */
}
static void e_stop(void *u, int ch) { RadioAudio *a = self(u); a->ops.close(a->ops.user, ch); a->active[ch] = 0; a->fail_frames[ch] = 0; }
static void e_vol(void *u, int ch, int32_t v) { RadioAudio *a = self(u); a->ops.gain(a->ops.user, ch, radio_audio_gain(v)); }
static void e_pause(void *u, int ch, int on) { RadioAudio *a = self(u); a->ops.pause(a->ops.user, ch, on); }
static void e_setsnd(void *u, int v) { self(u)->snd = v; }

void radio_audio_init(RadioAudio *ra, const RadioVoiceOps *ops, uint32_t seed,
                      int (*clock_fn)(void *u, int *minute, int *second), void *clock_user)
{
    ra->ops = *ops; ra->lcg = seed; ra->snd = 6; ra->clock_fn = clock_fn; ra->clock_user = clock_user;
    ra->opened[0] = ra->opened[1] = ra->failed[0] = ra->failed[1] = 0; ra->active[0] = ra->active[1] = 0;
    ra->log_opens = ra->log_open_fail = 0; ra->fail_frames[0] = ra->fail_frames[1] = 0; ra->fail_run = ra->gave_up = 0;
    ra->firstPart = ra->firstClip = -1;
    ra->lastPart[0] = ra->lastPart[1] = ra->lastClip[0] = ra->lastClip[1] = -1;
    ra->env.user = ra; ra->env.snd_state = e_snd; ra->env.rand15 = e_rand; ra->env.clock_ms = e_clock; ra->env.status = e_status;
    ra->env.pos = e_pos; ra->env.start = e_start; ra->env.stop = e_stop; ra->env.setvol = e_vol; ra->env.pause = e_pause;
    ra->env.set_snd_state = e_setsnd;
    radio_init(&ra->rad, &ra->env);
    radio_build(&ra->rad, &ra->env);
    ra->rad.on = 0;                      /* music off by default */
}

void radio_audio_set_enabled(RadioAudio *ra, int on)
{
    ra->rad.on = on ? 1 : 0;
    ra->snd = on ? 3 : 6;
    if (on) { ra->fail_run = 0; ra->gave_up = 0; }
    if (!on) radio_update(&ra->rad, &ra->env);   /* snd != 3: stops both voices and clears 'active' */
}

void radio_audio_select(RadioAudio *ra, int city, int stn)
{
    radio_set_city(&ra->rad, (unsigned)city);
    radio_set_station(&ra->rad, (unsigned)stn);
}

void radio_audio_frame(RadioAudio *ra) { radio_tick(&ra->rad, &ra->env); }
