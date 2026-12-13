/* render_exp.c: see render_exp.h. */
#include "render_exp.h"
#include <stddef.h>
#include <string.h>

typedef enum { X_FLAG, X_SELECT, X_NOSELECT, X_FAR, X_PACE, X_TICKS } ExpKind;

typedef struct {
	const char *name;        /* a whole word; for X_PACE and X_TICKS the key before "=" */
	ExpKind kind;
	size_t offset;           /* of the bool set by X_FLAG */
	float value;             /* X_FAR */
} ExpWord;

#define FLAG(n) {#n, X_FLAG, offsetof(RenderExpWords, n), 0.0f}
static const ExpWord table[] = {
	FLAG(nocull), FLAG(notex), FLAG(notransp), FLAG(opaqueonly), FLAG(scissor2), FLAG(frontorder),
	FLAG(lab), FLAG(noblend), FLAG(noworker), FLAG(novram), FLAG(latesync), FLAG(hznofog), FLAG(nohorizon), FLAG(skynodepth),
	{"select", X_SELECT, 0, 0.0f}, {"noselect", X_NOSELECT, 0, 0.0f},
	{"far300", X_FAR, 0, 300.0f}, {"far450", X_FAR, 0, 450.0f}, {"far600", X_FAR, 0, 600.0f},
	{"pace", X_PACE, 0, 0.0f}, {"ticks", X_TICKS, 0, 0.0f},
};

static bool ticksParse(const char *s, unsigned *out)
{
	if (!*s) return false;
	unsigned long v = 0;
	for (; *s; s++) {
		if (*s < '0' || *s > '9') return false;
		v = v * 10 + (unsigned long)(*s - '0');
		if (v > 100000ul) v = 100000ul;
	}
	if (v < 30 || v > 1500) return false;
	*out = (unsigned)v;
	return true;
}

static void unknownWord(RenderExpWords *o, const char *w)
{
	if (!o->unknown++) snprintf(o->firstUnknown, sizeof o->firstUnknown, "%s", w);
}

static void word(RenderExpWords *o, const char *w)
{
	if (!*w) return;
	const char *eq = strchr(w, '=');
	const size_t keyLen = eq ? (size_t)(eq - w) : strlen(w);
	for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
		const ExpWord *e = &table[i];
		if (strlen(e->name) != keyLen || strncmp(w, e->name, keyLen)) continue;
		const bool keyed = e->kind == X_PACE || e->kind == X_TICKS;
		if (keyed != (eq != NULL)) break;   /* "pace" alone, or "nocull=1": not a word of this table */
		switch (e->kind) {
		case X_FLAG: *(bool *)((char *)o + e->offset) = true; return;
		case X_SELECT: o->select = true; o->noselect = false; return;
		case X_NOSELECT: o->noselect = true; o->select = false; return;
		case X_FAR: if (o->far == 0.0f || e->value < o->far) o->far = e->value; return;   /* several: the nearest, as before */
		case X_PACE: if (paceParse(eq + 1, &o->pace)) o->paceSet = true; return;
		case X_TICKS: ticksParse(eq + 1, &o->labTicks); return;
		}
	}
	unknownWord(o, w);
}

static bool isSep(int c)
{
	return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\r' || c == '\n' || c == '\0' || c == '\f' || c == '\v';
}

typedef struct {
	RenderExpWords *o;
	char w[RENDER_EXP_WORD_MAX + 1];
	size_t n;
	bool tooLong;
} Scan;

static void scanInit(Scan *s, RenderExpWords *o)
{
	*o = (RenderExpWords){.labTicks = RENDER_EXP_TICKS_DEFAULT};
	*s = (Scan){.o = o};
}

static void scanEnd(Scan *s)
{
	if (s->tooLong) {s->w[RENDER_EXP_WORD_MAX] = 0; unknownWord(s->o, s->w);}
	else if (s->n) {s->w[s->n] = 0; word(s->o, s->w);}
	s->n = 0;
	s->tooLong = false;
}

static void scanChar(Scan *s, int c)
{
	if (isSep(c)) {scanEnd(s); return;}
	if (s->n < RENDER_EXP_WORD_MAX) s->w[s->n++] = (char)c;
	else {s->tooLong = true; s->w[RENDER_EXP_WORD_MAX] = 0;}
}

void renderExpParseFile(RenderExpWords *out, FILE *f)
{
	Scan s;
	scanInit(&s, out);
	for (int c; (c = fgetc(f)) != EOF && c != '\n';) scanChar(&s, c);
	scanEnd(&s);
}

void renderExpParseLine(RenderExpWords *out, const char *line)
{
	Scan s;
	scanInit(&s, out);
	for (; *line && *line != '\n'; line++) scanChar(&s, (unsigned char)*line);
	scanEnd(&s);
}
