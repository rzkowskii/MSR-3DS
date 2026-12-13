/* Console and host-harness only (both define __3DS__); the plain Mac unit builds skip it. */
#ifdef __3DS__
#include "msr_lang_3ds.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include "diag.h"
#include "msr_text.h"

/* Open point: Japanese glyphs come from the Dreamcast boot ROM (FUN_8c0b3808), not from the
 * disc, and the port has no source for them. Until it has one, a Japanese console is given
 * the original's own English fallback; no other font stands in. */
#define JAPANESE_GLYPHS false

static int g_lang = MSRL_US;
static void *g_data;
static MsrText g_text;

void msrLangBoot(const char *root)
{
	u8 sys = 1;
	if (R_SUCCEEDED(cfguInit())) {
		if (R_FAILED(CFGU_GetSystemLanguage(&sys))) sys = 1;
		cfguExit();
	}
	g_lang = msrLangPort(sys);

	char path[256];
	const char *state = "absent";
	free(g_data);
	g_data = NULL;
	g_text = (MsrText){0};
	snprintf(path, sizeof path, "%s%s", root, MSR_TEXT_FILE);
	FILE *f = fopen(path, "rb");
	if (f) {
		state = "bad";
		g_data = malloc(MSR_TEXT_MAX_BYTES + 1);
		size_t n = g_data ? fread(g_data, 1, MSR_TEXT_MAX_BYTES + 1, f) : 0;
		fclose(f);
		if (n && msrTextOpen(&g_text, g_data, n)) {
			state = "ready";
			void *fit = realloc(g_data, n);
			if (fit && msrTextOpen(&g_text, fit, n)) g_data = fit;
		} else {
			free(g_data);
			g_data = NULL;
		}
	}
	diagLog("TEXT console=%u lang=%d japanese_glyphs=%s pack=%s records=%lu", (unsigned)sys, g_lang,
	        JAPANESE_GLYPHS ? "yes" : "none", state, (unsigned long)g_text.count);
}

int msrLangCurrent(void) { return g_lang; }

const char *msrTr(uint32_t record)
{
	return msrTextGet(&g_text, record, g_lang, JAPANESE_GLYPHS);
}

const char *msrTrLabel(const char *english)
{
	const char *s = msrTr(msrTextRecordOf(&g_text, english));
	return s ? s : english;
}

size_t msrTrExpand(const char *src, const MsrTextVars *vars, char *out, size_t outSize)
{
	return msrTextExpand(src, vars, JAPANESE_GLYPHS, out, outSize);
}
#endif
