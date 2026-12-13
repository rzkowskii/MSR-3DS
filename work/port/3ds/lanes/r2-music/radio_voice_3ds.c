/* r2-music: RadioVoiceOps on the 3DS audio player (needs the two-voice prefetch backend).  Host builds compile this to nothing.
 * Usage (wiring left to the integrator, see README):
 *     static RadioAudio g_radio;
 *     radio_audio_init(&g_radio, radio_voice_3ds_ops(), (uint32_t)svcGetSystemTick(), radio_clock_3ds, NULL);
 *     per frame: audioPlayerUpdate(); radio_audio_frame(&g_radio);
 *     settings:  radio_audio_set_enabled(&g_radio, music_on);   (default stays 0 = silent)
 * Still behind the audio player's three mute locks: master 0 unless AUDIO_ALLOW_SOUND, not a test run, and audio.cfg enabled. */
#include "radio_audio.h"

#ifdef __3DS__
#include "audio_player.h"
#include <time.h>

static int v_open(void *u, int v, const char *rel)
{
    const char *root = u ? u : "sdmc:/3ds/msr3ds/radio/";
    return audioPlayerMusicVoiceOpenAt(v, root, rel);
}
static void v_close(void *u, int v) { (void)u; audioPlayerMusicVoiceStop(v); }
static int v_busy(void *u, int v) { (void)u; return audioPlayerMusicVoiceBusy(v); }
static uint32_t v_frames(void *u, int v) { (void)u; return audioPlayerMusicVoiceFrames(v); }
static uint32_t v_rate(void *u, int v) { (void)u; return audioPlayerMusicVoiceRate(v); }
static void v_gain(void *u, int v, float g) { (void)u; audioPlayerMusicVoiceGain(v, g); }
static void v_pause(void *u, int v, int on) { (void)u; audioPlayerMusicVoicePause(v, on); }

const RadioVoiceOps *radio_voice_3ds_ops(void)
{
    static const RadioVoiceOps ops = {0, v_open, v_close, v_busy, v_frames, v_rate, v_gain, v_pause};
    return &ops;
}

/* wall clock: the retail radio seeds its slot picker from the Dreamcast RTC minute and second */
int radio_clock_3ds(void *u, int *minute, int *second)
{
    time_t t = time(NULL);
    struct tm tmv;
    (void)u;
    if (!localtime_r(&t, &tmv)) { *minute = 0; *second = 0; return -1; }
    *minute = tmv.tm_min; *second = tmv.tm_sec;
    return 0;
}
#else
typedef int radio_voice_3ds_host_stub;
#endif
