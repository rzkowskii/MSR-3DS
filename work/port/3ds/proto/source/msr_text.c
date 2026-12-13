#include "msr_text.h"
#include <stdio.h>
#include <string.h>
#include "msr_lang.h"

enum { ROW = 28, HEAD = 16, SLOTS = 6, EN = 0, US = 4, JA = 5 };
#define ABSENT 0xffffffffu

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

bool msrTextOpen(MsrText *t, const void *data, size_t len)
{
	const uint8_t *d = data;
	if (!t) return false;
	memset(t, 0, sizeof *t);
	if (!d || len < HEAD || len > MSR_TEXT_MAX_BYTES || memcmp(d, "MSRTEXT1", 8)) return false;
	uint32_t count = le32(d + 8), blob = le32(d + 12);
	if (!count || count > (len - HEAD) / ROW || (size_t)count * ROW + HEAD + blob != len || !blob) return false;
	const uint8_t *rows = d + HEAD, *strings = rows + (size_t)count * ROW;
	if (strings[blob - 1]) return false;   /* every string then ends inside the blob */
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t *r = rows + (size_t)i * ROW;
		if (i && le32(r) <= le32(r - ROW)) return false;
		if (le32(r + 4) == ABSENT) return false;
		for (int s = 0; s < SLOTS; s++) {
			uint32_t off = le32(r + 4 + 4 * s);
			if (off != ABSENT && off >= blob) return false;
		}
	}
	t->rows = rows;
	t->blob = strings;
	t->count = count;
	t->blobBytes = blob;
	return true;
}

static const char *slotString(const MsrText *t, const uint8_t *row, int slot)
{
	uint32_t off = le32(row + 4 + 4 * slot);
	return off == ABSENT ? NULL : (const char *)t->blob + off;
}

const char *msrTextGet(const MsrText *t, uint32_t record, int lang, bool japaneseGlyphs)
{
	if (!t || !t->count) return NULL;
	uint32_t lo = 0, hi = t->count;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2, at = le32(t->rows + (size_t)mid * ROW);
		if (at == record) {
			const uint8_t *row = t->rows + (size_t)mid * ROW;
			int slot = lang == MSRL_DE ? 1 : lang == MSRL_FR ? 2 : lang == MSRL_ES ? 3 :
			           lang == MSRL_US ? 4 : lang == MSRL_JA && japaneseGlyphs ? JA : EN;
			const char *s = slotString(t, row, slot);
			return s ? s : slotString(t, row, EN);
		}
		if (at < record) lo = mid + 1;
		else hi = mid;
	}
	return NULL;
}

uint32_t msrTextRecordOf(const MsrText *t, const char *english)
{
	if (!t || !english) return 0;
	for (uint32_t i = 0; i < t->count; i++) {
		const uint8_t *row = t->rows + (size_t)i * ROW;
		if (!strcmp(slotString(t, row, EN), english)) return le32(row);
	}
	for (uint32_t i = 0; i < t->count; i++) {
		const uint8_t *row = t->rows + (size_t)i * ROW;
		const char *us = slotString(t, row, US);
		if (us && !strcmp(us, english)) return le32(row);
	}
	return 0;
}

/* FUN_8c07d0da: ms -> [h'][[m]m:][s]s.ddd (or "-:--.---" if >= 36000000). */
static void fmtTimeFull(int32_t ms, char out[24])
{
	if (ms < 0) ms = 0;
	if (ms >= 36000000) {
		strcpy(out, "-:--.---");
		return;
	}
	int32_t h = ms / 3600000;
	ms -= h * 3600000;
	int32_t m = ms / 60000;
	ms -= m * 60000;
	int32_t s = ms / 1000;
	int32_t f = ms - s * 1000;
	char *p = out;
	if (h != 0) { *p++ = (char)('0' + h); *p++ = '\''; }
	if (m > 9 || h != 0) *p++ = (char)('0' + m / 10);
	if (m != 0 || h != 0) { *p++ = (char)('0' + m % 10); *p++ = ':'; }
	if (s >= 10 || m != 0 || h != 0) *p++ = (char)('0' + s / 10);
	*p++ = (char)('0' + s % 10);
	*p++ = '.';
	*p++ = (char)('0' + f / 100);
	*p++ = (char)('0' + (f / 10) % 10);
	*p++ = (char)('0' + f % 10);
	*p = '\0';
}

/* FUN_8c07d22e: ms -> [h'][m]m:ss.d (or "-:--.---" if >= 36000000). */
static void fmtTimeShort(int32_t ms, char out[24])
{
	if (ms < 0) ms = 0;
	if (ms >= 36000000) {
		strcpy(out, "-:--.---");
		return;
	}
	int32_t h = ms / 3600000;
	ms -= h * 3600000;
	int32_t m = ms / 60000;
	ms -= m * 60000;
	int32_t s = ms / 1000;
	int32_t f = ms - s * 1000;
	char *p = out;
	if (h != 0) { *p++ = (char)('0' + h); *p++ = '\''; }
	if (m > 9 || h != 0) *p++ = (char)('0' + m / 10);
	*p++ = (char)('0' + m % 10);
	*p++ = ':';
	*p++ = (char)('0' + s / 10);
	*p++ = (char)('0' + s % 10);
	*p++ = '.';
	*p++ = (char)('0' + f / 100);
	*p = '\0';
}

static size_t appendStr(char *out, size_t n, size_t cap, const char *s)
{
	if (!s) return n;
	while (*s && n + 1 < cap) out[n++] = *s++;
	return n;
}

