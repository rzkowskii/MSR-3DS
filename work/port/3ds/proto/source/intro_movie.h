/* intro_movie.h: owner-converted intro film player (MOVIES/MSR.SFD -> intro/intro.msmv).
 * Pure C99 reader (host-tested) + 3DS/host top-screen player (centred 4:3 per D14, any button/touch
 * skips matching 1ST_READ.BIN 0x8c010266). Evidence: qa/evidence/V15-around-the-race.md. */
#ifndef MSR_INTRO_MOVIE_H
#define MSR_INTRO_MOVIE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define INTRO_MOVIE_MAGIC "MSMV"
#define INTRO_MOVIE_HDR_BYTES 36u
#define INTRO_MOVIE_MAX_W 320u
#define INTRO_MOVIE_MAX_H 240u

typedef struct {
	uint32_t version;
	uint32_t width;
	uint32_t height;
	uint32_t fpsNum;
	uint32_t fpsDen;
	uint32_t frameCount;
	uint32_t audioRate;
	uint32_t audioChannels;
} IntroMovieHeader;

typedef struct {
	FILE *file;
	IntroMovieHeader hdr;
	uint32_t frameIndex;
	size_t frameBytes;
} IntroMovieReader;

bool introMovieOpen(IntroMovieReader *r, const char *path);
bool introMovieReadFrame(IntroMovieReader *r, uint16_t *rgb565Out);
void introMovieClose(IntroMovieReader *r);

#ifdef __3DS__
/* Play <root>intro/intro.msmv if installed on SD. Silently returns false when absent.
 * Returns true if the movie was opened and played (finished or skipped by any button/touch). */
bool introMoviePlay3ds(const char *root);
#endif

#endif
