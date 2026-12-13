#ifndef MSR_MUSIC_FADE_H
#define MSR_MUSIC_FADE_H
/* Retail music level and music fades (qa/evidence/E3-music-fade-radio.md). Portable C: no 3DS headers.
 *
 * The retail music volume is an index 0..255. The player's MASTER CD setting S (percent, default 70) gives M =
 * trunc(S*255/100) (E3-3, E3-12); an index sounds with amplitude ((v+1)/256)^2 (E3-3). The port's setting is 0..10 steps of
 * 10 percent.
 *
 * A fade moves a value f between 1 and 0 in steps of 0.05 and writes trunc(S*f*255/100) once per frame while f is not at an
 * end (E3-1, E3-2). The frontend runs one step per frame at 60 Hz (E3-6: 19 writes), a race two steps per frame at 30 Hz
 * (E3-7: 9 writes): both are 1/3 s. The frame that reaches the end writes nothing, so a race fade-in rests below M. */

#define MUSIC_LEVEL_DEFAULT 7u        /* retail MASTER CD 70 */
#define MUSIC_FRONTEND_HZ 60u
#define MUSIC_FRONTEND_STEPS 1        /* fade steps per frontend frame */
#define MUSIC_RACE_HZ 30u
#define MUSIC_RACE_STEPS 2            /* fade steps per race frame */
#define MUSIC_FADE_MAX_WRITES 24

/* level 0..10 (anything larger: the default) -> percent S, and -> volume index M. */
unsigned musicLevelPercent(unsigned level);
unsigned musicLevelIndex(unsigned level);
/* Sound mode mono (qa/evidence/T2-audio-settings.md S-9): the original writes trunc(0.3 * v) as the stream volume byte
 * (0x8c089fd2). musicStreamByte is the byte to write for v in the current mode; every stream volume write goes through it. */
void musicSetMono(int mono);
unsigned musicStreamByte(unsigned v);
/* Linear gain 0..1 of a volume index. */
float musicIndexGain(unsigned index);

typedef struct {
	float value, step;
	unsigned percent;
	int active;
	unsigned writes;                              /* volume writes made so far */
	unsigned char log[MUSIC_FADE_MAX_WRITES];     /* their values, for the AUDIO fade log line */
} MusicRamp;

/* fadeIn: value 0 rising; otherwise value 1 falling. */
void musicRampStart(MusicRamp *ramp, unsigned level, int fadeIn);
/* One game frame of `steps` fade steps. Returns 1 with the index to write, or 0 when this frame writes nothing: the ramp
 * reached its end (ramp->active is then 0) or was not running. */
int musicRampFrame(MusicRamp *ramp, int steps, unsigned *index);
/* The values written, comma separated. */
void musicRampText(const MusicRamp *ramp, char *out, unsigned size);
#endif
