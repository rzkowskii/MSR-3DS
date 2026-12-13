#ifndef MSR_RENDER_EXP_H
#define MSR_RENDER_EXP_H
/* The words of render_exp.txt, parsed. Pure C (tools/test_render_exp.c); render_frame.c copies them into RenderExpFile.
 *
 * Line 1 of the file only (as before), of any length. It is cut into words at spaces, tabs, commas, semicolons and
 * line ends; a word must match a name completely ("select" does not match "noselect", "lab" does not match "label").
 * A word is a switch ("nocull", "select", "noselect"), a fixed value ("far450") or "key=value" ("pace=30", "ticks=300").
 * "select" and "noselect" cancel each other (last word wins). A value that does not parse leaves the field at its
 * default. Words that match nothing are counted, not acted on. Case matters. */
#include <stdbool.h>
#include <stdio.h>
#include "render_pace.h"

#define RENDER_EXP_TICKS_DEFAULT 600u
#define RENDER_EXP_WORD_MAX 31   /* a longer word cannot be any name or value; it counts as unknown */

typedef struct {
	bool nocull, notex, notransp, opaqueonly, scissor2, frontorder;
	float far;               /* 300, 450, 600; 0 = the default */
	bool lab, noblend, noworker, novram, latesync, select, noselect, hznofog, nohorizon, skynodepth;
	bool paceSet;
	PaceMode pace;
	unsigned labTicks;       /* "ticks=N", 30..1500; else RENDER_EXP_TICKS_DEFAULT */
	unsigned unknown;        /* words that matched nothing */
	char firstUnknown[RENDER_EXP_WORD_MAX + 1];
} RenderExpWords;

/* Reads the first line of f (to its end, however long). */
void renderExpParseFile(RenderExpWords *out, FILE *f);
/* The same for one NUL-terminated line (a line end inside it ends the line). */
void renderExpParseLine(RenderExpWords *out, const char *line);

#endif