static size_t appendByte(char *out, size_t n, size_t cap, unsigned char c)
{
	if (n + 1 < cap) out[n++] = (char)c;
	return n;
}

size_t msrTextExpand(const char *src, const MsrTextVars *vars, bool japanese, char *out, size_t outSize)
{
	if (!out || !outSize) return 0;
	if (!src) { out[0] = '\0'; return 0; }
	if (*src != '*') {
		size_t n = appendStr(out, 0, outSize, src);
		out[n] = '\0';
		return n;
	}
	/* 0x8c113af0[0..29]: exact token table of FUN_8c063aec. */
	static const char *const tokens[30] = {
		"[GOLD]", "[NORM]", "[SILVER]", "[BLUE]", "[RED]", "[ORANGE]", "[CR]",
		"[RACE_TIME]", "[RACE_RECORD]", "[PAR_TIME]",
		"[PLAYER_CAR]", "[CHALLENGE_CAR]", "[OPPONENT_CAR]", "[AVERAGE_SCALE]",
		"[PLAYER_CAR_SCALE]", "[GARAGE_CAR_SCALE]", "[CHALLENGE_CAR_SCALE]", "[OPPONENT_CAR_SCALE]",
		"[NUM_OPPONENTS]", "[LAPS]", "[LAP_TEXT]", "[ROUNDS]", "[CURRENT_ROUND]",
		"[CURRENT_CIRCUIT]", "[CURRENT_CITY]", "[HOTLAP_MODE]",
		"[OVERTAKE]", "[SPEED]", "[BLOCKS]", "[SPEED_UNITS]",
	};
	static const unsigned char colourByte[6] = {0x82, 0x92, 0x81, 0x84, 0x83, 0x86};
	static const MsrTextVars zero = {0};
	const MsrTextVars *v = vars ? vars : &zero;
	size_t n = 0;
	const char *p = src + 1;
	while (*p) {
		if (*p != '[') {
			n = appendByte(out, n, outSize, (unsigned char)*p++);
			continue;
		}
		int match = -1;
		size_t tokLen = 0;
		for (int i = 0; i < 30; i++) {
			size_t len = strlen(tokens[i]);
			if (!strncmp(p, tokens[i], len)) { match = i; tokLen = len; break; }
		}
		if (match < 0) {
			n = appendByte(out, n, outSize, (unsigned char)*p++);
			continue;
		}
		char buf[64];
		buf[0] = '\0';
		switch (match) {
		case 0: case 1: case 2: case 3: case 4: case 5:
			if (!japanese) n = appendByte(out, n, outSize, colourByte[match]);
			break;
		case 6:
			n = appendByte(out, n, outSize, '\r');
			break;
		case 7:
			fmtTimeShort(v->raceTimeMs, buf);
			break;
		case 8:
			fmtTimeFull(v->raceRecordMs, buf);
			break;
		case 9:
			fmtTimeFull(0, buf);
			break;
		case 10:
			n = appendStr(out, n, outSize, v->playerCar);
			break;
		case 11:
			n = appendStr(out, n, outSize, v->challengeCar);
			break;
		case 12:
			n = appendStr(out, n, outSize, v->opponentCar);
			break;
		case 13:
			if (v->numOpponents != 0) snprintf(buf, sizeof buf, "%.1f", (double)v->averageScale);
			break;
		case 14:
			snprintf(buf, sizeof buf, "(CPF %.1f)", (double)v->playerCarScale);
			break;
		case 15:
			snprintf(buf, sizeof buf, "%.1f", (double)v->garageCarScale);
			break;
		case 16:
			snprintf(buf, sizeof buf, "(CPF %.1f)", (double)v->challengeCarScale);
			break;
		case 17:
			snprintf(buf, sizeof buf, "(CPF %.1f)", (double)v->opponentCarScale);
			break;
		case 18:
			snprintf(buf, sizeof buf, "%d", (int)v->numOpponents);
			break;
		case 19:
			snprintf(buf, sizeof buf, "%d", (int)v->laps);
			break;
		case 20:
			n = appendStr(out, n, outSize, v->laps == 1 ? "lap" : "laps");
			break;
		case 21:
			snprintf(buf, sizeof buf, "%d", (int)v->rounds);
			break;
		case 22:
			snprintf(buf, sizeof buf, "%d", (int)(v->currentRound + 1));
			break;
		case 23:
			n = appendStr(out, n, outSize, v->currentCircuit);
			break;
		case 24:
			n = appendStr(out, n, outSize, v->currentCity);
			break;
		case 25:
			n = appendStr(out, n, outSize, v->hotlapAverage ? "AVERAGE" : "FASTEST");
			break;
		case 26:
			snprintf(buf, sizeof buf, "%d", (int)v->targetValue);
			break;
		case 27: {
			/* 0x8c063ff8 = 0x3fcdfd8b = 1.6093f */
			float spd = v->targetValue;
			if (v->miles) spd /= 1.6093f;
			snprintf(buf, sizeof buf, "%d", (int)spd);
			break;
		}
		case 28:
			snprintf(buf, sizeof buf, "%d", (int)v->blocks);
			break;
		case 29:
			n = appendStr(out, n, outSize, v->miles ? "MPH" : "KPH");
			break;
		}
		if (buf[0]) n = appendStr(out, n, outSize, buf);
		p += tokLen;
	}
	out[n] = '\0';
	return n;
}
