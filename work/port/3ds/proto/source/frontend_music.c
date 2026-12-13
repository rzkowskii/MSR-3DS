/* Frontend music playlist (see frontend_music.h). Portable C: no 3DS headers. */
#include "frontend_music.h"

const char *const FMUSIC_PATHS[FMUSIC_TRACKS] = {
	"frontend_music/tokyo_09.msa", "frontend_music/tokyo_10.msa", "frontend_music/tokyo_11.msa",
};

/* Opens the track at m->index; a clip that will not open is skipped. Gives up after one full pass of failures so a pack
 * without the clips costs three failed opens, not one per frame. */
static void openCurrent(FrontendMusic *m)
{
	while (!m->gaveUp) {
		if (m->ops->open(FMUSIC_PATHS[m->index]) >= 0) {
			m->active = true;
			m->failures = 0;
			m->opened++;
			return;
		}
		m->active = false;
		if (++m->failures >= FMUSIC_TRACKS) { m->gaveUp = true; return; }
		m->index = (m->index + 1) % FMUSIC_TRACKS;
	}
}

void fmusicStartAt(FrontendMusic *m, const FrontendMusicOps *ops, bool enabled, int index)
{
	*m = (FrontendMusic){ .enabled = enabled, .ops = ops, .index = index >= 0 && index < FMUSIC_TRACKS ? index : 0 };
	if (enabled) openCurrent(m);
}

void fmusicStart(FrontendMusic *m, const FrontendMusicOps *ops, bool enabled)
{
	*m = (FrontendMusic){ .ops = ops, .enabled = enabled };
	if (enabled) openCurrent(m);
}

void fmusicSetEnabled(FrontendMusic *m, bool enabled)
{
	if (!m->ops || m->enabled == enabled) return;
	m->enabled = enabled;
	if (!enabled) {
		if (m->active && !m->paused) { m->ops->pause(1); m->paused = true; }
		return;
	}
	if (m->paused) { m->ops->pause(0); m->paused = false; }
	else if (!m->active && !m->gap && !m->gaveUp) openCurrent(m);
}

void fmusicUpdate(FrontendMusic *m, uint32_t elapsedUs)
{
	if (!m->ops || !m->enabled || m->paused || m->gaveUp) return;
	if (m->gap) {
		m->gapUs = elapsedUs >= FMUSIC_GAP_US - m->gapUs ? FMUSIC_GAP_US : m->gapUs + elapsedUs;
		if (m->gapUs < FMUSIC_GAP_US) return;
		m->gap = false;
		openCurrent(m);
		return;
	}
	if (!m->active || m->ops->playing()) return;
	m->ended++;
	if (m->index + 1 >= FMUSIC_TRACKS) m->wraps++;
	m->index = (m->index + 1) % FMUSIC_TRACKS;
	m->active = false;
	m->gap = true;
	m->gapUs = 0;
}

void fmusicStop(FrontendMusic *m)
{
	if (!m->ops) return;
	if (m->active) m->ops->stop();
	m->active = m->paused = m->gap = false;
	m->ops = 0;
}
