/* render_pace.c: see render_pace.h. */
#include "render_pace.h"
#include <string.h>

void paceInit(RenderPace *p, PaceMode mode)
{
	*p = (RenderPace){.mode = mode, .interval = mode == PACE_OFF || mode == PACE_60 ? 1u : 2u, .need = PACE_UP_FRAMES};
}

bool paceSample(RenderPace *p, float costMs)
{
	if (p->mode != PACE_AUTO) return false;
	if (!(costMs >= 0.0f) || costMs > PACE_GAP_MS) {
		p->good = 0;
		return false;
	}
	if (p->interval == 2u) {
		p->good = costMs <= PACE_UP_MS ? p->good + 1u : 0u;
		if (p->good < p->need) return false;
		p->interval = 1u;
		p->good = p->miss = p->held = 0;
		p->ups++;
		return true;
	}
	if (costMs > PACE_DOWN_MS) p->miss += PACE_MISS_WEIGHT;
	else if (p->miss) p->miss--;
	if (p->held < PACE_HELD_FRAMES && ++p->held == PACE_HELD_FRAMES) p->need = PACE_UP_FRAMES;
	if (p->miss < PACE_MISS_LIMIT) return false;
	if (p->held < PACE_HELD_FRAMES && p->need < PACE_UP_FRAMES_MAX) p->need *= 2u;
	p->interval = 2u;
	p->good = p->miss = 0;
	p->downs++;
	return true;
}

static const char *const names[] = {"off", "30", "60", "auto"};

bool paceParse(const char *word, PaceMode *mode)
{
	for (unsigned i = 0; word && i < sizeof names / sizeof *names; i++) {
		const size_t n = strlen(names[i]);
		if (!strncmp(word, names[i], n) && (word[n] == '\0' || word[n] == ' ' || word[n] == '\r' || word[n] == '\n')) {
			*mode = (PaceMode)i;
			return true;
		}
	}
	return false;
}

const char *paceName(PaceMode mode)
{
	return (unsigned)mode < sizeof names / sizeof *names ? names[mode] : "?";
}
