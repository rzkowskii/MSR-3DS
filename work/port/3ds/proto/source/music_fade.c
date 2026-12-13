/* Retail music level and music fades (see music_fade.h). */
#include "music_fade.h"

#include <stdio.h>
#include <string.h>

unsigned musicLevelPercent(unsigned level) { return (level <= 10u ? level : MUSIC_LEVEL_DEFAULT) * 10u; }

unsigned musicLevelIndex(unsigned level) { return musicLevelPercent(level) * 255u / 100u; }

static int g_mono;

void musicSetMono(int mono) { g_mono = mono != 0; }

/* The factor is the float 0.3 at 0x8c08a0dc; truncating v times it equals v * 3 / 10 for every byte. */
unsigned musicStreamByte(unsigned v) { return g_mono ? v * 3u / 10u : v; }

float musicIndexGain(unsigned index)
{
	if (index == 0) return 0.0f;
	const float a = (float)((index > 255u ? 255u : index) + 1u) / 256.0f;
	return a * a;
}

void musicRampStart(MusicRamp *ramp, unsigned level, int fadeIn)
{
	memset(ramp, 0, sizeof *ramp);
	ramp->value = fadeIn ? 0.0f : 1.0f;
	ramp->step = fadeIn ? 0.05f : -0.05f;
	ramp->percent = musicLevelPercent(level);
	ramp->active = 1;
}

int musicRampFrame(MusicRamp *ramp, int steps, unsigned *index)
{
	if (!ramp->active) return 0;
	for (int i = 0; i < steps; i++) {             /* 0x8c084018: add, clamp, and close the volume gate at an end */
		ramp->value = ramp->value + ramp->step;
		if (ramp->value >= 1.0f) { ramp->value = 1.0f; ramp->active = 0; }
		if (ramp->value <= 0.0f) { ramp->value = 0.0f; ramp->active = 0; }
	}
	if (!ramp->active) return 0;
	/* 0x8c01de4e: float S, times f, times 255, divided by 100, truncated. The float order decides the exact values. */
	float v = (float)ramp->percent * ramp->value;
	v = v * 255.0f;
	v = v / 100.0f;
	*index = (unsigned)(int)v;
	if (ramp->writes < MUSIC_FADE_MAX_WRITES) ramp->log[ramp->writes] = (unsigned char)*index;
	ramp->writes++;
	return 1;
}

void musicRampText(const MusicRamp *ramp, char *out, unsigned size)
{
	unsigned used = 0;
	if (!size) return;
	out[0] = 0;
	for (unsigned i = 0; i < ramp->writes && i < MUSIC_FADE_MAX_WRITES && used + 5 < size; i++)
		used += (unsigned)snprintf(out + used, size - used, "%s%u", i ? "," : "", (unsigned)ramp->log[i]);
}
